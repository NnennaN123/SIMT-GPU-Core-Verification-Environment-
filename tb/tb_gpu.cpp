// M2 testbench shell for tiny-gpu (Verilator C++).
// Job of this file: act like the chip's surroundings. Drive clock, reset and start,
// play the part of program and data memory, then dump what the GPU did.
// It does NOT judge pass or fail. That is the scoreboard's job (M3).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include <cassert>
#include "Vgpu.h"
#include <string>
#include <cstring>
#include "verilated.h"
#include "verilated_vcd_c.h"

// ---------------------------------------------------------------------------
// Memory model, also called a bus functional model (BFM). The real memory is
// outside the DUT, so we model its VISIBLE behavior: a valid/ready handshake
// with a delay. Random delay matters. Real memory is never instant, and bugs
// hide in the cycles where the GPU waits. The stock tests answer instantly, so
// they never exercise the wait states. Ours will.
// ---------------------------------------------------------------------------
struct Channel {
    bool busy = false;      // a request is in flight on this channel
    int  countdown = 0;     // cycles left before we answer
    unsigned addr = 0;      // address captured when the request was first seen
};

class MemModel {
public:
    MemModel(int channels, int min_lat, int max_lat, uint32_t seed, size_t depth = 256)
        : ch_(channels), mem_(depth, 0), lat_(min_lat, max_lat), rng_(seed) {}

    void load(const std::vector<uint32_t>& words) {
        for (size_t i = 0; i < words.size(); i++) mem_[i] = words[i];
    }
    uint32_t peek(size_t a) const { return mem_[a]; }
    void poke(size_t a, uint32_t v) { mem_[a] = v; }

    // Called once per clock cycle. Inputs are what the DUT is driving right now.
    // Outputs (ready, rdata) go back to the DUT before the next rising edge.
    void step(int ch, bool valid, unsigned addr, unsigned wdata, bool is_write,
              bool& ready, unsigned& rdata) {
        Channel& c = ch_[ch];
        ready = false;
        if (!valid) { c.busy = false; return; }     // request dropped: handshake over
        if (!c.busy) {                              // new request: latch it, pick a delay
            c.busy = true; c.addr = addr; c.countdown = lat_(rng_);
        }
        if (c.countdown > 0) { c.countdown--; return; }   // still "thinking"
        ready = true;                               // answer the request
        if (is_write) mem_[c.addr] = wdata; else rdata = mem_[c.addr];
    }

private:
    std::vector<Channel> ch_;
    std::vector<uint32_t> mem_;
    std::uniform_int_distribution<int> lat_;
    std::mt19937 rng_;                              // seeded: same seed, same run
};

static vluint64_t sim_time = 0;

// One full clock cycle: falling edge then rising edge. eval() makes Verilator
// recompute the design; trace->dump() records signals for the waveform file.
static void tick(Vgpu* dut, VerilatedVcdC* tfp) {
    dut->clk = 0; dut->eval(); if (tfp) tfp->dump(sim_time++);
    dut->clk = 1; dut->eval(); if (tfp) tfp->dump(sim_time++);
}
// Reference model: what matadd SHOULD produce, from the kernel description only.
std::vector<uint32_t> ref_matadd(const std::vector<uint32_t>& a,
                                 const std::vector<uint32_t>& b) {
    if (a.size() != b.size()) { fprintf(stderr, "ref_matadd: size mismatch\n"); exit(2); }
    std::vector<uint32_t> out(a.size());
    for (size_t i = 0; i < a.size(); i++) {
        out[i] = (a[i] + b[i]) & 0xFF;  // 8-bit math, like the GPU does
    }
    return out;
}

bool check_mem(const std::vector<uint32_t>& expected, const MemModel& dmem, int base) { //compares each expected value with dmem.peek(base + i), prints the first mismatch, and returns bool
    for (size_t i = 0; i < expected.size(); i++) {
        if (expected[i] != dmem.peek(base + i)) {
            printf("check_mem: MISMATCH at index %zu: expected %u, got %u\n", i, expected[i], dmem.peek(base + i));
            return false;
        }
    }
    return true;
}

struct Test {
    std::string name;
    std::vector<uint32_t> program;
    std::vector<uint32_t> data;
    std::vector<uint32_t> expected;
    int threads;
    int out_base;
    bool known_issue = false;
};

bool run_test(const Test& t, uint32_t seed, int max_lat) {
    if (t.program.empty()) { printf("[FAIL] %s: empty program\n", t.name.c_str()); return false; }
    sim_time = 0;  // every test's waveform starts at time 0

    VerilatedContext* ctx = new VerilatedContext;
    ctx->traceEverOn(true);
    Vgpu* dut = new Vgpu{ctx};
    VerilatedVcdC* tfp = new VerilatedVcdC;
    dut->trace(tfp, 99);
    std::string wave = "logs/" + t.name + ".vcd";  // one waveform file per test
    tfp->open(wave.c_str());

    MemModel pmem(1, 0, max_lat, seed), dmem(4, 0, max_lat, seed + 1);
    pmem.load(t.program);
    dmem.load(t.data);

    for (size_t i = 0; i < t.expected.size(); i++) dmem.poke(t.out_base + i, 0xAA);

    // Reset: every test starts from a known state
    dut->reset = 1; dut->start = 0; dut->device_control_write_enable = 0;
    for (int i = 0; i < 3; i++) tick(dut, tfp);
    dut->reset = 0;

        
    // Set the thread count, then start the kernel
    dut->device_control_write_enable = 1;
    dut->device_control_data = t.threads;
    tick(dut, tfp);
    dut->device_control_write_enable = 0;
    dut->start = 1;

    // Main loop. A timeout is mandatory: a hung DUT must FAIL, not run forever.
    const int TIMEOUT = 20000;
    int cycles = 0;
    while (!dut->done && cycles < TIMEOUT) {
        tick(dut, tfp);  // DUT updates its outputs on the rising edge

        // Program memory: 1 channel, read only
        {
            bool pready = false;
            unsigned pdata = 0;
            pmem.step(0, dut->program_mem_read_valid & 1,
                      dut->program_mem_read_address[0],
                      0, false, pready, pdata);
            dut->program_mem_read_ready = pready;
            if (pready) dut->program_mem_read_data[0] = pdata;
        }

        // Data memory: 4 channels, each carries one read OR one write at a time
        unsigned rmask = 0, wmask = 0;
        for (int ch = 0; ch < 4; ++ch) {
            bool wv = (dut->data_mem_write_valid >> ch) & 1;
            bool rv = (dut->data_mem_read_valid >> ch) & 1;
            bool ready = false;
            unsigned rdata = 0;

            if (wv) {
                dmem.step(ch, true, dut->data_mem_write_address[ch],
                          dut->data_mem_write_data[ch], true, ready, rdata);
                if (ready) wmask |= 1u << ch;
            } else {
                dmem.step(ch, rv, dut->data_mem_read_address[ch],
                          0, false, ready, rdata);
                if (ready) {
                    rmask |= 1u << ch;
                    dut->data_mem_read_data[ch] = rdata;
                }
            }
        }
        dut->data_mem_read_ready = rmask;
        dut->data_mem_write_ready = wmask;

        dut->eval();  // let the new inputs settle before the next edge
        cycles++;
    }

    const bool finished = dut->done;
    const bool ok = check_mem(t.expected, dmem, t.out_base);
    bool known_issue = false;


    const bool pass = finished && ok;
    const char* tag = pass ? (t.known_issue ? "UNEXPECTED PASS" : "PASS") : (t.known_issue ? "KNOWN" : "FAIL");
    printf("[%s] %s (%d cycles)\n", tag, t.name.c_str(), cycles);

    tfp->close(); 
#if VM_COVERAGE
    { std::string cf = "logs/cov_" + t.name + ".dat"; ctx->coveragep()->write(cf.c_str()); }
#endif

    delete tfp; delete dut; delete ctx;
    return t.known_issue ? !pass : pass;   // "as expected" counts as success
}

enum Op { NOP=0, BRNZP=1, CMP=2, ADD=3, SUB=4, MUL=5, DIV=6, LDR=7, STR=8, CONST=9, RET=15 };

uint32_t enc(int op, int rd, int rs, int rt) {
    return (op << 12) | (rd << 8) | (rs << 4) | rt;
}
uint32_t enc_const(int rd, int imm) {
    return (CONST << 12) | (rd << 8) | (imm & 0xFF);
}
uint32_t enc_br(int nzp, int target) { /* op 1, nzp in [11:9], target in [7:0] */
    return (BRNZP << 12) | (nzp << 9) | (target & 0xFF);
}


// Builds a one-thread test: R3 = op(a, b), then store R3 at address 16.
Test make_alu_test(const std::string& name, int op, int a, int b, uint32_t expected) {
    Test t;
    t.name = name;
    t.program = {
        enc_const(1, a),
        enc_const(2, b),
        enc(op, 3, 1, 2),
        enc_const(4, 16),
        enc(STR, 0, 4, 3),
        enc(RET, 0, 0, 0)
    };
    t.data = {};                // fill in below
    t.expected = { expected };
    t.threads = 4;
    t.out_base = 16;
    return t;


}

Test make_branch_test(const std::string& name, int a, int b, int mask, int taken) {
    Test t;
    t.name = name;
    t.threads = 4;
    t.out_base = 16;
    t.program = {
        enc_const(1, a),            // 0: R1 = a
        enc_const(2, b),            // 1: R2 = b
        enc(CMP, 0, 1, 2),          // 2: compare R1 with R2
        enc_br(mask, 6),            // 3: if condition, jump to 6
        enc_const(3, 0),            // 4: not taken: R3 = 0
        enc_br(0b111, 7),           // 5: always jump to 7
        enc_const(3, 1),            // 6: taken: R3 = 1
        enc_const(4, 16),           // 7: R4 = 16
        enc(STR, 0, 4, 3),          // 8: memory[16] = R3
        enc(RET, 0, 0, 0)           // 9
    };
    t.expected.assign(1, taken);    // 1 = branch taken, 0 = not taken
    return t;
}


struct RefResult { uint8_t reg[16]; };

RefResult ref_run(const std::vector<uint32_t>& prog, int tid) {
    RefResult r{};                       // all registers start at 0
    r.reg[13] = 0;                       // blockIdx
    r.reg[14] = 4;                       // blockDim
    r.reg[15] = tid;                     // threadIdx
    for (uint32_t insn : prog) {
        int op = (insn >> 12) & 0xF;
        int rd = (insn >> 8) & 0xF;
        int rs = (insn >> 4) & 0xF;
        int rt = insn & 0xF;
        int imm = insn & 0xFF;
        uint8_t result = 0;
        switch (op) {
            case CONST: result = imm; break;
            case ADD:   result = r.reg[rs] + r.reg[rt]; break;
            case SUB:   result = r.reg[rs] - r.reg[rt]; break;
            case MUL:   result = r.reg[rs] * r.reg[rt]; break;
            case DIV:
                if (r.reg[rt] == 0) { fprintf(stderr, "ref_run: DIV by zero\n"); abort(); }
                result = r.reg[rs] / r.reg[rt];
                break;
            case NOP:   continue;
            case RET:   return r;        // stop here, like the hardware does
            default:
                fprintf(stderr, "ref_run: unsupported opcode %d\n", op);
                abort();       // RET and anything else: no register change
        }
        if (rd < 13) r.reg[rd] = result; // R13 to R15 are read-only
    }
    return r;
}

Test make_random_test(uint32_t gen_seed, int n_ops) {
    std::mt19937 rng(gen_seed);
    auto pick = [&](int lo, int hi) { return (int)(rng() % (hi - lo + 1)) + lo; };
    const int pool[] = {0, 1, 2, 3, 4, 5, 6, 7, 15};   // source regs: R0-R7 and the thread id

    // Body: random initial values, then random ALU ops
    std::vector<uint32_t> body;
    for (int r = 0; r < 8; r++) body.push_back(enc_const(r, pick(0, 255)));

    const int ops[] = {ADD, SUB, MUL, DIV, CONST};
    for (int i = 0; i < n_ops; i++) {
        int op = ops[pick(0, 4)];
        int rd = pick(0, 7);                  // never writes R8+ or the read-only R13-R15
        int rs = pool[pick(0, 8)];
        int rt = pool[pick(0, 8)];
        uint32_t insn = (op == CONST) ? enc_const(rd, pick(0, 255)) : enc(op, rd, rs, rt);

        if (op == DIV) {
            for (int tid = 0; tid < 4; tid++) {
                RefResult r = ref_run(body, tid);
                if (r.reg[rt] == 0) {
                    // If any thread would divide by zero, replace insn with enc(ADD, rd, rs, rt).
                    insn = enc(ADD, rd, rs, rt);
                    break;
                }
            }
            // If any thread would divide by zero, replace insn with enc(ADD, rd, rs, rt).
            if (ref_run(body, 0).reg[rt] == 0 || ref_run(body, 1).reg[rt] == 0 ||
                ref_run(body, 2).reg[rt] == 0 || ref_run(body, 3).reg[rt] == 0) {
                insn = enc(ADD, rd, rs, rt);
            }
        }
        body.push_back(insn);
    }

    // Epilogue: thread tid stores R0..R7 at addresses 16 + tid*8 + k
    std::vector<uint32_t> prog = body;
    prog.push_back(enc_const(11, 8));
    prog.push_back(enc(MUL, 10, 15, 11));     // R10 = tid * 8
    prog.push_back(enc_const(11, 16));
    prog.push_back(enc(ADD, 10, 10, 11));     // R10 = 16 + tid*8
    prog.push_back(enc_const(11, 1));
    for (int k = 0; k < 8; k++) {
        prog.push_back(enc(STR, 0, 10, k));   // memory[R10] = Rk
        prog.push_back(enc(ADD, 10, 10, 11)); // R10 += 1
    }
    prog.push_back(enc(RET, 0, 0, 0));

    Test t;
    t.name = "rand_" + std::to_string(gen_seed);
    t.threads = 4;
    t.out_base = 16;
    t.program = prog;
    for (int tid = 0; tid < 4; tid++) {
        RefResult r = ref_run(body, tid);     // the model runs the body only, never the epilogue
        for (int k = 0; k < 8; k++) t.expected.push_back(r.reg[k]);
    }
    return t;
}


int main(int argc, char** argv) {

    assert(ref_run({enc_const(1,200), enc_const(2,100), enc(ADD,3,1,2)}, 0).reg[3] == 44);
    assert(ref_run({enc_const(1,3), enc_const(2,5), enc(SUB,3,1,2)}, 0).reg[3] == 254);
    assert(ref_run({enc_const(15,9)}, 2).reg[15] == 2);

    Verilated::commandArgs(argc, argv);
    uint32_t seed = 1; int max_lat = 3;
    for (int i = 1; i < argc; i++) {
        if (sscanf(argv[i], "+seed=%u", &seed) == 1) continue;
        sscanf(argv[i], "+maxlat=%d", &max_lat);
    }
    printf("seed=%u maxlat=%d\n", seed, max_lat);

    std::vector<uint32_t> A = {0,1,2,3,4,5,6,7};
    std::vector<uint32_t> B = {0,1,2,3,4,5,6,7};

    Test matadd;
    matadd.name = "matadd";
    matadd.program = {
        0b0101000011011110, 0b0011000000001111, 0b1001000100000000,
        0b1001001000001000, 0b1001001100010000, 0b0011010000010000,
        0b0111010001000000, 0b0011010100100000, 0b0111010101010000,
        0b0011011001000101, 0b0011011100110000, 0b1000000001110110,
        0b1111000000000000 };
    matadd.data = A;
    matadd.data.insert(matadd.data.end(), B.begin(), B.end());
    matadd.expected = ref_matadd(A, B);
    matadd.threads = 8;
    matadd.out_base = 16;

    std::vector<Test> tests;
    tests.push_back(matadd);
    tests.push_back(make_alu_test("add",      ADD, 3, 5, 8));
    tests.push_back(make_alu_test("add_wrap", ADD, 200, 100, 44));
    tests.push_back(make_alu_test("sub",           SUB, 9, 4, 5));
    tests.push_back(make_alu_test("sub_underflow", SUB, 3, 5, 254));
    tests.push_back(make_alu_test("mul",           MUL, 6, 7, 42));
    tests.push_back(make_alu_test("mul_wrap",      MUL, 20, 20, 144));
    tests.push_back(make_alu_test("div",           DIV, 20, 3, 6));
    
    Test pb = make_alu_test("partial_block", ADD, 3, 5, 8);
    pb.threads = 1;
    pb.known_issue = true;
    tests.push_back(pb);
    Test const_only;
        const_only.name = "const_only";
        const_only.program = {
            enc_const(3, 77),     // R3 = 77
            enc_const(4, 16),     // R4 = 16, the output address
            enc(STR, 0, 4, 3),    // store R3 at the address in R4
            enc(RET, 0, 0, 0)
        };
        const_only.data = {};
        const_only.expected = { 77 };
        const_only.threads = 4;
        const_only.out_base = 16;
        tests.push_back(const_only);

        {
        Test t;
        t.name = "ldr_str";
        t.threads = 4;
        t.out_base = 16;
        t.data = {99};
        t.program = {
            enc_const(5, 0),
            enc(LDR, 3, 5, 0),
            enc_const(4, 16),
            enc(STR, 0, 4, 3),
            enc(RET, 0, 0, 0)
        };
        t.expected = {99};
        tests.push_back(t);
    }

    {
        Test t;
        t.name = "write_ro_reg";
        t.threads = 4;
        t.out_base = 16;
        t.program = {
            enc_const(15, 9),
            enc_const(4, 16),
            enc(ADD, 4, 4, 15),
            enc(STR, 0, 4, 15),
            enc(RET, 0, 0, 0)
        };
        t.expected = {0, 1, 2, 3};
        tests.push_back(t);
    }

    struct BrCase { const char* name; int a, b, mask, taken; };
    BrCase br_cases[] = {
        {"br_n_lt", 3, 5, 0b100, 1}, {"br_n_gt", 5, 3, 0b100, 0}, {"br_n_eq", 4, 4, 0b100, 0},
        {"br_z_lt", 3, 5, 0b010, 0}, {"br_z_gt", 5, 3, 0b010, 0}, {"br_z_eq", 4, 4, 0b010, 1},
        {"br_p_lt", 3, 5, 0b001, 0}, {"br_p_gt", 5, 3, 0b001, 1}, {"br_p_eq", 4, 4, 0b001, 0},
    };

    
    for (auto& c : br_cases) {
        Test t = make_branch_test(c.name, c.a, c.b, c.mask, c.taken);
        std::string n = c.name;
        if (n == "br_n_gt" || n == "br_p_gt") t.known_issue = true;
        tests.push_back(t);
    }


    int n_random = 20;                         // default; add: if (strncmp(argv[i], "+runs=", 6) == 0) n_random = atoi(argv[i] + 6);
    for (int i = 0; i < n_random; i++)
        tests.push_back(make_random_test(seed * 1000 + i, 20));



    for (int n : {2, 3, 5, 7}) {
        Test t = make_alu_test("add", ADD, 3, 5, 8);
        t.name = "partial_block_" + std::to_string(n);
        t.threads = n;
        t.known_issue = true;
        tests.push_back(t);
    }
    int passed = 0;
    for (auto& t : tests) {
        if (run_test(t, seed, max_lat)) passed++;
    }
    printf("%d/%zu tests passed\n", passed, tests.size());
    return passed == (int)tests.size() ? 0 : 1;
    
}


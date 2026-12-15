// M2 testbench shell for tiny-gpu (Verilator C++).
// Job of this file: act like the chip's surroundings. Drive clock, reset and start,
// play the part of program and data memory, then dump what the GPU did.
// It does NOT judge pass or fail. That is the scoreboard's job (M3).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include "Vgpu.h"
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

bool check_matadd(const std::vector<uint32_t>& expected, const MemModel& dmem, int base) { //compares each expected value with dmem.peek(base + i), prints the first mismatch, and returns bool
    for (size_t i = 0; i < expected.size(); i++) {
        if (expected[i] != dmem.peek(base + i)) {
            printf("check_matadd: MISMATCH at index %zu: expected %u, got %u\n", i, expected[i], dmem.peek(base + i));
            return false;
        }
    }
    return true;
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    // +seed=N picks the random memory delays. Logging the seed is what makes a
    // random failure reproducible. Never run random tests without it.
    uint32_t seed = 1; int max_lat = 3;
    for (int i = 1; i < argc; i++) {
        if (sscanf(argv[i], "+seed=%u", &seed) == 1) continue;
        sscanf(argv[i], "+maxlat=%d", &max_lat);
    }
    printf("seed=%u maxlat=%d\n", seed, max_lat);

    Vgpu* dut = new Vgpu;
    Verilated::traceEverOn(true);
    VerilatedVcdC* tfp = new VerilatedVcdC;
    dut->trace(tfp, 99); tfp->open("logs/wave.vcd");

    // Stock matadd kernel, copied from tiny-gpu/test/test_matadd.py.
    // Each word is one 16-bit instruction. A, B are 1x8 vectors in data memory.
    std::vector<uint32_t> program = {
        0b0101000011011110, 0b0011000000001111, 0b1001000100000000,
        0b1001001000001000, 0b1001001100010000, 0b0011010000010000,
        0b0111010001000000, 0b0011010100100000, 0b0111010101010000,
        0b0011011001000101, 0b0011011100110000, 0b1000000001110110,
        0b1111000000000000 };
    std::vector<uint32_t> data = {0,1,2,3,4,5,6,7, 0,1,2,3,4,5,6,7};
    const int threads = 8;

    MemModel pmem(1, 0, max_lat, seed), dmem(4, 0, max_lat, seed + 1);
    pmem.load(program); dmem.load(data);

    // Reset. Every real test starts from a known state.
    dut->reset = 1; dut->start = 0; dut->device_control_write_enable = 0;
    for (int i = 0; i < 3; i++) tick(dut, tfp);
    dut->reset = 0;

    // Program the device control register with the thread count, then start.
    dut->device_control_write_enable = 1; dut->device_control_data = threads;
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
    printf("%s after %d cycles\n", finished ? "DONE" : "TIMEOUT", cycles);

    printf("data memory 0..23:");
    for (int a = 0; a < 24; a++) printf(" %u", dmem.peek(a));
    printf("\n");

    // Scoreboard: compare the GPU's output matrix C against the reference model
    std::vector<uint32_t> A(data.begin(), data.begin() + threads);
    std::vector<uint32_t> B(data.begin() + threads, data.begin() + 2 * threads);
    std::vector<uint32_t> expected = ref_matadd(A, B);

    const bool ok = check_matadd(expected, dmem, 2 * threads);
    printf("%s\n", (finished && ok) ? "PASS" : "FAIL");  


    tfp->close(); delete tfp; delete dut;
    return (finished && ok) ? 0 : 1;   // nonzero exit code = failure, so scripts can detect it
}


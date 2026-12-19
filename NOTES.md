# NOTES: findings and leads

Findings from verifying tiny-gpu with the C++ Verilator testbench. Every lead is
written the same way: symptom, cause, evidence, impact, status. "Confirmed" means
I reproduced it in simulation, not only from reading the source.

## Summary

| # | Finding | Kind | Status |
|---|---|---|---|
| 1 | ALU compare treats operands as unsigned (alu.sv:39) | RTL bug | Confirmed by simulation |
| 2 | Width truncation warnings (dispatch.sv:73, controller.sv:75 and 85) | Lint warning | Not investigated |
| 3 | Incomplete case statements (decoder, fetcher, registers, controller) | Coverage gap | Open |
| 4 | Program memory write pins unconnected (gpu.sv:121) | Design check | Open, needs an assertion |
| 5 | Init-once variable in scheduler.sv:79 | Toolchain | Worked around in the shim |
| 6 | Hang when thread count is not a multiple of 4 (scheduler.sv) | RTL bug | Confirmed by simulation and waveform |

---

## Lead 1: ALU compare treats operands as unsigned (alu.sv:39)

**Symptom:** BRn is taken whenever the two operands differ, including when a > b.
BRp is never taken, whatever the operands are.

**Cause:** alu.sv computes three flags from `rs - rt`: greater than 0, equal to 0,
and less than 0. The operands are unsigned 8-bit values, so when rs < rt the
subtraction wraps (3 - 5 = 254). That makes "greater than 0" true whenever the
operands differ, and "less than 0" can never be true (Verilator also warns that the
compare is constant). pc.sv copies these three bits into nzp unchanged, and a branch
is taken when `nzp & mask` is nonzero.

**Evidence:** I wrote the expected values from the ISA's intent before running
(BRn only for a < b, BRz only for a == b, BRp only for a > b) and predicted that 2 of
9 branch tests would fail. Simulation matched: br_n_gt (expected 0, got 1) and
br_p_gt (expected 1, got 0) fail. The other 7 pass. br_n_lt passes by accident,
because "a != b" happens to be true when a < b.

**Impact:** The stock matmul loop uses CMP then BRn, and it works only because it
needs "loop while k != N". Any program that branches on a > b or a < b behaves
wrongly.

**Open question:** The ALU's bit order is {>0, ==0, <0}, but the branch mask is read
as {n, z, p}. Because "<0" never fires, my tests cannot tell whether the bit order is
also wrong, or only the unsigned compare. I have not separated these.

**Status:** Open. br_n_gt and br_p_gt are marked known_issue. RTL not modified.

---

## Lead 2: Width truncation warnings (dispatch.sv:73, controller.sv:75 and 85)

**Symptom:** Verilator warns that a wider value is assigned to a narrower signal.

**Cause:** Not yet traced.

**Evidence:** Warnings from `make lint` (the lint target silences them with
-Wno-WIDTHTRUNC so other warnings stay readable).

**Impact:** Probably none, since all my tests pass. Not verified: I would need a test
where the truncated bits are nonzero.

**Status:** Not investigated.

---

## Lead 3: Incomplete case statements (decoder, fetcher, registers, controller)

**Symptom:** Several `case` statements do not handle every possible value. In the
decoder, opcodes 10 to 14 are not in the ISA table.

**Cause:** The design only specifies the opcodes it uses and has no default behavior
for the rest.

**Evidence:** Verilator's CASEINCOMPLETE warnings (silenced in the lint target).

**Impact:** The behavior for an illegal opcode is unspecified, and none of my tests
exercise it.

**Status:** Open. Next step would be an illegal-opcode test and a coverage bin for it.

---

## Lead 4: Program memory write pins unconnected (gpu.sv:121)

**Symptom:** The program memory controller's write pins are not connected.

**Cause:** Program memory is read-only by design, so the unconnected pins are
probably intended.

**Evidence:** Verilator PINMISSING warning (silenced in the lint target).

**Impact:** None expected.

**Status:** Open. To confirm it properly I would write an assertion that program
memory write enable never asserts. I did not build assertions in this project.

---

## Lead 5: Init-once variable in scheduler.sv:79

**Symptom:** With the stock RTL, Verilator simulation hung. Verilator also reports
IMPLICITSTATIC at scheduler.sv:79.

**Cause:** `reg any_lsu_waiting = 1'b0;` is declared inside a procedural block. In
strict SystemVerilog, an initializer on a variable like that runs once, not every
time the block runs.

**Evidence:** My Perl shim (tools/strip_trailing_commas.pl) splits the line into a
declaration plus an assignment, and the simulation then ran.

**Impact:** Affects only toolchain portability. The shim patches a copy of the RTL in
build/, and the original files are never modified. Not verified: whether the original
flow (sv2v and iverilog) behaves differently.

**Status:** Worked around.

---

## Lead 6: Hang when thread count is not a multiple of 4 (scheduler.sv)

**Symptom:** With 1, 2, 3, 5 or 7 threads the GPU never reaches RET and the testbench
times out at 20,000 cycles. 4 and 8 threads pass. With 1, 2 and 3 threads the output
location still holds my 0xAA sentinel (170). With 5 and 7 threads, the first full
block writes the correct value and only the partial block hangs, so the failure
shows up as a timeout and not as bad data.

**Cause:** The scheduler picks the next PC from `next_pc[THREADS_PER_BLOCK-1]`, the
last thread slot. In a partial block that slot has no thread (`enable = i <
thread_count`), so its next_pc never updates from 0. The core is sent back to PC 0 on
every instruction and never executes RET. tiny-gpu has no divergence handling, so it
reads a single slot and assumes all threads agree.

**Evidence:**
- Test sweep: partial_block (1 thread) and partial_block_2, _3, _5, _7 all print
  KNOWN at 20,000 cycles. 4 and 8 threads pass in the ALU tests and matadd.
- Waveform (docs/waveform_bug.png): next_pc[0] is 01, next_pc[3] stays 00, and
  current_pc stays at 00 for the whole run. done never rises.
- With FIX_SCHED=1, which makes the shim read `next_pc[0]` in a copy of the RTL,
  partial_block finishes in 80 cycles and prints UNEXPECTED PASS. Without it, it
  prints KNOWN at 20,000 cycles.
- Waveform with the fix (docs/waveform_fix.png): current_pc steps 0 to 5 and done
  rises.

**Impact:** Any kernel launched with a thread count that is not a multiple of the
block size hangs. All my other tests use 4 or 8 threads to avoid it.

**Status:** Open. The partial_block tests are marked known_issue so the suite stays
green and alerts me if the bug is fixed. The fix was tested on a copy only, and the
original RTL is unchanged.

---

## Left out on purpose

- DIV by zero: the behavior is unspecified, so the random generator never produces it.
- Functional coverage, assertions and mutation testing: not built in this project.
# Leads to chase (not confirmed bugs, verify each with a directed test)

1. alu.sv:39 `(rs - rt < 0)`: rs and rt are unsigned 8-bit, so Verilator warns
   the comparison is constant. matmul uses `CMP` then `BRn`. Find out what the N
   flag does in simulation and whether a directed CMP test shows rs < rt setting N.
2. dispatch.sv:73 and controller.sv:75,85: width truncation warnings (32-bit
   loop var into 3-bit or 1-bit targets). Probably harmless, confirm.
3. decoder.sv:84, fetcher.sv:39, registers.sv:84, controller.sv:69: incomplete
   case statements. What happens on an illegal opcode? That is a coverage bin.
4. gpu.sv:121: the program-memory controller leaves write pins unconnected
   (read-only by design). Confirm with an assertion that it never writes.

5. Thread counts that aren't a multiples of THREADS_PER_BLOCK hang. scheduler.sv reads next_pc[THREADS_PER_BLOCK-1], which belongs to an idle thread slot in a partial block and stays 0.

6. Hang on partial blocks.
   Symptom: any thread count that is not a multiple of 4 hangs. 1, 2, 3, 5 and 7 hang. 4 and 8 pass.
   Cause: scheduler.sv picks the next instruction from next_pc[THREADS_PER_BLOCK-1], the last thread slot. In a partial block that slot is switched off and its next_pc stays 0, so the core keeps jumping back to the start and never reaches RET.
   Evidence: partial_block (1 thread) times out at 20,000 cycles. With FIX_SCHED=1, which reads thread 0's next_pc instead, the same test finishes in 80 cycles.
   Status: marked known_issue in the testbench, shown as [KNOWN].


## Lead 1: ALU compare treats operands as unsigned (alu.sv:39)

**Symptom:** BRn is taken whenever the two operands differ, including when a > b.
BRp is never taken, whatever the operands are.

**Cause:** alu.sv computes three flags from `rs - rt`: greater than 0, equal to 0,
and less than 0. The operands are unsigned 8-bit values, so when rs < rt the
subtraction wraps (3 - 5 = 254). That makes "greater than 0" true whenever the
operands differ, and "less than 0" can never be true (Verilator also warns that
the compare is constant). pc.sv copies these three bits into nzp unchanged, and a
branch is taken when `nzp & mask` is nonzero.

**Evidence:** I wrote the expected values from the ISA's intent before running
(BRn only for a < b, BRz only for a == b, BRp only for a > b) and predicted 2 of 9
branch tests would fail. Simulation matched: br_n_gt (expected 0, got 1) and
br_p_gt (expected 1, got 0) fail. The other 7 pass. br_n_lt passes by accident,
because "a != b" happens to be true there.

**Impact:** The stock matmul loop uses CMP then BRn, which works only because it
needs "loop while k != N". Any program that branches on a > b or a < b behaves
wrongly.

**Open question [CHECK]:** The ALU's bit order is {>0, ==0, <0}, but the branch mask
is read as {n, z, p}. Because "<0" never fires, my tests cannot tell whether the
bit order is also wrong, or only the unsigned compare. I have not separated these.

**Status:** Open. br_n_gt and br_p_gt are marked known_issue. RTL not modified.


## Lead 6: Hang when thread count is not a multiple of 4 (scheduler.sv)

**Symptom:** With 1 thread (partial_block, ADD 3 + 5), the GPU never reaches RET and
my testbench times out at 20,000 cycles. The output location still holds my 0xAA
sentinel (170), so nothing was written. In my earlier sandbox runs, thread counts
1, 2, 3, 5 and 7 hung and 4 and 8 passed.

**Cause:** The scheduler picks the next PC from `next_pc[THREADS_PER_BLOCK-1]`, the
last thread slot. In a partial block that slot has no thread (`enable = i <
thread_count`), so its next_pc never updates from 0. The core keeps jumping back to
PC 0 and never executes RET.

**Evidence:** With FIX_SCHED=1, which makes my Perl shim read `next_pc[0]` in a
copy of the RTL, partial_block finishes in 80 cycles and prints UNEXPECTED PASS.
Without it, it prints KNOWN at 20,000 cycles. [CHECK: waveform of current_pc not
viewed yet.]

**Impact:** Any kernel launched with a thread count that is not a multiple of the
block size hangs. All my other tests use 4 or 8 threads to avoid it.

**Status:** Open. partial_block is marked known_issue so the suite stays green and
alerts me if the bug is fixed. The fix was tested on a copy only. The original RTL
is unchanged.
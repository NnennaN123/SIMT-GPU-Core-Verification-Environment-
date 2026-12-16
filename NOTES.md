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
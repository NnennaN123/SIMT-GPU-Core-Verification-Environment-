# SIMT GPU Core Verification Environment

A C++ Verilator testbench for [tiny-gpu](https://github.com/adam-maj/tiny-gpu), an
open-source minimal SIMT GPU written in SystemVerilog. This repo contains only my
verification code. tiny-gpu is included as a git submodule and is not modified.

## What it does
- Random-latency memory model (BFM) for program and data memory
- Independent reference model of the ISA, written from the spec, not from the RTL
- Scoreboard with sentinel pre-fill so "never written" cannot look like "correct"
- 21 directed tests (ALU, memory, read-only registers, branches)
- Seeded constrained-random programs, checked against the reference model
- Perl regression runner that sweeps seeds and latency settings

## How to run
(commands: clone with --recurse-submodules, install Verilator, make sim, make regress)

## Results
(regression numbers from the real run: seeds, runs, random programs, failures)

## Bugs found
1. Hang when the thread count is not a multiple of 4 (see NOTES.md, lead 6)
2. Unsigned ALU compare breaks BRn and BRp (see NOTES.md, lead 1)
(include the two waveform screenshots here)

## Not covered
Functional coverage, assertions, DIV by zero (unspecified behavior, excluded from
the random generator), branch/load/store instructions in random programs.

## Notes on the toolchain
tiny-gpu uses a few constructs Verilator rejects, so a Perl script patches a COPY
of the RTL in build/. The original files are never modified.
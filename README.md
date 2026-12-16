# SIMT GPU core verification environment

Verification environment around the open-source tiny-gpu core
(https://github.com/adam-maj/tiny-gpu). The RTL is NOT copied here:
clone it next to this repo (or add it as a git submodule) and point
RTL_SRC at it. Check its license before publishing anything.

## Status
- [x] Toolchain: Verilator via pip, Perl shim so Verilator accepts the RTL
- [ ] M1 Stock kernels run, ISA understood
- [ ] M2 Testbench shell loads a kernel and dumps memory
- [ ] M3 Reference model + scoreboard
- [ ] M4 Directed tests (ALU done, memory and branch pending)
- [ ] M5 Constrained-random generator
- [ ] M6 Functional coverage
- [ ] M7 Assertions + mutation kill rate
- [ ] M8 Bash/Perl regression, README results, public repo

## Quick start
    pip install verilator
    git clone https://github.com/adam-maj/tiny-gpu ../tiny-gpu
    make lint

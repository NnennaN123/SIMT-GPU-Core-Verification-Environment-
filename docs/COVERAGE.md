# Coverage report

Generated 2026-12-18 from 41 test runs. Reproduce with `make coverage`.

## Summary

| Metric | Hit | Total | Coverage |
|---|---|---|---|
| Line | 64 | 66 | 97.0% |
| Branch | 96 | 98 | 98.0% |
| Expression | 25 | 35 | 71.4% |
| FSM state | 22 | 22 | 100.0% |
| FSM transition | 8 | 10 | 80.0% |
| Toggle | 2958 | 4796 | 61.7% |

## By file

| File | Line | Branch | FSM transition | Toggle |
|---|---|---|---|---|
| alu.sv | 100.0% | 100.0% | - | 100.0% |
| controller.sv | 88.9% | 91.7% | - | 54.1% |
| core.sv | - | - | - | 78.9% |
| dcr.sv | 100.0% | 100.0% | - | 27.8% |
| decoder.sv | 91.7% | 100.0% | - | 100.0% |
| dispatch.sv | 100.0% | 100.0% | - | 26.2% |
| fetcher.sv | 100.0% | 100.0% | 50.0% | 91.4% |
| gpu.sv | 100.0% | - | - | 49.4% |
| lsu.sv | 100.0% | 100.0% | - | 79.3% |
| pc.sv | 100.0% | 100.0% | - | 89.1% |
| registers.sv | 100.0% | 100.0% | - | 68.0% |
| scheduler.sv | 100.0% | 91.7% | 100.0% | 82.0% |

## Not covered

**controller.sv**

- Line: 73
- Branch: 83

**decoder.sv**

- Line: 85

**fetcher.sv**

- FSM transition: 39

**scheduler.sv**

- Branch: 83

## How to read this

- **Line**: was this statement executed at least once.
- **Branch**: did both sides of each `if` and `case` happen.
- **FSM**: which states were reached and which transitions were taken.
- **Toggle**: did each bit go 0 to 1 and 1 to 0. It is the noisiest metric, and a low number is normal here because the data and address buses are mostly small values.
- A gap is a question, not a failure. Either a test is missing, or the code cannot be reached with this program set (for example illegal opcodes).


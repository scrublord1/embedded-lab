# embedded-lab

[![CI](https://github.com/scrublord1/embedded-lab/actions/workflows/ci.yml/badge.svg)](https://github.com/scrublord1/embedded-lab/actions/workflows/ci.yml)

Firmware building blocks I use across nRF52840/Zephyr, STM32 and ESP32 work —
written as portable, HAL-independent C and verified on the host with unit
tests, test vectors and plots. Each folder is a self-contained project.

| # | Project | Status | What it proves |
|---|---|---|---|
| 01 | [Ring buffer + UART shell](01-ring-buffer-cli/) | Done | Lock-free ISR-to-main-loop data flow and a debug CLI in 2.2 KB of Cortex-M flash, 75 tests, plus an RX buffer sizing rule verified by simulation |
| 02 | [Fixed-point Q15 filters](02-fixed-point-filters/) | In progress | Q15 maths that rounds without DC bias, a drift-free moving average, an FIR that cannot overflow and an IIR biquad cascade with measured limit-cycle bounds; bit-exact against scipy-designed test vectors with proven error bounds, and a measured frequency response within 0.005 dB of the design across the passband; 55 tests so far |

Planned projects are listed in [ROADMAP.md](ROADMAP.md); day-by-day work is in
[PROGRESS.md](PROGRESS.md).

## Building any C project

```sh
cd 01-ring-buffer-cli
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Requires CMake ≥ 3.16 and GCC or Clang. CI runs every project's tests on each push.

---
Pritam Kumar · [LinkedIn](https://www.linkedin.com/in/pritam14a)

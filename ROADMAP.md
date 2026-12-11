# Roadmap

Each project takes about a week, built one tested milestone per day:
API and docs → implementation → unit tests → test vectors and plots →
edge cases and performance → README with diagrams and results.

| # | Project | Focus |
|---|---|---|
| 01 | Ring buffer + UART-style command-line shell | Lock-free SPSC buffer, line editing, command dispatch |
| 02 | Fixed-point Q15 FIR / IIR / moving-average filters | Verified against Python/scipy test vectors, frequency-response plots |
| 03 | PID controller with anti-windup and derivative filtering | Simulated DC motor / thermal plant, step-response plots |
| 04 | IMU sensor fusion | Complementary filter and 1D/2D Kalman filter on synthetic noisy data |
| 05 | Framing protocol | COBS + CRC16/CRC32 with fuzz tests |
| 06 | Event-driven state machine framework | Button debounce, device power-state demo |
| 07 | Fixed-point FFT vibration analyzer | Peak detection on synthetic vibration signals |
| 08 | Battery state-of-charge estimator | Coulomb counting + OCV table |
| 09 | Serial/UART log parser and plotter (Python) | Turning embedded logs into plots |
| 10 | Engineering calculator CLI (Python) | RC/LC filters, dividers, LDO thermal, with tests |

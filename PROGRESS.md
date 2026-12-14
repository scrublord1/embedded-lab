# Progress log

| Date | Project | Work done |
|---|---|---|
| 2026-12-11 | 01-ring-buffer-cli | Repo set up with CI. Lock-free SPSC ring buffer: API, implementation, 10 unit tests including a 200k-op randomized model check and counter-overflow test, run under ASan/UBSan. |
| 2026-12-13 | 01-ring-buffer-cli | Shell input layer: line editor (backspace/DEL, CR/LF/CRLF folding, Ctrl-C, ANSI escape filtering, overflow rejects the line) and in-place argc/argv tokenizer with quotes and escapes. 24 new unit tests under ASan/UBSan. |
| 2026-12-13 | 01-ring-buffer-cli | Command dispatch: const command table with per-command min/max argument checks, table validation at init, exact name matching, built-in column-aligned `help` / `help <cmd>`, `shell_feed()` tying line editor → tokenizer → handler with prompt and error messages. 19 new unit tests under ASan/UBSan. |
| 2026-12-13 | 01-ring-buffer-cli | Host demo: portable app with RX and TX SPSC ring buffers around the shell (ISR entry points, `led`/`status`/`stats`/`echo` commands, RX drop and high-water counters, TX back-pressure), 2-hook board port interface, raw-terminal Linux port. 13 new unit tests via a fake UART plus a byte-exact transcript test of the real binary. |
| 2026-12-14 | 01-ring-buffer-cli | **Project 01 done.** Final README (problem, Mermaid architecture, how it works, porting steps, real-product uses). RX buffer sizing simulator on the real ring buffer, checked against an independent counting oracle (8 new tests, 75 total); plot and table show peak fill = ceil(gap × baud / 10) at all 64 sweep points. Cortex-M0+/M4 footprint script: 2.2 KB flash, no .data/.bss. |

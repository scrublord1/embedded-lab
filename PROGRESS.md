# Progress log

| Date | Project | Work done |
|---|---|---|
| 2026-12-11 | 01-ring-buffer-cli | Repo set up with CI. Lock-free SPSC ring buffer: API, implementation, 10 unit tests including a 200k-op randomized model check and counter-overflow test, run under ASan/UBSan. |
| 2026-12-13 | 01-ring-buffer-cli | Shell input layer: line editor (backspace/DEL, CR/LF/CRLF folding, Ctrl-C, ANSI escape filtering, overflow rejects the line) and in-place argc/argv tokenizer with quotes and escapes. 24 new unit tests under ASan/UBSan. |
| 2026-12-13 | 01-ring-buffer-cli | Command dispatch: const command table with per-command min/max argument checks, table validation at init, exact name matching, built-in column-aligned `help` / `help <cmd>`, `shell_feed()` tying line editor → tokenizer → handler with prompt and error messages. 19 new unit tests under ASan/UBSan. |

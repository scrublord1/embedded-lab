# 01 · Ring buffer + UART command-line shell

**Status:** in progress — ring buffer, line editor and tokenizer done and
tested; command table and dispatch next.

A heap-free byte ring buffer and a small command-line shell of the kind every
MCU product ships for bring-up, factory test and field debugging. Written in
portable C99 with no HAL dependency, so the same code drops into STM32,
nRF52 (Zephyr or bare metal) and ESP32 projects. Everything is verified on the
host with unit tests.

## Ring buffer (done)

`include/ring_buffer.h` — single-producer / single-consumer byte FIFO.

| Property | How |
|---|---|
| No heap | Caller passes the storage array |
| Fast wrap | Capacity is a power of two → index is `counter & mask` |
| Uses every slot | Head/tail are free-running counters; fill level = `head - tail` |
| ISR-safe without locking | Only the producer writes `head`, only the consumer writes `tail` |
| Portable barrier | `RB_BARRIER()` defaults to a compiler barrier; override with `__DMB()` if needed |

```c
static uint8_t rx_storage[256];
static ring_buffer_t rx;

rb_init(&rx, rx_storage, sizeof(rx_storage));

void USART2_IRQHandler(void) { rb_put(&rx, (uint8_t)USART2->DR); }   /* producer */

uint8_t byte;
while (rb_get(&rx, &byte)) { handle_rx_byte(byte); }                /* consumer */
```

## Line editor (done)

`include/line_editor.h` — turns the raw byte stream from a terminal into
complete command lines. Feed it one byte at a time from the main loop.

| Input | Behaviour |
|---|---|
| Printable ASCII | Stored and echoed |
| Backspace / DEL | Erase last character, echo `\b \b` to blank it on screen |
| CR, LF or CRLF | End the line exactly once, whatever the terminal sends |
| Ctrl-C | Discard the line |
| Arrow keys, Home, Delete, Alt+key | ANSI escape sequence swallowed, never stored |
| Line too long | Extra characters rejected with a bell; the line is discarded on Enter instead of being run truncated |

```c
static char line_buf[64];
static line_editor_t ed;

le_init(&ed, line_buf, sizeof(line_buf), uart_write, NULL);

uint8_t byte;
while (rb_get(&rx, &byte)) {
    if (le_feed(&ed, (char)byte) == LE_LINE_READY) {
        run_command(le_line(&ed));
    }
}
```

## Tokenizer (done)

`include/tokenizer.h` — splits a line into `argc`/`argv` in place: no copy,
no heap. Separators become NUL bytes and `argv` points into the line buffer.

```text
led set 2 "status blink"   →   argv = {"led", "set", "2", "status blink"}
```

Supports runs of spaces/tabs, double quotes (including `""` for an empty
argument and quotes mid-word), `\"` and `\\` escapes inside quotes, and
reports unterminated quotes and too many arguments as errors instead of
guessing.

## Build and test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Tests build with AddressSanitizer and UndefinedBehaviorSanitizer by default
(`-DENABLE_SANITIZERS=OFF` to disable).

| Suite | Tests | Highlights |
|---|---|---|
| `ring_buffer` | 10 | 200,000-operation randomized check against a reference model; index counters forced past `SIZE_MAX` |
| `line_editor` | 13 | CR/LF/CRLF folding, overflow policy, Ctrl-C, escape sequences, exact echo bytes |
| `tokenizer` | 11 | Quotes and escapes, empty arguments, argument limit, unterminated quotes |

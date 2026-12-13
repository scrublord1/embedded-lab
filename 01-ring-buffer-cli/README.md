# 01 · Ring buffer + UART command-line shell

**Status:** in progress — ring buffer, line editor, tokenizer, command
dispatch and an end-to-end host demo done and tested; final write-up next.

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

## Command table and dispatch (done)

`include/shell.h` — wires the line editor and tokenizer to a constant command
table. The table is `const`, so on an MCU it sits in flash and costs no RAM.

```c
static int cmd_led(shell_t *sh, size_t argc, char *argv[])
{
    /* argc is already guaranteed to be 3: "led", index, state. */
    shell_printf(sh, "LED %s -> %s\r\n", argv[1], argv[2]);
    return 0;
}

static const shell_cmd_t commands[] = {
    /* name    usage               help             min max handler */
    { "led",  "<index> <on|off>", "Switch an LED",  2,  2,  cmd_led },
};

shell_init(&sh, commands, 1, line_buf, sizeof(line_buf), "> ", uart_write, NULL);
shell_start(&sh);                                  /* prints the prompt */

uint8_t byte;
while (rb_get(&rx, &byte)) { shell_feed(&sh, (char)byte); }
```

```text
> help
Commands:
  help [command]        List commands, or show usage of one
  led <index> <on|off>  Switch an LED
> led 1
usage: led <index> <on|off>
> led 1 on
LED 1 -> on
> blink
unknown command 'blink', type 'help'
```

| Design choice | Why |
|---|---|
| Argument count checked from the table | Handlers only validate values; the usage line is printed for free |
| Table validated once in `shell_init()` | Missing handler, duplicate name or `min > max` is caught at boot, not when a field engineer types the command |
| Exact, case-sensitive name match | A typo must never run a different command (`e` is not `erase`) |
| Built-in `help` / `help <cmd>` | Column-aligned list generated from the table, so docs cannot drift from code |
| One output callback | The whole shell needs a single "send bytes" function from the platform |
| `shell_printf()` into a fixed stack buffer | No heap; output longer than the buffer is truncated, never overflowed |
| Distinct status codes | Scripts and tests can tell unknown command, bad argument count, quote errors and handler failures apart |

## Host demo (done)

`demo/` — the whole stack running the way it would on an MCU, with the
terminal standing in for the UART. Two SPSC ring buffers, one per direction:

```text
RX:  UART RX ISR --app_uart_rx_isr()--> rx ring (256) --app_poll()--> shell
TX:  shell output --> tx ring (128) --app_uart_tx_isr()--> UART TX ISR
```

| File | Role | Portable? |
|---|---|---|
| `demo/demo_app.c` | Buffers, ISR entry points, command table (`led`, `status`, `stats`, `echo`) | Yes — unchanged on STM32/nRF52/ESP32 |
| `demo/uart_port.h` | The two hooks a board supplies: `tx_kick()` and `millis()` | Interface |
| `demo/main_host.c` | Linux/macOS port: raw terminal, RX "interrupt" per key, TX "interrupt" to stdout | Host only |

The interrupt handlers only move one byte in or out of a ring buffer; all
parsing and command execution happens in `app_poll()` in the main loop, so
interrupt latency does not depend on what the commands do. When the TX
buffer is full the writer waits for the TX interrupt to free space instead of
dropping output, which is why the 300-byte `help` listing arrives intact
through a 128-byte buffer. The `stats` command reports dropped RX bytes and
the RX high-water mark — the numbers you need to size the buffers on real
hardware.

```sh
./build/shell_demo                         # interactive, Ctrl-D to quit
./build/shell_demo demo/demo_session.txt   # replay a scripted session
```

```text
> led 2 on
LED 2 on
> led 7 on
led: index must be 0..3
> echo "hello   world" from the host
hello   world from the host
> stats
rx: 92 bytes, 0 dropped, peak fill 64/256
tx: 637 bytes, 0 waits for buffer space (128-byte buffer)
```

In interactive mode the terminal is put in raw mode, so keys arrive exactly
as a serial terminal sends them (Enter = CR, Backspace = DEL, Ctrl-C = 0x03,
arrows = escape sequences) and the portable line editor does all the work.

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
| `shell` | 19 | Table validation, dispatch, argument-count checks, exact help output, byte-by-byte feed with prompt, over-long lines, `printf` truncation |
| `demo_app` | 13 | Fake UART port; RX burst overflow counted and recovered from; `help` intact through a slow UART that sends one byte per kick; LED argument validation incl. 26-digit index |
| `demo_session` | 1 | Runs the real `shell_demo` binary on a scripted session and compares the whole terminal transcript byte for byte |

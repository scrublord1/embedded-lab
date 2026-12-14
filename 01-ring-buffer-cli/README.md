# 01 · Ring buffer + UART command-line shell

**Status:** done — 74 unit tests + 1 end-to-end transcript test, all under
AddressSanitizer and UndefinedBehaviorSanitizer.

A heap-free byte ring buffer and a small command-line shell of the kind every
MCU product ships for bring-up, factory test and field debugging. Written in
portable C99 with no HAL dependency, so the same code drops into STM32,
nRF52 (Zephyr or bare metal) and ESP32 projects. About 2.2 KB of flash on a
Cortex-M, verified on the host with unit tests, a scripted terminal session
and a buffer-sizing simulation.

## The problem

A UART delivers bytes whenever the other side sends them; the firmware reads
them whenever the main loop gets round to it. Three things go wrong in
almost every first attempt:

1. **Lost bytes.** The RX interrupt has nowhere to put a byte while the main
   loop is busy (erasing flash, waiting on I2C), so characters vanish.
2. **Races.** The interrupt and the main loop share an index, and a buffer
   that "usually works" corrupts data once in a few million bytes.
3. **Unusable consoles.** Backspace, CR vs. LF, arrow keys and quoted
   arguments are handled ad hoc, so the debug CLI that engineers and the
   factory rely on is fragile and every command parses its own arguments.

This project fixes all three with small, separately tested pieces: a
lock-free single-producer/single-consumer (SPSC) ring buffer, a line editor,
an in-place tokenizer and a table-driven command dispatcher — plus a tool
that tells you how big the RX buffer must be.

## Architecture

```mermaid
flowchart LR
    RXISR["UART RX interrupt"] -- "rb_put()" --> RXB[("RX ring buffer<br/>256 B")]
    RXB -- "rb_get() in app_poll()" --> LE["Line editor<br/>echo, backspace, CR/LF"]
    LE -- "complete line" --> TOK["Tokenizer<br/>argc / argv in place"]
    TOK --> DISP["Dispatcher<br/>const command table"]
    DISP --> H["Command handlers<br/>led, status, stats, echo, help"]
    LE -- "echo" --> TXB[("TX ring buffer<br/>128 B")]
    H -- "shell_printf() via rb_write()" --> TXB
    TXB -- "rb_get()" --> TXISR["UART TX interrupt"]
```

Interrupts only move single bytes in or out of a ring buffer. Everything
else runs in the main loop, so interrupt latency stays a few instructions
no matter what a command does.

## How it works

### Ring buffer — `include/ring_buffer.h`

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

The producer writes the byte, issues the barrier, then publishes the new
`head`; the consumer reads the byte, issues the barrier, then publishes the
new `tail`. Because each index has exactly one writer and the counters are
never wrapped, `head - tail` is correct even after `head` overflows
`SIZE_MAX` (unsigned arithmetic is modulo 2^N).

### Line editor — `include/line_editor.h`

Turns the raw byte stream from a terminal into complete command lines.

| Input | Behaviour |
|---|---|
| Printable ASCII | Stored and echoed |
| Backspace / DEL | Erase last character, echo `\b \b` to blank it on screen |
| CR, LF or CRLF | End the line exactly once, whatever the terminal sends |
| Ctrl-C | Discard the line |
| Arrow keys, Home, Delete, Alt+key | ANSI escape sequence swallowed, never stored |
| Line too long | Extra characters rejected with a bell; the line is discarded on Enter instead of being run truncated |

### Tokenizer — `include/tokenizer.h`

Splits a line into `argc`/`argv` in place: separators become NUL bytes and
`argv` points into the line buffer, so there is no copy and no heap.

```text
led set 2 "status blink"   →   argv = {"led", "set", "2", "status blink"}
```

Handles runs of spaces/tabs, double quotes (including `""` for an empty
argument), `\"` and `\\` escapes, and reports unterminated quotes and too
many arguments as errors instead of guessing.

### Command table and dispatch — `include/shell.h`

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

| Design choice | Why |
|---|---|
| `const` command table | Lives in flash on an MCU, costs no RAM |
| Argument count checked from the table | Handlers only validate values; the usage line is printed for free |
| Table validated once in `shell_init()` | Missing handler, duplicate name or `min > max` is caught at boot, not in the field |
| Exact, case-sensitive name match | A typo must never run a different command (`e` is not `erase`) |
| Built-in `help` / `help <cmd>` | Generated from the table, so docs cannot drift from code |
| One output callback | The whole shell needs a single "send bytes" function from the platform |
| `shell_printf()` into a fixed stack buffer | No heap; long output is truncated, never overflowed |

### Host demo — `demo/`

The whole stack running as it would on an MCU, with the terminal standing in
for the UART.

| File | Role | Portable? |
|---|---|---|
| `demo/demo_app.c` | Buffers, ISR entry points, command table (`led`, `status`, `stats`, `echo`) | Yes — unchanged on STM32/nRF52/ESP32 |
| `demo/uart_port.h` | The two hooks a board supplies: `tx_kick()` and `millis()` | Interface |
| `demo/main_host.c` | Linux/macOS port: raw terminal, RX "interrupt" per key, TX "interrupt" to stdout | Host only |

When the TX buffer is full the writer waits for the TX interrupt to free
space instead of dropping output, which is why the 300-byte `help` listing
arrives intact through a 128-byte buffer.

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

## Build and run

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure

./build/shell_demo                         # interactive, Ctrl-D to quit
./build/shell_demo demo/demo_session.txt   # replay a scripted session
```

Tests build with AddressSanitizer and UndefinedBehaviorSanitizer by default
(`-DENABLE_SANITIZERS=OFF` to disable). Library code compiles with
`-Wall -Wextra -Wpedantic -Wconversion -Werror`.

Regenerate the results below:

```sh
python3 tools/plot_rx_sizing.py build/rx_sizing docs/rx_buffer_sizing.png
tools/footprint.sh                         # needs arm-none-eabi-gcc
```

## Results

### Tests

| Suite | Tests | Highlights |
|---|---|---|
| `ring_buffer` | 10 | 200,000-operation randomized check against a reference model; index counters forced past `SIZE_MAX` |
| `line_editor` | 13 | CR/LF/CRLF folding, overflow policy, Ctrl-C, escape sequences, exact echo bytes |
| `tokenizer` | 11 | Quotes and escapes, empty arguments, argument limit, unterminated quotes |
| `shell` | 19 | Table validation, dispatch, argument-count checks, exact help output, byte-by-byte feed with prompt, over-long lines, `printf` truncation |
| `demo_app` | 13 | Fake UART port; RX burst overflow counted and recovered from; `help` intact through a UART that sends one byte per kick |
| `rx_sim` | 8 | Sizing simulator matches an independent counting oracle on 150 baud/interval/capacity combinations; byte arriving at the drain instant |
| `demo_session` | 1 | Runs the real `shell_demo` binary on a scripted session and compares the whole terminal transcript byte for byte |
| **Total** | **75** | |

### How big must the RX buffer be?

![RX buffer sizing](docs/rx_buffer_sizing.png)

`tools/rx_sim.c` streams bytes through the real ring buffer at the exact
8N1 byte rate and drains it once per main-loop gap. The simulated peak fill
equals the closed-form bound **ceil(gap × baud / 10)** at all 64 sweep
points, so the rule of thumb is safe to use directly:

> RX buffer bytes ≥ longest main-loop gap (ms) × baud ÷ 10,000, rounded up to a power of two.

| Baud | 1 ms gap | 5 ms gap | 10 ms gap | 20 ms gap | 50 ms gap |
|---|---|---|---|---|---|
| 9600 | 1 → 1 | 5 → 8 | 10 → 16 | 20 → 32 | 48 → 64 |
| 115200 | 12 → 16 | 58 → 64 | 116 → 128 | 231 → 256 | 576 → 1024 |
| 460800 | 47 → 64 | 231 → 256 | 461 → 512 | 922 → 1024 | 2304 → 4096 |
| 1000000 | 100 → 128 | 500 → 512 | 1000 → 1024 | 2000 → 2048 | 5000 → 8192 |

Each cell is *peak bytes → smallest power-of-two buffer*. The right panel
shows the cost of getting it wrong: with a 10 ms gap at 115200 baud, a
64-byte buffer loses 44% of the incoming bytes. Add margin on real hardware
for interrupt latency and for gaps you have not measured — the demo's
`stats` command reports the actual peak fill.

### Footprint on Cortex-M

Measured with `tools/footprint.sh` (GCC 13.2, `-Os`, Thumb). Code only;
`memcpy` and `vsnprintf` come from the C library.

| Module | Cortex-M0+ flash | Cortex-M4 flash | Largest stack frame (M4) |
|---|---|---|---|
| `ring_buffer` | 346 B | 328 B | 24 B |
| `line_editor` | 396 B | 420 B | 32 B |
| `tokenizer` | 168 B | 148 B | 20 B |
| `shell` | 1309 B | 1331 B | 148 B |
| **Total** | **2219 B** | **2227 B** | |

RAM per instance, besides the buffers you pass in: `ring_buffer_t` 16 B,
`line_editor_t` 24 B, `shell_t` 52 B. No `.data` or `.bss` in any module.

## Porting to a real MCU

1. Add `src/*.c`, `include/` and `demo/demo_app.c` to the firmware build.
2. Call `app_uart_rx_isr(byte)` from the UART RX interrupt and
   `app_uart_tx_isr(&byte)` from the TX-empty interrupt.
3. Implement `tx_kick()` (enable the TX-empty interrupt) and `millis()`
   (a tick counter) in a `uart_port_t`.
4. Call `app_poll()` from the main loop, and size the RX buffer from the
   table above.
5. On multi-core parts or with DMA, define `RB_BARRIER()` as `__DMB()`
   before including `ring_buffer.h`.

## Where this is used in real products

- **Debug and factory-test consoles.** Zephyr's shell subsystem (used by the
  nRF Connect SDK) and ESP-IDF's `esp_console` give products a UART CLI of
  this shape; production lines use one to run self-tests, write serial
  numbers and calibrate sensors before a unit ships.
- **AT-command modems and modules.** Cellular, Wi-Fi and BLE modules from
  Quectel, u-blox and Espressif are driven by text commands over UART; both
  the module and the host MCU parse lines out of an RX ring buffer.
- **Serial data streams.** GPS receivers (NMEA sentences), Bluetooth HCI over
  UART and RS-485 sensor buses all need an interrupt-fed RX buffer sized for
  the worst main-loop gap.
- **Operating-system FIFOs.** The Linux kernel's `kfifo` uses the same
  power-of-two capacity and free-running `in`/`out` counters for lock-free
  single-producer/single-consumer queues between interrupt and process
  context.

## Files

| Path | Contents |
|---|---|
| `include/`, `src/` | Portable library: ring buffer, line editor, tokenizer, shell |
| `demo/` | Portable demo application, board port interface, Linux host port, scripted session |
| `test/` | Unit tests and the single-header test harness |
| `tools/rx_sim.[ch]`, `tools/rx_sizing.c` | RX buffer sizing simulator and its CSV front end |
| `tools/plot_rx_sizing.py` | Draws `docs/rx_buffer_sizing.png` from the simulator output |
| `tools/footprint.sh` | Cortex-M flash, stack and RAM measurement |

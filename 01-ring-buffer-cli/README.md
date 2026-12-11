# 01 · Ring buffer + UART command-line shell

**Status:** in progress — ring buffer core done and tested; shell next.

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

## Build and test

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Tests build with AddressSanitizer and UndefinedBehaviorSanitizer by default
(`-DENABLE_SANITIZERS=OFF` to disable). The suite includes a 200,000-operation
randomized test against a reference model and a test that forces the index
counters to overflow past `SIZE_MAX`.

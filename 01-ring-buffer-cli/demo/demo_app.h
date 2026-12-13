/**
 * @file demo_app.h
 * @brief Portable shell demo: UART ISRs -> ring buffers -> shell -> commands.
 *
 * This is the code that would run unchanged on an MCU. It owns two SPSC ring
 * buffers, one per direction:
 *
 * @code
 *   RX: UART RX ISR --app_uart_rx_isr()--> rx ring --app_poll()--> shell
 *   TX: shell output --> tx ring --app_uart_tx_isr()--> UART TX ISR
 * @endcode
 *
 * The interrupt handlers only move single bytes in and out of the buffers;
 * all parsing and command execution happens in app_poll() in the main loop,
 * so interrupt latency stays a few instructions regardless of what the
 * commands do.
 *
 * Commands: led, status, stats, echo, plus the shell's built-in help.
 *
 * Constraints: app_poll() and anything that prints must run in thread
 * (main-loop) context, never from an ISR, because a full TX buffer makes the
 * writer wait for the TX interrupt to free space.
 */
#ifndef DEMO_APP_H
#define DEMO_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "uart_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief RX ring buffer capacity in bytes (power of two). */
#ifndef APP_RX_BUF_SIZE
#define APP_RX_BUF_SIZE 256u
#endif

/** @brief TX ring buffer capacity in bytes (power of two). */
#ifndef APP_TX_BUF_SIZE
#define APP_TX_BUF_SIZE 128u
#endif

/** @brief Longest command line in characters, plus one for the NUL. */
#ifndef APP_LINE_BUF_SIZE
#define APP_LINE_BUF_SIZE 64u
#endif

/** @brief Number of simulated LEDs controlled by the "led" command. */
#define APP_NUM_LEDS 4u

/** @brief UART traffic counters, reported by the "stats" command. */
typedef struct {
    uint32_t rx_bytes;    /**< Bytes received by the RX ISR (stored or not). */
    uint32_t rx_dropped;  /**< Bytes lost because the RX buffer was full. */
    uint32_t rx_peak;     /**< Highest RX buffer fill level seen. */
    uint32_t tx_bytes;    /**< Bytes handed to the transmitter. */
    uint32_t tx_waits;    /**< Times output had to wait for TX buffer space. */
} app_uart_stats_t;

/**
 * @brief Initialise buffers, shell and LEDs, then print a banner and prompt.
 *
 * Calling it again fully resets the application.
 *
 * @param port Board hooks; must outlive the application. Both hooks are
 *             required.
 * @return 0 on success, -1 if @p port or one of its hooks is NULL.
 */
int app_init(const uart_port_t *port);

/**
 * @brief Store one received byte (RX producer). Call from the UART RX ISR.
 *
 * Never blocks. If the RX buffer is full the byte is dropped and counted in
 * app_uart_stats_t::rx_dropped.
 *
 * @param byte Received byte.
 */
void app_uart_rx_isr(uint8_t byte);

/**
 * @brief Fetch the next byte to send (TX consumer). Call from the TX ISR.
 * @param byte Destination for the byte.
 * @return true if a byte was fetched, false if there is nothing to send
 *         (the port should then stop the transmitter / disable TXE).
 */
bool app_uart_tx_isr(uint8_t *byte);

/**
 * @brief Main-loop work: feed every buffered RX byte to the shell.
 *
 * Runs any command whose line was completed. Returns when the RX buffer is
 * empty, so it can share the main loop with other tasks.
 */
void app_poll(void);

/**
 * @brief Snapshot of the UART counters.
 * @param out Destination; must not be NULL.
 */
void app_uart_stats(app_uart_stats_t *out);

/**
 * @brief Current state of a simulated LED.
 * @param index LED number, 0 .. APP_NUM_LEDS - 1.
 * @return true if the LED is on; false if off or @p index is out of range.
 */
bool app_led_state(size_t index);

#ifdef __cplusplus
}
#endif

#endif /* DEMO_APP_H */

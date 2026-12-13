/**
 * @file demo_app.c
 * @brief Portable shell demo: two SPSC ring buffers around a command shell.
 */
#include "demo_app.h"

#include <string.h>

#include "ring_buffer.h"
#include "shell.h"

/** Board hooks supplied to app_init(). */
static const uart_port_t *g_port;

static uint8_t rx_storage[APP_RX_BUF_SIZE];
static uint8_t tx_storage[APP_TX_BUF_SIZE];
static ring_buffer_t rx_rb;  /**< Written by RX ISR, read by app_poll(). */
static ring_buffer_t tx_rb;  /**< Written by shell output, read by TX ISR. */

static char line_buf[APP_LINE_BUF_SIZE];
static shell_t g_shell;

static bool g_leds[APP_NUM_LEDS];

/**
 * Traffic counters. After app_init() each field has exactly one writer (an
 * ISR or the main loop) and is a single aligned word, so no locking is needed
 * to read them.
 */
static volatile uint32_t rx_bytes;
static volatile uint32_t rx_dropped;
static volatile uint32_t rx_peak;
static volatile uint32_t tx_bytes;
static volatile uint32_t tx_waits;

/* ------------------------------------------------------------------------ */
/* UART plumbing                                                            */
/* ------------------------------------------------------------------------ */

void app_uart_rx_isr(uint8_t byte)
{
    uint32_t fill;

    rx_bytes++;
    if (!rb_put(&rx_rb, byte)) {
        rx_dropped++;
        return;
    }
    fill = (uint32_t)rb_count(&rx_rb);
    if (fill > rx_peak) {
        rx_peak = fill;
    }
}

bool app_uart_tx_isr(uint8_t *byte)
{
    if (!rb_get(&tx_rb, byte)) {
        return false;
    }
    tx_bytes++;
    return true;
}

/**
 * Shell output callback: queue bytes for the TX ISR.
 *
 * When the buffer is full the caller waits for the TX interrupt to drain it
 * instead of dropping output, so a long "help" listing arrives intact even
 * though the TX buffer is smaller than the text.
 */
static void uart_write(void *ctx, const char *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    (void)ctx;
    while (len > 0u) {
        const size_t n = rb_write(&tx_rb, p, len);

        p += n;
        len -= n;
        g_port->tx_kick(g_port->ctx);
        if (len > 0u) {
            tx_waits++;
            while (rb_is_full(&tx_rb)) {
                g_port->tx_kick(g_port->ctx);
            }
        }
    }
}

/* ------------------------------------------------------------------------ */
/* Commands                                                                 */
/* ------------------------------------------------------------------------ */

/**
 * Parse a decimal LED index. Digits only (no sign, no spaces), and the value
 * must be below APP_NUM_LEDS; checking inside the loop also rules out
 * overflow on absurdly long inputs.
 */
static bool parse_led_index(const char *s, size_t *out)
{
    size_t value = 0u;

    if (*s == '\0') {
        return false;
    }
    for (; *s != '\0'; s++) {
        if (*s < '0' || *s > '9') {
            return false;
        }
        value = value * 10u + (size_t)(*s - '0');
        if (value >= APP_NUM_LEDS) {
            return false;
        }
    }
    *out = value;
    return true;
}

static int cmd_led(shell_t *sh, size_t argc, char *argv[])
{
    size_t index;

    (void)argc;
    if (!parse_led_index(argv[1], &index)) {
        shell_printf(sh, "led: index must be 0..%u\r\n", APP_NUM_LEDS - 1u);
        return 1;
    }
    if (strcmp(argv[2], "on") == 0) {
        g_leds[index] = true;
    } else if (strcmp(argv[2], "off") == 0) {
        g_leds[index] = false;
    } else if (strcmp(argv[2], "toggle") == 0) {
        g_leds[index] = !g_leds[index];
    } else {
        shell_puts(sh, "led: state must be on, off or toggle\r\n");
        return 1;
    }
    shell_printf(sh, "LED %u %s\r\n", (unsigned)index, g_leds[index] ? "on" : "off");
    return 0;
}

static int cmd_status(shell_t *sh, size_t argc, char *argv[])
{
    const uint32_t ms = g_port->millis(g_port->ctx);
    size_t i;

    (void)argc;
    (void)argv;
    shell_printf(sh, "uptime: %lu.%03lu s\r\n", (unsigned long)(ms / 1000u),
                 (unsigned long)(ms % 1000u));
    shell_puts(sh, "leds:  ");
    for (i = 0; i < APP_NUM_LEDS; i++) {
        shell_printf(sh, " %u=%s", (unsigned)i, g_leds[i] ? "on" : "off");
    }
    shell_puts(sh, "\r\n");
    return 0;
}

static int cmd_stats(shell_t *sh, size_t argc, char *argv[])
{
    app_uart_stats_t s;

    (void)argc;
    (void)argv;
    app_uart_stats(&s);
    shell_printf(sh, "rx: %lu bytes, %lu dropped, peak fill %lu/%u\r\n",
                 (unsigned long)s.rx_bytes, (unsigned long)s.rx_dropped,
                 (unsigned long)s.rx_peak, (unsigned)APP_RX_BUF_SIZE);
    shell_printf(sh, "tx: %lu bytes, %lu waits for buffer space (%u-byte buffer)\r\n",
                 (unsigned long)s.tx_bytes, (unsigned long)s.tx_waits,
                 (unsigned)APP_TX_BUF_SIZE);
    return 0;
}

static int cmd_echo(shell_t *sh, size_t argc, char *argv[])
{
    size_t i;

    for (i = 1; i < argc; i++) {
        shell_puts(sh, argv[i]);
        shell_puts(sh, (i + 1u < argc) ? " " : "");
    }
    shell_puts(sh, "\r\n");
    return 0;
}

static const shell_cmd_t commands[] = {
    /* name      usage                         help                              min max */
    { "led",    "<0-3> <on|off|toggle>", "Switch a simulated LED",          2u, 2u, cmd_led },
    { "status", "",                      "Show uptime and LED states",      0u, 0u, cmd_status },
    { "stats",  "",                      "Show UART ring buffer counters",  0u, 0u, cmd_stats },
    { "echo",   "[text...]",             "Print the arguments (quotes ok)", 0u, SHELL_MAX_ARGS - 1u, cmd_echo },
};

/* ------------------------------------------------------------------------ */
/* Application entry points                                                 */
/* ------------------------------------------------------------------------ */

int app_init(const uart_port_t *port)
{
    if (port == NULL || port->tx_kick == NULL || port->millis == NULL) {
        return -1;
    }
    g_port = port;

    if (rb_init(&rx_rb, rx_storage, sizeof(rx_storage)) != RB_OK ||
        rb_init(&tx_rb, tx_storage, sizeof(tx_storage)) != RB_OK) {
        return -1;
    }
    rx_bytes = 0u;
    rx_dropped = 0u;
    rx_peak = 0u;
    tx_bytes = 0u;
    tx_waits = 0u;
    memset(g_leds, 0, sizeof(g_leds));

    if (shell_init(&g_shell, commands, sizeof(commands) / sizeof(commands[0]),
                   line_buf, sizeof(line_buf), "> ", uart_write, NULL) != SHELL_OK) {
        return -1;
    }
    shell_puts(&g_shell, "\r\nembedded-lab shell demo - type 'help'\r\n");
    shell_start(&g_shell);
    return 0;
}

void app_poll(void)
{
    uint8_t byte;

    while (rb_get(&rx_rb, &byte)) {
        (void)shell_feed(&g_shell, (char)byte);
    }
}

void app_uart_stats(app_uart_stats_t *out)
{
    out->rx_bytes = rx_bytes;
    out->rx_dropped = rx_dropped;
    out->rx_peak = rx_peak;
    out->tx_bytes = tx_bytes;
    out->tx_waits = tx_waits;
}

bool app_led_state(size_t index)
{
    return index < APP_NUM_LEDS && g_leds[index];
}

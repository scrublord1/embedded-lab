/**
 * @file test_demo_app.c
 * @brief Tests for the portable shell demo through a fake UART port.
 *
 * The fake port plays both interrupts: bytes are "received" by calling
 * app_uart_rx_isr(), and tx_kick() "transmits" by pulling bytes with
 * app_uart_tx_isr() into a capture buffer. A per-kick byte budget simulates
 * a UART that is slower than the code producing output.
 */
#include "demo_app.h"
#include "test_harness.h"

#include <stdio.h>
#include <string.h>

#define BANNER "\r\nembedded-lab shell demo - type 'help'\r\n> "

static char out[4096];
static size_t out_len;
static size_t drain_per_kick;  /* 0 = send everything on each kick */
static uint32_t fake_ms;

static void fake_tx_kick(void *ctx)
{
    size_t sent = 0;
    uint8_t byte;

    (void)ctx;
    while ((drain_per_kick == 0u || sent < drain_per_kick) && app_uart_tx_isr(&byte)) {
        if (out_len + 1u < sizeof(out)) {
            out[out_len++] = (char)byte;
            out[out_len] = '\0';
        }
        sent++;
    }
}

static uint32_t fake_millis(void *ctx)
{
    (void)ctx;
    return fake_ms;
}

static const uart_port_t fake_port = { fake_tx_kick, fake_millis, NULL };

static void clear_output(void)
{
    out_len = 0;
    out[0] = '\0';
}

/** Let the "UART" finish sending whatever is still queued. */
static void flush_tx(void)
{
    const size_t saved = drain_per_kick;

    drain_per_kick = 0u;
    fake_tx_kick(NULL);
    drain_per_kick = saved;
}

/** Receive a string byte by byte, running the main loop after each byte. */
static void type(const char *s)
{
    for (; *s != '\0'; s++) {
        app_uart_rx_isr((uint8_t)*s);
        app_poll();
    }
    flush_tx();
}

static int setup(void)
{
    drain_per_kick = 0u;
    fake_ms = 0u;
    clear_output();
    if (app_init(&fake_port) != 0) {
        return -1;
    }
    clear_output();
    return 0;
}

static void test_init_rejects_incomplete_port(void)
{
    const uart_port_t no_kick = { NULL, fake_millis, NULL };
    const uart_port_t no_clock = { fake_tx_kick, NULL, NULL };

    TEST_ASSERT_EQ(-1, app_init(NULL));
    TEST_ASSERT_EQ(-1, app_init(&no_kick));
    TEST_ASSERT_EQ(-1, app_init(&no_clock));
}

static void test_init_prints_banner_and_prompt(void)
{
    clear_output();
    TEST_ASSERT_EQ(0, app_init(&fake_port));
    TEST_ASSERT(strcmp(out, BANNER) == 0);
}

static void test_led_on_off_toggle(void)
{
    TEST_ASSERT_EQ(0, setup());

    type("led 2 on\r");
    TEST_ASSERT(strcmp(out, "led 2 on\r\nLED 2 on\r\n> ") == 0);
    TEST_ASSERT(app_led_state(2));
    TEST_ASSERT(!app_led_state(1));

    type("led 2 toggle\r");
    TEST_ASSERT(!app_led_state(2));
    type("led 2 toggle\r");
    TEST_ASSERT(app_led_state(2));
    type("led 2 off\r");
    TEST_ASSERT(!app_led_state(2));
    TEST_ASSERT(!app_led_state(APP_NUM_LEDS));
}

static void test_led_rejects_bad_index(void)
{
    static const char *const bad[] = {
        "led 4 on\r", "led x on\r", "led -1 on\r", "led 1x on\r", "led \"\" on\r",
        "led 99999999999999999999999999 on\r",
    };
    size_t i;

    TEST_ASSERT_EQ(0, setup());
    for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        clear_output();
        type(bad[i]);
        TEST_ASSERT(strstr(out, "led: index must be 0..3\r\n> ") != NULL);
    }
    for (i = 0; i < APP_NUM_LEDS; i++) {
        TEST_ASSERT(!app_led_state(i));
    }
}

static void test_led_rejects_bad_state(void)
{
    TEST_ASSERT_EQ(0, setup());
    type("led 1 blink\r");
    TEST_ASSERT(strstr(out, "led: state must be on, off or toggle\r\n> ") != NULL);
    TEST_ASSERT(!app_led_state(1));

    clear_output();
    type("led 1\r");
    TEST_ASSERT(strstr(out, "usage: led <0-3> <on|off|toggle>\r\n> ") != NULL);
}

static void test_status_reports_uptime_and_leds(void)
{
    TEST_ASSERT_EQ(0, setup());
    type("led 1 on\r");
    type("led 3 on\r");
    fake_ms = 12045u;
    clear_output();
    type("status\r");
    TEST_ASSERT(strcmp(out, "status\r\n"
                            "uptime: 12.045 s\r\n"
                            "leds:   0=off 1=on 2=off 3=on\r\n"
                            "> ") == 0);
}

static void test_echo_keeps_quoted_spaces(void)
{
    TEST_ASSERT_EQ(0, setup());
    type("echo  a   \"b  c\" d\r");
    TEST_ASSERT(strcmp(out, "echo  a   \"b  c\" d\r\na b  c d\r\n> ") == 0);
}

static void test_stats_counts_traffic(void)
{
    char expected[256];

    TEST_ASSERT_EQ(0, setup());
    type("stats\r");
    /* TX bytes sent before the report: banner + prompt + echoed "stats\r\n". */
    (void)snprintf(expected, sizeof(expected),
                   "stats\r\n"
                   "rx: 6 bytes, 0 dropped, peak fill 1/%u\r\n"
                   "tx: %u bytes, 0 waits for buffer space (%u-byte buffer)\r\n"
                   "> ",
                   (unsigned)APP_RX_BUF_SIZE, (unsigned)(strlen(BANNER) + 7u),
                   (unsigned)APP_TX_BUF_SIZE);
    TEST_ASSERT(strcmp(out, expected) == 0);
}

static void test_rx_overflow_drops_and_counts(void)
{
    app_uart_stats_t s;
    size_t i;

    TEST_ASSERT_EQ(0, setup());
    /* A burst arrives while the main loop is busy: nothing drains the RX buffer. */
    for (i = 0; i < APP_RX_BUF_SIZE + 44u; i++) {
        app_uart_rx_isr((uint8_t)'a');
    }
    app_uart_stats(&s);
    TEST_ASSERT_EQ(APP_RX_BUF_SIZE + 44u, s.rx_bytes);
    TEST_ASSERT_EQ(44, s.rx_dropped);
    TEST_ASSERT_EQ(APP_RX_BUF_SIZE, s.rx_peak);

    /* The stored bytes form an over-long line, which the shell refuses. */
    app_poll();
    clear_output();
    type("\r");
    TEST_ASSERT(strcmp(out, "\r\nerror: line too long\r\n> ") == 0);

    /* The shell recovers and the next command works. */
    clear_output();
    type("led 0 on\r");
    TEST_ASSERT(app_led_state(0));
}

static const char expected_help[] =
    "help\r\n"
    "Commands:\r\n"
    "  help [command]             List commands, or show usage of one\r\n"
    "  led <0-3> <on|off|toggle>  Switch a simulated LED\r\n"
    "  status                     Show uptime and LED states\r\n"
    "  stats                      Show UART ring buffer counters\r\n"
    "  echo [text...]             Print the arguments (quotes ok)\r\n"
    "> ";

static void test_help_output_complete_with_fast_uart(void)
{
    app_uart_stats_t s;

    TEST_ASSERT_EQ(0, setup());
    TEST_ASSERT(sizeof(expected_help) - 1u > APP_TX_BUF_SIZE);
    type("help\r");
    TEST_ASSERT(strcmp(out, expected_help) == 0);
    app_uart_stats(&s);
    TEST_ASSERT_EQ(0, s.tx_waits);
}

static void test_help_output_complete_with_slow_uart(void)
{
    app_uart_stats_t s;

    TEST_ASSERT_EQ(0, setup());
    /* Each kick sends only one byte, so the TX buffer fills and the writer
     * must wait; no byte may be lost or reordered. */
    drain_per_kick = 1u;
    type("help\r");
    TEST_ASSERT(strcmp(out, expected_help) == 0);
    app_uart_stats(&s);
    TEST_ASSERT(s.tx_waits > 0u);
}

static void test_tx_isr_reports_empty(void)
{
    uint8_t byte = 0xAAu;

    TEST_ASSERT_EQ(0, setup());
    TEST_ASSERT(!app_uart_tx_isr(&byte));
    TEST_ASSERT_EQ(0xAA, byte);
}

static void test_reinit_resets_state(void)
{
    app_uart_stats_t s;

    TEST_ASSERT_EQ(0, setup());
    type("led 3 on\r");
    TEST_ASSERT(app_led_state(3));
    TEST_ASSERT_EQ(0, setup());
    TEST_ASSERT(!app_led_state(3));
    app_uart_stats(&s);
    TEST_ASSERT_EQ(0, s.rx_bytes);
    TEST_ASSERT_EQ(strlen(BANNER), s.tx_bytes);
}

int main(void)
{
    RUN_TEST(test_init_rejects_incomplete_port);
    RUN_TEST(test_init_prints_banner_and_prompt);
    RUN_TEST(test_led_on_off_toggle);
    RUN_TEST(test_led_rejects_bad_index);
    RUN_TEST(test_led_rejects_bad_state);
    RUN_TEST(test_status_reports_uptime_and_leds);
    RUN_TEST(test_echo_keeps_quoted_spaces);
    RUN_TEST(test_stats_counts_traffic);
    RUN_TEST(test_rx_overflow_drops_and_counts);
    RUN_TEST(test_help_output_complete_with_fast_uart);
    RUN_TEST(test_help_output_complete_with_slow_uart);
    RUN_TEST(test_tx_isr_reports_empty);
    RUN_TEST(test_reinit_resets_state);
    return TEST_REPORT();
}

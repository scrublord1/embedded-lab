/**
 * @file main_host.c
 * @brief Linux/macOS port of the shell demo: the terminal plays the UART.
 *
 * Usage:
 * @code
 *   shell_demo            interactive: raw terminal, Ctrl-D to quit
 *   shell_demo FILE       replay FILE as if it were typed, then exit
 * @endcode
 *
 * Mapping to a real board:
 * - Every byte read from the terminal is passed to app_uart_rx_isr(), exactly
 *   what a UART RX interrupt would do.
 * - tx_kick() plays the TX-empty interrupt: it pulls bytes with
 *   app_uart_tx_isr() until the TX buffer is empty and writes them to stdout.
 * - The loop then calls app_poll(), like a firmware main loop.
 *
 * In interactive mode the terminal is switched to raw mode so that keys
 * arrive one by one, unechoed and untranslated, the way a serial terminal
 * sends them: Enter is CR, Backspace is DEL, Ctrl-C is byte 0x03 and arrow
 * keys are ANSI escape sequences. All of that is handled by the portable
 * line editor, not by the terminal.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "demo_app.h"

/** Byte that ends an interactive session (Ctrl-D). */
#define KEY_QUIT 0x04u

static struct termios saved_termios;
static int raw_mode_active;
static struct timespec start_time;

static void restore_terminal(void)
{
    if (raw_mode_active) {
        (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_termios);
        raw_mode_active = 0;
    }
}

/** Put the terminal into raw mode; restored automatically at exit. */
static int enable_raw_mode(void)
{
    struct termios raw;

    if (tcgetattr(STDIN_FILENO, &saved_termios) != 0) {
        return -1;
    }
    raw = saved_termios;
    raw.c_iflag &= ~(tcflag_t)(BRKINT | ICRNL | INLCR | IGNCR | ISTRIP | IXON);
    raw.c_oflag &= ~(tcflag_t)OPOST;
    raw.c_lflag &= ~(tcflag_t)(ECHO | ICANON | ISIG | IEXTEN);
    raw.c_cflag |= (tcflag_t)CS8;
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) {
        return -1;
    }
    raw_mode_active = 1;
    return atexit(restore_terminal);
}

/** TX "interrupt": drain the TX ring buffer to stdout. */
static void host_tx_kick(void *ctx)
{
    uint8_t byte;

    (void)ctx;
    while (app_uart_tx_isr(&byte)) {
        (void)putchar(byte);
    }
    (void)fflush(stdout);
}

static uint32_t host_millis(void *ctx)
{
    struct timespec now;
    long long ms;

    (void)ctx;
    (void)clock_gettime(CLOCK_MONOTONIC, &now);
    ms = (long long)(now.tv_sec - start_time.tv_sec) * 1000LL +
         (long long)(now.tv_nsec - start_time.tv_nsec) / 1000000LL;
    return (uint32_t)ms;
}

static const uart_port_t host_port = { host_tx_kick, host_millis, NULL };

int main(int argc, char *argv[])
{
    int fd = STDIN_FILENO;
    int interactive;
    unsigned char chunk[64];

    if (argc > 2) {
        (void)fprintf(stderr, "usage: %s [script]\n", argv[0]);
        return 2;
    }
    if (argc == 2 && freopen(argv[1], "rb", stdin) == NULL) {
        perror(argv[1]);
        return 1;
    }
    interactive = isatty(fd);
    if (interactive && enable_raw_mode() != 0) {
        perror("raw mode");
        return 1;
    }

    (void)clock_gettime(CLOCK_MONOTONIC, &start_time);
    if (app_init(&host_port) != 0) {
        (void)fprintf(stderr, "app_init failed\n");
        return 1;
    }

    for (;;) {
        const ssize_t n = read(fd, chunk, sizeof(chunk));
        ssize_t i;

        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            break;
        }
        for (i = 0; i < n; i++) {
            if (interactive && chunk[i] == KEY_QUIT) {
                (void)fputs("\r\n", stdout);
                return 0;
            }
            app_uart_rx_isr(chunk[i]);
        }
        app_poll();
    }
    (void)fputs("\n", stdout);
    return 0;
}

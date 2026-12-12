/**
 * @file test_shell.c
 * @brief Unit tests for command dispatch, argument checking and help.
 */
#include "shell.h"
#include "test_harness.h"

#include <string.h>

/* Captured shell output. */
static char out[1024];
static size_t out_len;

static void capture(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    if (out_len + len < sizeof(out)) {
        memcpy(&out[out_len], data, len);
        out_len += len;
        out[out_len] = '\0';
    }
}

static void clear_output(void)
{
    out_len = 0;
    out[0] = '\0';
}

/* Record of the last handler call. */
static int calls;
static size_t seen_argc;
static char seen_argv[SHELL_MAX_ARGS][32];
static int led_result;

static void record(size_t argc, char *argv[])
{
    size_t i;

    calls++;
    seen_argc = argc;
    for (i = 0; i < argc && i < SHELL_MAX_ARGS; i++) {
        strncpy(seen_argv[i], argv[i], sizeof(seen_argv[i]) - 1u);
        seen_argv[i][sizeof(seen_argv[i]) - 1u] = '\0';
    }
}

static int cmd_led(shell_t *sh, size_t argc, char *argv[])
{
    (void)sh;
    record(argc, argv);
    return led_result;
}

static int cmd_echo(shell_t *sh, size_t argc, char *argv[])
{
    size_t i;

    record(argc, argv);
    for (i = 1; i < argc; i++) {
        shell_printf(sh, "%s%s", argv[i], (i + 1u < argc) ? " " : "\r\n");
    }
    return 0;
}

static int cmd_reboot(shell_t *sh, size_t argc, char *argv[])
{
    (void)sh;
    record(argc, argv);
    return 0;
}

static const shell_cmd_t commands[] = {
    { "led", "<index> <on|off>", "Switch an LED", 2u, 2u, cmd_led },
    { "echo", "[text...]", "Print the arguments", 0u, SHELL_MAX_ARGS - 1u, cmd_echo },
    { "reboot", "", "Restart the device", 0u, 0u, cmd_reboot },
};

#define NUM_COMMANDS (sizeof(commands) / sizeof(commands[0]))

static shell_t sh;
static char line_buf[32];
static char exec_buf[128];

static void setup(void)
{
    calls = 0;
    seen_argc = 0;
    led_result = 0;
    memset(seen_argv, 0, sizeof(seen_argv));
    (void)shell_init(&sh, commands, NUM_COMMANDS, line_buf, sizeof(line_buf),
                     "> ", capture, NULL);
    clear_output();
}

/** Copy @p text into a writable buffer and execute it. */
static shell_status_t exec(const char *text)
{
    strncpy(exec_buf, text, sizeof(exec_buf) - 1u);
    exec_buf[sizeof(exec_buf) - 1u] = '\0';
    return shell_execute(&sh, exec_buf);
}

/** Feed a string byte by byte; return the last non-PENDING status. */
static shell_status_t feed(const char *text)
{
    shell_status_t last = SHELL_PENDING;

    while (*text != '\0') {
        const shell_status_t st = shell_feed(&sh, *text++);
        if (st != SHELL_PENDING) {
            last = st;
        }
    }
    return last;
}

static void test_init_rejects_invalid_arguments(void)
{
    shell_t s;
    char buf[8];

    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(NULL, commands, NUM_COMMANDS, buf, sizeof(buf), "> ", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, commands, NUM_COMMANDS, NULL, sizeof(buf), "> ", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, commands, NUM_COMMANDS, buf, 1u, "> ", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, commands, NUM_COMMANDS, buf, sizeof(buf), "> ", NULL, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, NULL, 1u, buf, sizeof(buf), "> ", capture, NULL));
    TEST_ASSERT_EQ(SHELL_OK, shell_init(&s, NULL, 0u, buf, sizeof(buf), NULL, capture, NULL));
}

static void test_init_rejects_bad_command_tables(void)
{
    static const shell_cmd_t no_handler[] = { { "a", "", "", 0u, 0u, NULL } };
    static const shell_cmd_t no_name[] = { { NULL, "", "", 0u, 0u, cmd_reboot } };
    static const shell_cmd_t empty_name[] = { { "", "", "", 0u, 0u, cmd_reboot } };
    static const shell_cmd_t space_in_name[] = { { "a b", "", "", 0u, 0u, cmd_reboot } };
    static const shell_cmd_t min_above_max[] = { { "a", "", "", 2u, 1u, cmd_reboot } };
    static const shell_cmd_t duplicate[] = {
        { "a", "", "", 0u, 0u, cmd_reboot },
        { "b", "", "", 0u, 0u, cmd_reboot },
        { "a", "", "", 0u, 0u, cmd_reboot },
    };
    static const shell_cmd_t shadows_help[] = { { "help", "", "", 0u, 0u, cmd_reboot } };
    shell_t s;
    char buf[8];

    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, no_handler, 1u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, no_name, 1u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, empty_name, 1u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, space_in_name, 1u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, min_above_max, 1u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, duplicate, 3u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_OK, shell_init(&s, duplicate, 2u, buf, sizeof(buf), "", capture, NULL));
    TEST_ASSERT_EQ(SHELL_EINVAL, shell_init(&s, shadows_help, 1u, buf, sizeof(buf), "", capture, NULL));
}

static void test_dispatches_with_argc_argv(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_OK, exec("led 2 on"));
    TEST_ASSERT_EQ(1, calls);
    TEST_ASSERT_EQ(3, seen_argc);
    TEST_ASSERT_EQ(0, strcmp("led", seen_argv[0]));
    TEST_ASSERT_EQ(0, strcmp("2", seen_argv[1]));
    TEST_ASSERT_EQ(0, strcmp("on", seen_argv[2]));
    TEST_ASSERT_EQ(0, out_len);
}

static void test_quoted_arguments_reach_handler(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_OK, exec("echo \"hello  world\" !"));
    TEST_ASSERT_EQ(3, seen_argc);
    TEST_ASSERT_EQ(0, strcmp("hello  world", seen_argv[1]));
    TEST_ASSERT_EQ(0, strcmp("hello  world !\r\n", out));
}

static void test_blank_line_runs_nothing(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_EMPTY, exec(""));
    TEST_ASSERT_EQ(SHELL_EMPTY, exec("   \t "));
    TEST_ASSERT_EQ(0, calls);
    TEST_ASSERT_EQ(0, out_len);
}

static void test_unknown_command(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_UNKNOWN_COMMAND, exec("blink 3"));
    TEST_ASSERT_EQ(0, calls);
    TEST_ASSERT_EQ(0, strcmp("unknown command 'blink', type 'help'\r\n", out));
}

static void test_names_match_exactly(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_UNKNOWN_COMMAND, exec("le 1 on"));
    TEST_ASSERT_EQ(SHELL_UNKNOWN_COMMAND, exec("leds 1 on"));
    TEST_ASSERT_EQ(SHELL_UNKNOWN_COMMAND, exec("LED 1 on"));
    TEST_ASSERT_EQ(0, calls);
}

static void test_wrong_argument_count_prints_usage(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_BAD_ARG_COUNT, exec("led 1"));
    TEST_ASSERT_EQ(0, strcmp("usage: led <index> <on|off>\r\n", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_BAD_ARG_COUNT, exec("led 1 on now"));
    TEST_ASSERT_EQ(0, strcmp("usage: led <index> <on|off>\r\n", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_BAD_ARG_COUNT, exec("reboot now"));
    TEST_ASSERT_EQ(0, strcmp("usage: reboot\r\n", out));
    TEST_ASSERT_EQ(0, calls);
}

static void test_handler_failure_is_reported(void)
{
    setup();
    led_result = -5;
    TEST_ASSERT_EQ(SHELL_COMMAND_FAILED, exec("led 9 on"));
    TEST_ASSERT_EQ(-5, shell_last_result(&sh));
    TEST_ASSERT_EQ(0, out_len);
    led_result = 0;
    TEST_ASSERT_EQ(SHELL_OK, exec("led 1 on"));
    TEST_ASSERT_EQ(0, shell_last_result(&sh));
}

static void test_tokenizer_errors_are_reported(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_UNTERMINATED_QUOTE, exec("echo \"oops"));
    TEST_ASSERT_EQ(0, strcmp("error: unterminated quote\r\n", out));
    clear_output();
    /* SHELL_MAX_ARGS words are allowed in total, including the name. */
    TEST_ASSERT_EQ(SHELL_OK, exec("echo 1 2 3 4 5 6 7"));
    clear_output();
    TEST_ASSERT_EQ(SHELL_TOO_MANY_ARGS, exec("echo 1 2 3 4 5 6 7 8"));
    TEST_ASSERT_EQ(0, strcmp("error: more than 7 arguments\r\n", out));
    TEST_ASSERT_EQ(1, calls);
}

static void test_help_lists_commands_aligned(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_OK, exec("help"));
    TEST_ASSERT_EQ(0, strcmp(
        "Commands:\r\n"
        "  help [command]        List commands, or show usage of one\r\n"
        "  led <index> <on|off>  Switch an LED\r\n"
        "  echo [text...]        Print the arguments\r\n"
        "  reboot                Restart the device\r\n",
        out));
}

static void test_help_for_one_command(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_OK, exec("help led"));
    TEST_ASSERT_EQ(0, strcmp("usage: led <index> <on|off>\r\nSwitch an LED\r\n", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_OK, exec("help help"));
    TEST_ASSERT_EQ(0, strcmp("usage: help [command]\r\nList commands, or show usage of one\r\n", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_COMMAND_FAILED, exec("help nope"));
    TEST_ASSERT_EQ(0, strcmp("help: no command 'nope'\r\n", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_BAD_ARG_COUNT, exec("help led echo"));
}

static void test_help_with_empty_table(void)
{
    char buf[8];

    TEST_ASSERT_EQ(SHELL_OK, shell_init(&sh, NULL, 0u, buf, sizeof(buf), "", capture, NULL));
    clear_output();
    TEST_ASSERT_EQ(SHELL_OK, shell_execute(&sh, strcpy(exec_buf, "help")));
    TEST_ASSERT_EQ(0, strcmp(
        "Commands:\r\n"
        "  help [command]  List commands, or show usage of one\r\n", out));
}

static void test_feed_runs_line_and_reprompts(void)
{
    setup();
    shell_start(&sh);
    TEST_ASSERT_EQ(SHELL_OK, feed("led 1 on\r"));
    TEST_ASSERT_EQ(1, calls);
    TEST_ASSERT_EQ(0, strcmp("> led 1 on\r\n> ", out));
    /* The LF of a CRLF must not run the command twice or print a prompt. */
    TEST_ASSERT_EQ(SHELL_PENDING, shell_feed(&sh, '\n'));
    TEST_ASSERT_EQ(1, calls);
    TEST_ASSERT_EQ(0, strcmp("> led 1 on\r\n> ", out));
}

static void test_feed_handles_backspace_before_dispatch(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_OK, feed("lef\bd 3 offx\x7f\n"));
    TEST_ASSERT_EQ(1, calls);
    TEST_ASSERT_EQ(0, strcmp("led", seen_argv[0]));
    TEST_ASSERT_EQ(0, strcmp("off", seen_argv[2]));
}

static void test_feed_reports_errors_and_reprompts(void)
{
    setup();
    TEST_ASSERT_EQ(SHELL_UNKNOWN_COMMAND, feed("x\r"));
    TEST_ASSERT_EQ(0, strcmp("x\r\nunknown command 'x', type 'help'\r\n> ", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_EMPTY, feed("\r"));
    TEST_ASSERT_EQ(0, strcmp("\r\n> ", out));
    clear_output();
    TEST_ASSERT_EQ(SHELL_EMPTY, feed("reboot\x03"));
    TEST_ASSERT_EQ(0, strcmp("reboot^C\r\n> ", out));
    TEST_ASSERT_EQ(0, calls);
}

static void test_feed_rejects_overlong_line(void)
{
    setup();
    /* line_buf holds 31 characters; the 32nd and later are refused. */
    TEST_ASSERT_EQ(SHELL_LINE_TOO_LONG, feed("echo 123456789012345678901234567890\r"));
    TEST_ASSERT_EQ(0, calls);
    TEST_ASSERT(strstr(out, "\r\nerror: line too long\r\n> ") != NULL);
    /* The shell recovers for the next line. */
    TEST_ASSERT_EQ(SHELL_OK, feed("reboot\r"));
    TEST_ASSERT_EQ(1, calls);
}

static void test_printf_truncates_safely(void)
{
    char big[SHELL_PRINTF_BUF_SIZE * 2u];

    setup();
    memset(big, 'a', sizeof(big) - 1u);
    big[sizeof(big) - 1u] = '\0';
    shell_printf(&sh, "%s", big);
    TEST_ASSERT_EQ(SHELL_PRINTF_BUF_SIZE - 1u, out_len);
    clear_output();
    shell_printf(&sh, "v=%d.%02u", 3, 7u);
    TEST_ASSERT_EQ(0, strcmp("v=3.07", out));
}

static void test_user_pointer_reaches_handlers(void)
{
    int board = 42;

    setup();
    TEST_ASSERT(shell_user(&sh) == NULL);
    shell_set_user(&sh, &board);
    TEST_ASSERT(shell_user(&sh) == &board);
}

int main(void)
{
    RUN_TEST(test_init_rejects_invalid_arguments);
    RUN_TEST(test_init_rejects_bad_command_tables);
    RUN_TEST(test_dispatches_with_argc_argv);
    RUN_TEST(test_quoted_arguments_reach_handler);
    RUN_TEST(test_blank_line_runs_nothing);
    RUN_TEST(test_unknown_command);
    RUN_TEST(test_names_match_exactly);
    RUN_TEST(test_wrong_argument_count_prints_usage);
    RUN_TEST(test_handler_failure_is_reported);
    RUN_TEST(test_tokenizer_errors_are_reported);
    RUN_TEST(test_help_lists_commands_aligned);
    RUN_TEST(test_help_for_one_command);
    RUN_TEST(test_help_with_empty_table);
    RUN_TEST(test_feed_runs_line_and_reprompts);
    RUN_TEST(test_feed_handles_backspace_before_dispatch);
    RUN_TEST(test_feed_reports_errors_and_reprompts);
    RUN_TEST(test_feed_rejects_overlong_line);
    RUN_TEST(test_printf_truncates_safely);
    RUN_TEST(test_user_pointer_reaches_handlers);
    return TEST_REPORT();
}

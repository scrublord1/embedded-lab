/**
 * @file test_line_editor.c
 * @brief Unit tests for the UART shell line editor.
 */
#include "line_editor.h"
#include "test_harness.h"

#include <string.h>

#define LINE_SIZE 8u

static char storage[LINE_SIZE];
static line_editor_t le;

/* Captured echo output. */
static char echo_buf[256];
static size_t echo_len;

static void capture(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    if (echo_len + len < sizeof(echo_buf)) {
        memcpy(&echo_buf[echo_len], data, len);
        echo_len += len;
        echo_buf[echo_len] = '\0';
    }
}

static void setup(void)
{
    echo_len = 0;
    echo_buf[0] = '\0';
    (void)le_init(&le, storage, sizeof(storage), capture, NULL);
}

/** Feed a string; return the event produced by its last byte. */
static le_event_t feed(const char *s)
{
    le_event_t ev = LE_PENDING;

    while (*s != '\0') {
        ev = le_feed(&le, *s++);
    }
    return ev;
}

static void test_init_rejects_invalid_arguments(void)
{
    char buf[4];

    TEST_ASSERT_EQ(LE_EINVAL, le_init(NULL, buf, sizeof(buf), NULL, NULL));
    TEST_ASSERT_EQ(LE_EINVAL, le_init(&le, NULL, sizeof(buf), NULL, NULL));
    TEST_ASSERT_EQ(LE_EINVAL, le_init(&le, buf, 1, NULL, NULL));
    TEST_ASSERT_EQ(LE_OK, le_init(&le, buf, 2, NULL, NULL));
    TEST_ASSERT_EQ(0, le_length(&le));
    TEST_ASSERT_EQ(0, strcmp("", le_line(&le)));
}

static void test_typed_line_is_stored_and_echoed(void)
{
    setup();
    TEST_ASSERT_EQ(LE_PENDING, feed("led 1"));
    TEST_ASSERT_EQ(5, le_length(&le));
    TEST_ASSERT_EQ(LE_LINE_READY, feed("\r"));
    TEST_ASSERT_EQ(0, strcmp("led 1", le_line(&le)));
    TEST_ASSERT_EQ(0, strcmp("led 1\r\n", echo_buf));
}

static void test_backspace_and_del_erase_last_character(void)
{
    setup();
    feed("lee\b");
    TEST_ASSERT_EQ(0, strcmp("le", le_line(&le)));
    feed("dx\x7f");
    TEST_ASSERT_EQ(0, strcmp("led", le_line(&le)));
    TEST_ASSERT_EQ(0, strcmp("lee\b \bdx\b \b", echo_buf));
}

static void test_backspace_on_empty_line_is_silent(void)
{
    setup();
    TEST_ASSERT_EQ(LE_PENDING, feed("\b\x7f\b"));
    TEST_ASSERT_EQ(0, le_length(&le));
    TEST_ASSERT_EQ(0, echo_len);
}

static void test_cr_lf_and_crlf_each_end_one_line(void)
{
    setup();
    TEST_ASSERT_EQ(LE_LINE_READY, feed("a\n"));
    TEST_ASSERT_EQ(0, strcmp("a", le_line(&le)));
    TEST_ASSERT_EQ(LE_LINE_READY, feed("b\r"));
    TEST_ASSERT_EQ(0, strcmp("b", le_line(&le)));

    /* The LF of CRLF must not produce a second, empty line. */
    TEST_ASSERT_EQ(LE_PENDING, le_feed(&le, '\n'));
    TEST_ASSERT_EQ(LE_LINE_READY, feed("c\r"));
    TEST_ASSERT_EQ(0, strcmp("c", le_line(&le)));

    /* Two Enter presses in CRLF mode give one empty line, not three. */
    TEST_ASSERT_EQ(LE_PENDING, le_feed(&le, '\n'));
    TEST_ASSERT_EQ(LE_LINE_READY, le_feed(&le, '\r'));
    TEST_ASSERT_EQ(0, le_length(&le));
    TEST_ASSERT_EQ(LE_PENDING, le_feed(&le, '\n'));
}

static void test_overflow_rejects_characters_and_discards_line(void)
{
    setup();
    /* 8-byte buffer: 7 characters + NUL. */
    TEST_ASSERT_EQ(LE_PENDING, feed("1234567"));
    TEST_ASSERT_EQ(7, le_length(&le));
    TEST_ASSERT_EQ(LE_PENDING, feed("89"));
    TEST_ASSERT_EQ(7, le_length(&le));
    TEST_ASSERT_EQ(0, strcmp("1234567\a\a", echo_buf));

    /* Erasing after an overflow does not rescue the line. */
    feed("\b");
    TEST_ASSERT_EQ(LE_LINE_TOO_LONG, feed("\r"));
    TEST_ASSERT_EQ(0, le_length(&le));

    /* The next line is accepted normally. */
    TEST_ASSERT_EQ(LE_LINE_READY, feed("ok\r"));
    TEST_ASSERT_EQ(0, strcmp("ok", le_line(&le)));
}

static void test_exactly_full_line_is_accepted(void)
{
    setup();
    TEST_ASSERT_EQ(LE_LINE_READY, feed("1234567\n"));
    TEST_ASSERT_EQ(0, strcmp("1234567", le_line(&le)));
}

static void test_ctrl_c_cancels_line(void)
{
    setup();
    TEST_ASSERT_EQ(LE_LINE_CANCELLED, feed("reboot\x03"));
    TEST_ASSERT_EQ(0, le_length(&le));
    TEST_ASSERT_EQ(0, strcmp("reboot^C\r\n", echo_buf));
    TEST_ASSERT_EQ(LE_LINE_READY, feed("help\r"));
    TEST_ASSERT_EQ(0, strcmp("help", le_line(&le)));
}

static void test_escape_sequences_are_swallowed(void)
{
    setup();
    /* Up arrow, Left arrow, Delete key (ESC [ 3 ~) and Alt+x. */
    feed("a\x1b[A" "b\x1b[D" "c\x1b[3~" "d\x1bx" "e");
    TEST_ASSERT_EQ(LE_LINE_READY, feed("\r"));
    TEST_ASSERT_EQ(0, strcmp("abcde", le_line(&le)));
    TEST_ASSERT_EQ(0, strcmp("abcde\r\n", echo_buf));
}

static void test_other_control_and_non_ascii_bytes_are_ignored(void)
{
    setup();
    feed("a\tb\x01" "c\x80" "d\xff");
    TEST_ASSERT_EQ(LE_LINE_READY, feed("\r"));
    TEST_ASSERT_EQ(0, strcmp("abcd", le_line(&le)));
}

static void test_line_stays_valid_until_next_byte(void)
{
    setup();
    feed("first\r");
    TEST_ASSERT_EQ(0, strcmp("first", le_line(&le)));
    TEST_ASSERT_EQ(0, strcmp("first", le_line(&le)));
    TEST_ASSERT_EQ(LE_PENDING, le_feed(&le, 'x'));
    TEST_ASSERT_EQ(0, strcmp("x", le_line(&le)));
}

static void test_works_without_echo_callback(void)
{
    char buf[16];

    TEST_ASSERT_EQ(LE_OK, le_init(&le, buf, sizeof(buf), NULL, NULL));
    TEST_ASSERT_EQ(LE_LINE_READY, feed("ab\bc\x03" "x\r"));
    TEST_ASSERT_EQ(0, strcmp("x", le_line(&le)));
}

static void test_reset_discards_partial_input(void)
{
    setup();
    feed("abc\x1b[");
    le_reset(&le);
    /* 'Z' would have ended the CSI sequence if the reset had not cleared it. */
    TEST_ASSERT_EQ(LE_LINE_READY, feed("Z\r"));
    TEST_ASSERT_EQ(0, strcmp("Z", le_line(&le)));
}

int main(void)
{
    RUN_TEST(test_init_rejects_invalid_arguments);
    RUN_TEST(test_typed_line_is_stored_and_echoed);
    RUN_TEST(test_backspace_and_del_erase_last_character);
    RUN_TEST(test_backspace_on_empty_line_is_silent);
    RUN_TEST(test_cr_lf_and_crlf_each_end_one_line);
    RUN_TEST(test_overflow_rejects_characters_and_discards_line);
    RUN_TEST(test_exactly_full_line_is_accepted);
    RUN_TEST(test_ctrl_c_cancels_line);
    RUN_TEST(test_escape_sequences_are_swallowed);
    RUN_TEST(test_other_control_and_non_ascii_bytes_are_ignored);
    RUN_TEST(test_line_stays_valid_until_next_byte);
    RUN_TEST(test_works_without_echo_callback);
    RUN_TEST(test_reset_discards_partial_input);
    return TEST_REPORT();
}

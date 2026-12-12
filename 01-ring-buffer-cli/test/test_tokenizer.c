/**
 * @file test_tokenizer.c
 * @brief Unit tests for the in-place command-line tokenizer.
 */
#include "tokenizer.h"
#include "test_harness.h"

#include <string.h>

#define MAX_ARGS 4u

static char line[64];
static char *argv_[MAX_ARGS];
static size_t argc_;

/** Copy @p text into the writable line buffer and split it. */
static tok_status_t split(const char *text)
{
    strncpy(line, text, sizeof(line) - 1u);
    line[sizeof(line) - 1u] = '\0';
    memset(argv_, 0, sizeof(argv_));
    argc_ = 99;
    return tok_split(line, argv_, MAX_ARGS, &argc_);
}

static void test_rejects_invalid_arguments(void)
{
    char buf[] = "a";
    char *av[1];
    size_t ac = 7;

    TEST_ASSERT_EQ(TOK_EINVAL, tok_split(NULL, av, 1, &ac));
    TEST_ASSERT_EQ(0, ac);
    TEST_ASSERT_EQ(TOK_EINVAL, tok_split(buf, NULL, 1, &ac));
    TEST_ASSERT_EQ(TOK_EINVAL, tok_split(buf, av, 0, &ac));
    TEST_ASSERT_EQ(TOK_EINVAL, tok_split(buf, av, 1, NULL));
}

static void test_splits_on_spaces(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("led set 3"));
    TEST_ASSERT_EQ(3, argc_);
    TEST_ASSERT_EQ(0, strcmp("led", argv_[0]));
    TEST_ASSERT_EQ(0, strcmp("set", argv_[1]));
    TEST_ASSERT_EQ(0, strcmp("3", argv_[2]));
}

static void test_collapses_runs_of_spaces_and_tabs(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("  \tgpio \t read\t  7  "));
    TEST_ASSERT_EQ(3, argc_);
    TEST_ASSERT_EQ(0, strcmp("gpio", argv_[0]));
    TEST_ASSERT_EQ(0, strcmp("read", argv_[1]));
    TEST_ASSERT_EQ(0, strcmp("7", argv_[2]));
}

static void test_blank_line_has_no_arguments(void)
{
    TEST_ASSERT_EQ(TOK_OK, split(""));
    TEST_ASSERT_EQ(0, argc_);
    TEST_ASSERT_EQ(TOK_OK, split(" \t  "));
    TEST_ASSERT_EQ(0, argc_);
}

static void test_arguments_point_into_the_line(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("ab cd"));
    TEST_ASSERT(argv_[0] == &line[0]);
    TEST_ASSERT(argv_[1] == &line[3]);
}

static void test_quotes_group_words(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("echo \"hello  world\" !"));
    TEST_ASSERT_EQ(3, argc_);
    TEST_ASSERT_EQ(0, strcmp("echo", argv_[0]));
    TEST_ASSERT_EQ(0, strcmp("hello  world", argv_[1]));
    TEST_ASSERT_EQ(0, strcmp("!", argv_[2]));
}

static void test_empty_quotes_give_empty_argument(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("set name \"\""));
    TEST_ASSERT_EQ(3, argc_);
    TEST_ASSERT_EQ(0, strcmp("", argv_[2]));
}

static void test_quotes_inside_an_argument(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("a\"b c\"d e"));
    TEST_ASSERT_EQ(2, argc_);
    TEST_ASSERT_EQ(0, strcmp("ab cd", argv_[0]));
    TEST_ASSERT_EQ(0, strcmp("e", argv_[1]));
}

static void test_escapes_inside_quotes(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("say \"\\\"hi\\\" \\\\ \\n\" C:\\x"));
    TEST_ASSERT_EQ(3, argc_);
    /* \" -> ", \\ -> \, other escapes kept literally. */
    TEST_ASSERT_EQ(0, strcmp("\"hi\" \\ \\n", argv_[1]));
    /* Outside quotes a backslash is an ordinary character. */
    TEST_ASSERT_EQ(0, strcmp("C:\\x", argv_[2]));
}

static void test_unterminated_quote_is_an_error(void)
{
    TEST_ASSERT_EQ(TOK_UNTERMINATED_QUOTE, split("echo \"oops"));
    TEST_ASSERT_EQ(0, argc_);
    TEST_ASSERT_EQ(TOK_UNTERMINATED_QUOTE, split("echo \"a\\\""));
    TEST_ASSERT_EQ(0, argc_);
}

static void test_argument_limit(void)
{
    TEST_ASSERT_EQ(TOK_OK, split("a b c d"));
    TEST_ASSERT_EQ(MAX_ARGS, argc_);
    TEST_ASSERT_EQ(TOK_OK, split("a b c d   "));
    TEST_ASSERT_EQ(MAX_ARGS, argc_);
    TEST_ASSERT_EQ(TOK_TOO_MANY_ARGS, split("a b c d e"));
    TEST_ASSERT_EQ(0, argc_);
}

int main(void)
{
    RUN_TEST(test_rejects_invalid_arguments);
    RUN_TEST(test_splits_on_spaces);
    RUN_TEST(test_collapses_runs_of_spaces_and_tabs);
    RUN_TEST(test_blank_line_has_no_arguments);
    RUN_TEST(test_arguments_point_into_the_line);
    RUN_TEST(test_quotes_group_words);
    RUN_TEST(test_empty_quotes_give_empty_argument);
    RUN_TEST(test_quotes_inside_an_argument);
    RUN_TEST(test_escapes_inside_quotes);
    RUN_TEST(test_unterminated_quote_is_an_error);
    RUN_TEST(test_argument_limit);
    return TEST_REPORT();
}

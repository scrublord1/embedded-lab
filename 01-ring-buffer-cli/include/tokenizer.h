/**
 * @file tokenizer.h
 * @brief In-place command-line tokenizer producing argc/argv.
 *
 * Splits a line such as
 * @code
 *   led set 2 "status blink"
 * @endcode
 * into argv = {"led", "set", "2", "status blink"} without copying or
 * allocating: separators are overwritten with NUL and argv points into the
 * original buffer.
 *
 * Rules:
 * - Arguments are separated by one or more spaces or tabs.
 * - Double quotes group text containing spaces; "" is an empty argument.
 *   Quotes may appear mid-argument: a"b c"d gives one argument "ab cd".
 * - Inside quotes, \" gives a literal quote and \\ a literal backslash.
 *   Any other backslash is kept as is.
 *
 * Portability: plain C99, no heap, no HAL dependency.
 */
#ifndef TOKENIZER_H
#define TOKENIZER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Status codes returned by tok_split(). */
typedef enum {
    TOK_OK = 0,                 /**< Line split successfully. */
    TOK_EINVAL = -1,            /**< NULL argument or @p max_args is 0. */
    TOK_TOO_MANY_ARGS = -2,     /**< More than @p max_args arguments. */
    TOK_UNTERMINATED_QUOTE = -3 /**< A double quote was never closed. */
} tok_status_t;

/**
 * @brief Split a NUL-terminated line into arguments, in place.
 *
 * @param line     Writable NUL-terminated string; modified in place. On error
 *                 its contents are unspecified.
 * @param argv     Output array of at least @p max_args pointers into @p line.
 * @param max_args Capacity of @p argv; must be at least 1.
 * @param argc     Output: number of arguments found (0 for a blank line,
 *                 0 on error).
 * @return TOK_OK on success, otherwise an error code.
 */
tok_status_t tok_split(char *line, char *argv[], size_t max_args, size_t *argc);

#ifdef __cplusplus
}
#endif

#endif /* TOKENIZER_H */

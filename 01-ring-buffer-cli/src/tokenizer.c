/**
 * @file tokenizer.c
 * @brief In-place command-line tokenizer producing argc/argv.
 */
#include "tokenizer.h"

#include <stdbool.h>

static bool is_separator(char c)
{
    return c == ' ' || c == '\t';
}

tok_status_t tok_split(char *line, char *argv[], size_t max_args, size_t *argc)
{
    char *r;
    size_t n = 0;

    if (argc != NULL) {
        *argc = 0;
    }
    if (line == NULL || argv == NULL || argc == NULL || max_args == 0u) {
        return TOK_EINVAL;
    }

    r = line;
    for (;;) {
        char *w;
        bool in_quote = false;
        char end;

        while (is_separator(*r)) {
            r++;
        }
        if (*r == '\0') {
            break;
        }
        if (n == max_args) {
            return TOK_TOO_MANY_ARGS;
        }

        /*
         * Copy the argument onto itself, dropping quotes and escape
         * backslashes. The write pointer w never passes the read pointer r,
         * so this is safe in place.
         */
        w = r;
        argv[n++] = w;
        while (*r != '\0' && (in_quote || !is_separator(*r))) {
            if (*r == '"') {
                in_quote = !in_quote;
                r++;
                continue;
            }
            if (in_quote && *r == '\\' && (r[1] == '"' || r[1] == '\\')) {
                r++;
            }
            *w++ = *r++;
        }
        if (in_quote) {
            return TOK_UNTERMINATED_QUOTE;
        }

        end = *r;   /* Read before terminating: w may equal r. */
        *w = '\0';
        if (end == '\0') {
            break;
        }
        r++;
    }

    *argc = n;
    return TOK_OK;
}

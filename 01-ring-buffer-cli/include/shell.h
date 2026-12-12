/**
 * @file shell.h
 * @brief Command table, dispatch and built-in help for a UART shell.
 *
 * The shell ties the pieces of this project together:
 *
 * @code
 *   UART ISR -> ring buffer -> line editor -> tokenizer -> command table
 * @endcode
 *
 * Commands are described by a constant table, so on an MCU the table lives
 * in flash and costs no RAM:
 *
 * @code
 *   static int cmd_led(shell_t *sh, size_t argc, char *argv[]);
 *
 *   static const shell_cmd_t commands[] = {
 *       { "led", "<index> <on|off>", "Switch an LED", 2, 2, cmd_led },
 *   };
 * @endcode
 *
 * Before a handler runs, the shell checks the argument count against the
 * table entry and prints the usage line if it is wrong, so handlers only
 * validate argument values. A built-in "help" command lists every command,
 * and "help <name>" shows the usage of one.
 *
 * Command names are matched exactly and case-sensitively. Prefix matching is
 * deliberately not supported: on a device, a typo silently running a
 * different command (e.g. "e" for "erase") is worse than an error.
 *
 * Output uses the same write callback as the line editor's echo, so the
 * whole shell needs exactly one function from the platform: "send these
 * bytes on the UART".
 *
 * Portability: plain C99, no heap, no HAL dependency. shell_printf() uses
 * vsnprintf() into a stack buffer of SHELL_PRINTF_BUF_SIZE bytes.
 */
#ifndef SHELL_H
#define SHELL_H

#include <stddef.h>

#include "line_editor.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Most arguments a command line may have, including the command name. */
#ifndef SHELL_MAX_ARGS
#define SHELL_MAX_ARGS 8u
#endif

/** @brief Stack buffer used by shell_printf(); longer output is truncated. */
#ifndef SHELL_PRINTF_BUF_SIZE
#define SHELL_PRINTF_BUF_SIZE 128u
#endif

typedef struct shell shell_t;

/**
 * @brief Command handler.
 *
 * @param sh   Shell that invoked the command; use it for shell_printf().
 * @param argc Number of arguments including the command name (argv[0]).
 *             Already checked against the table's min/max.
 * @param argv Arguments; strings point into the line buffer and are valid
 *             only for the duration of the call.
 * @return 0 on success, any non-zero value to report failure.
 */
typedef int (*shell_cmd_fn)(shell_t *sh, size_t argc, char *argv[]);

/** @brief One entry of the command table. */
typedef struct {
    const char *name;     /**< Command word, e.g. "led". Must be unique. */
    const char *usage;    /**< Argument synopsis, e.g. "<index> <on|off>"; "" if none. */
    const char *help;     /**< One-line description shown by "help". */
    size_t min_args;      /**< Fewest arguments after the name. */
    size_t max_args;      /**< Most arguments after the name. */
    shell_cmd_fn handler; /**< Function that runs the command. */
} shell_cmd_t;

/** @brief Result of shell_init() and of executing one line. */
typedef enum {
    SHELL_OK = 0,                  /**< Command ran and returned 0. */
    SHELL_PENDING = 1,             /**< Line still being typed (shell_feed() only). */
    SHELL_EMPTY = 2,               /**< Blank or cancelled line; nothing ran. */
    SHELL_EINVAL = -1,             /**< Invalid argument or command table. */
    SHELL_UNKNOWN_COMMAND = -2,    /**< No command with that name. */
    SHELL_BAD_ARG_COUNT = -3,      /**< Too few or too many arguments. */
    SHELL_TOO_MANY_ARGS = -4,      /**< Line has more than SHELL_MAX_ARGS words. */
    SHELL_UNTERMINATED_QUOTE = -5, /**< A double quote was never closed. */
    SHELL_COMMAND_FAILED = -6,     /**< Handler returned non-zero. */
    SHELL_LINE_TOO_LONG = -7       /**< Line overflowed the buffer; discarded. */
} shell_status_t;

/**
 * @brief Shell state.
 *
 * Treat the fields as private; the struct is public only so instances can be
 * statically allocated.
 */
struct shell {
    line_editor_t editor;        /**< Line editor feeding this shell. */
    const shell_cmd_t *commands; /**< Command table. */
    size_t num_commands;         /**< Entries in @c commands. */
    const char *prompt;          /**< Prompt printed before each line. */
    le_write_fn write;           /**< Output callback. */
    void *ctx;                   /**< Context for @c write. */
    void *user;                  /**< Application data for handlers. */
    int last_result;             /**< Return value of the last handler. */
};

/**
 * @brief Initialise a shell.
 *
 * The command table is validated once here: every entry needs a name and a
 * handler, min_args must not exceed max_args, names must be unique, and
 * "help" is reserved for the built-in command.
 *
 * @param sh           Shell to initialise.
 * @param commands     Command table, must outlive @p sh. May be NULL only if
 *                     @p num_commands is 0.
 * @param num_commands Entries in @p commands.
 * @param line_buf     Storage for the line being typed, must outlive @p sh.
 * @param line_size    Size of @p line_buf; at least 2.
 * @param prompt       Prompt string such as "> ", or NULL for none.
 * @param write        Output callback for echo and command output; not NULL.
 * @param ctx          Opaque pointer passed to @p write.
 * @return SHELL_OK on success, SHELL_EINVAL otherwise.
 */
shell_status_t shell_init(shell_t *sh, const shell_cmd_t *commands,
                          size_t num_commands, char *line_buf, size_t line_size,
                          const char *prompt, le_write_fn write, void *ctx);

/**
 * @brief Attach application data that handlers can fetch with shell_user().
 * @param sh   Shell.
 * @param user Any pointer, e.g. a board context struct.
 */
void shell_set_user(shell_t *sh, void *user);

/**
 * @brief Application data set with shell_set_user().
 * @param sh Shell.
 * @return The stored pointer, NULL if none was set.
 */
void *shell_user(const shell_t *sh);

/**
 * @brief Print the prompt. Call once at start-up after any banner.
 * @param sh Shell.
 */
void shell_start(shell_t *sh);

/**
 * @brief Process one received byte: edit, and on Enter run the line.
 *
 * Prints error messages for rejected lines and a fresh prompt after every
 * completed, cancelled or rejected line.
 *
 * @param sh Shell.
 * @param c  Received byte.
 * @return SHELL_PENDING while a line is still being typed, SHELL_EMPTY for a
 *         blank or Ctrl-C-cancelled line, SHELL_LINE_TOO_LONG for a line that
 *         overflowed the buffer, otherwise the result of shell_execute().
 */
shell_status_t shell_feed(shell_t *sh, char c);

/**
 * @brief Tokenize and run one command line, without echo or prompt.
 *
 * Useful for start-up scripts and tests. The shell prints its own messages
 * for unknown commands, wrong argument counts and tokenizer errors. When a
 * handler fails, the handler is expected to have printed why; the shell only
 * reports SHELL_COMMAND_FAILED and keeps the code for shell_last_result().
 *
 * @param sh   Shell.
 * @param line Writable NUL-terminated line; split in place.
 * @return Outcome; see ::shell_status_t.
 */
shell_status_t shell_execute(shell_t *sh, char *line);

/**
 * @brief Return value of the most recent command handler.
 * @param sh Shell.
 * @return Handler result, 0 if no handler has run yet.
 */
int shell_last_result(const shell_t *sh);

/**
 * @brief Write a string through the shell's output callback.
 * @param sh Shell.
 * @param s  NUL-terminated string.
 */
void shell_puts(shell_t *sh, const char *s);

/**
 * @brief printf-style output through the shell's output callback.
 *
 * Output longer than SHELL_PRINTF_BUF_SIZE - 1 bytes is truncated.
 *
 * @param sh  Shell.
 * @param fmt printf format string.
 */
void shell_printf(shell_t *sh, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

#ifdef __cplusplus
}
#endif

#endif /* SHELL_H */

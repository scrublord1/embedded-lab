/**
 * @file shell.c
 * @brief Command table, dispatch and built-in help for a UART shell.
 */
#include "shell.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "tokenizer.h"

static int cmd_help(shell_t *sh, size_t argc, char *argv[]);

/** Built-in command, always listed first by "help". */
static const shell_cmd_t help_command = {
    "help", "[command]", "List commands, or show usage of one", 0u, 1u, cmd_help
};

static const char *str_or_empty(const char *s)
{
    return (s != NULL) ? s : "";
}

static void write_bytes(shell_t *sh, const char *data, size_t len)
{
    if (len > 0u) {
        sh->write(sh->ctx, data, len);
    }
}

void shell_puts(shell_t *sh, const char *s)
{
    write_bytes(sh, s, strlen(s));
}

void shell_printf(shell_t *sh, const char *fmt, ...)
{
    char buf[SHELL_PRINTF_BUF_SIZE];
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (n < 0) {
        return;
    }
    write_bytes(sh, buf, ((size_t)n < sizeof(buf)) ? (size_t)n : sizeof(buf) - 1u);
}

/** A name is valid if it is non-empty and has no separator characters. */
static int name_is_valid(const char *name)
{
    return name != NULL && name[0] != '\0' && strpbrk(name, " \t\"") == NULL;
}

static shell_status_t validate_table(const shell_cmd_t *commands, size_t n)
{
    size_t i;
    size_t j;

    if (commands == NULL) {
        return (n == 0u) ? SHELL_OK : SHELL_EINVAL;
    }
    for (i = 0; i < n; i++) {
        const shell_cmd_t *c = &commands[i];

        if (!name_is_valid(c->name) || c->handler == NULL ||
            c->min_args > c->max_args ||
            strcmp(c->name, help_command.name) == 0) {
            return SHELL_EINVAL;
        }
        for (j = 0; j < i; j++) {
            if (strcmp(c->name, commands[j].name) == 0) {
                return SHELL_EINVAL;
            }
        }
    }
    return SHELL_OK;
}

shell_status_t shell_init(shell_t *sh, const shell_cmd_t *commands,
                          size_t num_commands, char *line_buf, size_t line_size,
                          const char *prompt, le_write_fn write, void *ctx)
{
    if (sh == NULL || write == NULL ||
        validate_table(commands, num_commands) != SHELL_OK) {
        return SHELL_EINVAL;
    }
    if (le_init(&sh->editor, line_buf, line_size, write, ctx) != LE_OK) {
        return SHELL_EINVAL;
    }
    sh->commands = commands;
    sh->num_commands = num_commands;
    sh->prompt = str_or_empty(prompt);
    sh->write = write;
    sh->ctx = ctx;
    sh->user = NULL;
    sh->last_result = 0;
    return SHELL_OK;
}

void shell_set_user(shell_t *sh, void *user)
{
    sh->user = user;
}

void *shell_user(const shell_t *sh)
{
    return sh->user;
}

int shell_last_result(const shell_t *sh)
{
    return sh->last_result;
}

void shell_start(shell_t *sh)
{
    shell_puts(sh, sh->prompt);
}

static const shell_cmd_t *find_command(const shell_t *sh, const char *name)
{
    size_t i;

    if (strcmp(name, help_command.name) == 0) {
        return &help_command;
    }
    for (i = 0; i < sh->num_commands; i++) {
        if (strcmp(name, sh->commands[i].name) == 0) {
            return &sh->commands[i];
        }
    }
    return NULL;
}

/** Length of "name usage" (just "name" when there is no usage text). */
static size_t synopsis_length(const shell_cmd_t *cmd)
{
    const char *usage = str_or_empty(cmd->usage);
    size_t len = strlen(cmd->name);

    if (usage[0] != '\0') {
        len += 1u + strlen(usage);
    }
    return len;
}

/** Print "name usage" and return the number of characters written. */
static size_t print_synopsis(shell_t *sh, const shell_cmd_t *cmd)
{
    const char *usage = str_or_empty(cmd->usage);

    shell_puts(sh, cmd->name);
    if (usage[0] != '\0') {
        shell_puts(sh, " ");
        shell_puts(sh, usage);
    }
    return synopsis_length(cmd);
}

static void print_usage(shell_t *sh, const shell_cmd_t *cmd)
{
    shell_puts(sh, "usage: ");
    (void)print_synopsis(sh, cmd);
    shell_puts(sh, "\r\n");
}

/** One row of the command list, help text aligned in a column. */
static void print_list_row(shell_t *sh, const shell_cmd_t *cmd, size_t width)
{
    size_t len;

    shell_puts(sh, "  ");
    len = print_synopsis(sh, cmd);
    while (len < width + 2u) {
        shell_puts(sh, " ");
        len++;
    }
    shell_puts(sh, str_or_empty(cmd->help));
    shell_puts(sh, "\r\n");
}

static int cmd_help(shell_t *sh, size_t argc, char *argv[])
{
    size_t width = synopsis_length(&help_command);
    size_t i;

    if (argc == 2u) {
        const shell_cmd_t *cmd = find_command(sh, argv[1]);

        if (cmd == NULL) {
            shell_printf(sh, "help: no command '%s'\r\n", argv[1]);
            return 1;
        }
        print_usage(sh, cmd);
        shell_puts(sh, str_or_empty(cmd->help));
        shell_puts(sh, "\r\n");
        return 0;
    }

    for (i = 0; i < sh->num_commands; i++) {
        const size_t len = synopsis_length(&sh->commands[i]);
        if (len > width) {
            width = len;
        }
    }
    shell_puts(sh, "Commands:\r\n");
    print_list_row(sh, &help_command, width);
    for (i = 0; i < sh->num_commands; i++) {
        print_list_row(sh, &sh->commands[i], width);
    }
    return 0;
}

shell_status_t shell_execute(shell_t *sh, char *line)
{
    char *argv[SHELL_MAX_ARGS];
    size_t argc = 0;
    const shell_cmd_t *cmd;
    int rc;

    if (sh == NULL || line == NULL) {
        return SHELL_EINVAL;
    }

    switch (tok_split(line, argv, SHELL_MAX_ARGS, &argc)) {
    case TOK_OK:
        break;
    case TOK_TOO_MANY_ARGS:
        shell_printf(sh, "error: more than %u arguments\r\n",
                     (unsigned)SHELL_MAX_ARGS - 1u);
        return SHELL_TOO_MANY_ARGS;
    case TOK_UNTERMINATED_QUOTE:
        shell_puts(sh, "error: unterminated quote\r\n");
        return SHELL_UNTERMINATED_QUOTE;
    default:
        return SHELL_EINVAL;
    }
    if (argc == 0u) {
        return SHELL_EMPTY;
    }

    cmd = find_command(sh, argv[0]);
    if (cmd == NULL) {
        shell_printf(sh, "unknown command '%s', type 'help'\r\n", argv[0]);
        return SHELL_UNKNOWN_COMMAND;
    }
    if (argc - 1u < cmd->min_args || argc - 1u > cmd->max_args) {
        print_usage(sh, cmd);
        return SHELL_BAD_ARG_COUNT;
    }

    rc = cmd->handler(sh, argc, argv);
    sh->last_result = rc;
    return (rc == 0) ? SHELL_OK : SHELL_COMMAND_FAILED;
}

shell_status_t shell_feed(shell_t *sh, char c)
{
    shell_status_t st;

    switch (le_feed(&sh->editor, c)) {
    case LE_LINE_READY:
        st = shell_execute(sh, le_line(&sh->editor));
        break;
    case LE_LINE_TOO_LONG:
        shell_puts(sh, "error: line too long\r\n");
        st = SHELL_LINE_TOO_LONG;
        break;
    case LE_LINE_CANCELLED:
        st = SHELL_EMPTY;
        break;
    default:
        return SHELL_PENDING;
    }
    shell_start(sh);
    return st;
}

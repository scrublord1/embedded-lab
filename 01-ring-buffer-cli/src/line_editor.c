/**
 * @file line_editor.c
 * @brief Byte-at-a-time line editor for a UART command-line shell.
 */
#include "line_editor.h"

#define CH_CTRL_C 0x03u
#define CH_BS     0x08u
#define CH_BEL    0x07u
#define CH_LF     0x0Au
#define CH_CR     0x0Du
#define CH_ESC    0x1Bu
#define CH_DEL    0x7Fu

/** Escape-sequence parser states. */
enum {
    ESC_NONE = 0,  /**< Normal input. */
    ESC_SEEN,      /**< Got ESC, waiting for '[' or a single key. */
    ESC_CSI        /**< Inside "ESC [", waiting for the final byte. */
};

static void echo(const line_editor_t *le, const char *s, size_t len)
{
    if (le->write != NULL) {
        le->write(le->ctx, s, len);
    }
}

static void clear_line(line_editor_t *le)
{
    le->len = 0;
    le->buf[0] = '\0';
    le->overflow = false;
    le->line_done = false;
}

le_status_t le_init(line_editor_t *le, char *storage, size_t size,
                    le_write_fn write, void *ctx)
{
    if (le == NULL || storage == NULL || size < 2u) {
        return LE_EINVAL;
    }
    le->buf = storage;
    le->size = size;
    le->write = write;
    le->ctx = ctx;
    le_reset(le);
    return LE_OK;
}

void le_reset(line_editor_t *le)
{
    clear_line(le);
    le->esc_state = ESC_NONE;
    le->last_was_cr = false;
}

/**
 * @brief Advance the escape-sequence parser.
 * @return true if the byte was consumed by an escape sequence.
 */
static bool handle_escape(line_editor_t *le, uint8_t b)
{
    switch (le->esc_state) {
    case ESC_SEEN:
        /* "ESC [" starts a CSI sequence; anything else is a two-byte Alt+key. */
        le->esc_state = (b == (uint8_t)'[') ? ESC_CSI : ESC_NONE;
        return true;
    case ESC_CSI:
        /* Parameter and intermediate bytes are 0x20..0x3F; 0x40..0x7E ends it. */
        if (b >= 0x40u && b <= 0x7Eu) {
            le->esc_state = ESC_NONE;
        }
        return true;
    default:
        if (b == CH_ESC) {
            le->esc_state = ESC_SEEN;
            return true;
        }
        return false;
    }
}

static le_event_t finish_line(line_editor_t *le)
{
    le_event_t ev = le->overflow ? LE_LINE_TOO_LONG : LE_LINE_READY;

    echo(le, "\r\n", 2u);
    if (ev == LE_LINE_TOO_LONG) {
        clear_line(le);
    }
    le->buf[le->len] = '\0';
    le->line_done = true;
    return ev;
}

le_event_t le_feed(line_editor_t *le, char c)
{
    const uint8_t b = (uint8_t)c;
    const bool after_cr = le->last_was_cr;

    if (le->line_done) {
        clear_line(le);
    }
    le->last_was_cr = false;

    if (handle_escape(le, b)) {
        return LE_PENDING;
    }

    if (b == CH_CR) {
        le->last_was_cr = true;
        return finish_line(le);
    }
    if (b == CH_LF) {
        /* LF straight after CR is the second half of CRLF: already handled. */
        return after_cr ? LE_PENDING : finish_line(le);
    }
    if (b == CH_CTRL_C) {
        echo(le, "^C\r\n", 4u);
        clear_line(le);
        le->line_done = true;
        return LE_LINE_CANCELLED;
    }
    if (b == CH_BS || b == CH_DEL) {
        if (le->len > 0u) {
            le->len--;
            le->buf[le->len] = '\0';
            echo(le, "\b \b", 3u);
        }
        return LE_PENDING;
    }
    if (b < 0x20u || b > 0x7Eu) {
        return LE_PENDING;  /* Other control or non-ASCII byte: ignore. */
    }

    if (le->len + 1u >= le->size) {
        const char bel = (char)CH_BEL;
        le->overflow = true;
        echo(le, &bel, 1u);
        return LE_PENDING;
    }
    le->buf[le->len] = c;
    le->len++;
    le->buf[le->len] = '\0';
    echo(le, &c, 1u);
    return LE_PENDING;
}

char *le_line(line_editor_t *le)
{
    return le->buf;
}

size_t le_length(const line_editor_t *le)
{
    return le->len;
}

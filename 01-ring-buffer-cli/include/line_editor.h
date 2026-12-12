/**
 * @file line_editor.h
 * @brief Byte-at-a-time line editor for a UART command-line shell.
 *
 * Feed every received byte to le_feed(); it builds a line in a caller-owned
 * buffer, echoes what the user typed through a write callback, and reports
 * when a complete line is ready. It is intended to run in the main loop,
 * draining bytes that a UART ISR pushed into a ring buffer.
 *
 * Supported input:
 * - Printable ASCII (0x20..0x7E) is stored and echoed.
 * - Backspace (0x08) and DEL (0x7F) erase the last character and echo
 *   "\b \b" so the terminal cursor moves back and blanks the cell.
 * - CR, LF and CRLF all end a line exactly once, so it works with any
 *   terminal's Enter key and with scripted input.
 * - Ctrl-C (0x03) discards the current line.
 * - ANSI escape sequences (arrow keys, Home, Delete, Alt+key) are swallowed
 *   so they never leave stray "[A" characters in the command.
 * - Other control bytes and non-ASCII bytes (>= 0x80) are ignored, because
 *   multi-byte UTF-8 would break the one-byte-per-column backspace logic.
 *
 * Overflow policy: one byte of the buffer is reserved for the terminating
 * NUL. Characters typed past the limit are rejected with a BEL, and when
 * Enter is pressed the whole line is discarded with LE_LINE_TOO_LONG rather
 * than executed truncated: a cut-off command could do something the user
 * did not ask for.
 *
 * Portability: plain C99, no heap, no HAL dependency.
 */
#ifndef LINE_EDITOR_H
#define LINE_EDITOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Output callback used for echo (typically a UART transmit function).
 * @param ctx  User context passed to le_init().
 * @param data Bytes to send.
 * @param len  Number of bytes.
 */
typedef void (*le_write_fn)(void *ctx, const char *data, size_t len);

/** @brief Status codes returned by le_init(). */
typedef enum {
    LE_OK = 0,      /**< Success. */
    LE_EINVAL = -1  /**< Invalid argument. */
} le_status_t;

/** @brief Result of feeding one byte to the editor. */
typedef enum {
    LE_PENDING = 0,     /**< Line still being typed; nothing to do yet. */
    LE_LINE_READY,      /**< Enter pressed; the line is available via le_line(). */
    LE_LINE_TOO_LONG,   /**< Enter pressed after an overflow; line discarded. */
    LE_LINE_CANCELLED   /**< Ctrl-C pressed; line discarded. */
} le_event_t;

/**
 * @brief Line editor state.
 *
 * Treat the fields as private; the struct is public only so instances can be
 * statically allocated.
 */
typedef struct {
    char *buf;            /**< Caller-provided storage. */
    size_t size;          /**< Storage size in bytes (including NUL). */
    size_t len;           /**< Characters currently in the line. */
    le_write_fn write;    /**< Echo callback, may be NULL. */
    void *ctx;            /**< Context for @c write. */
    uint8_t esc_state;    /**< Escape-sequence parser state. */
    bool overflow;        /**< Input exceeded the buffer on this line. */
    bool last_was_cr;     /**< Previous byte was CR (to fold CRLF). */
    bool line_done;       /**< A line was returned; clear on next byte. */
} line_editor_t;

/**
 * @brief Initialise a line editor over caller-provided storage.
 *
 * @param le      Editor to initialise.
 * @param storage Line buffer, must outlive @p le.
 * @param size    Buffer size in bytes; at least 2 (one character + NUL).
 *                The longest accepted line is @p size - 1 characters.
 * @param write   Echo callback, or NULL to disable echo.
 * @param ctx     Opaque pointer passed to @p write.
 * @return LE_OK on success, LE_EINVAL if an argument is invalid.
 */
le_status_t le_init(line_editor_t *le, char *storage, size_t size,
                    le_write_fn write, void *ctx);

/**
 * @brief Discard the current line and any partial escape sequence.
 * @param le Line editor.
 */
void le_reset(line_editor_t *le);

/**
 * @brief Process one received byte.
 *
 * After LE_LINE_READY the line stays valid until the next call to le_feed()
 * or le_reset(); the next byte automatically starts a new line.
 *
 * @param le Line editor.
 * @param c  Received byte.
 * @return What happened; see ::le_event_t.
 */
le_event_t le_feed(line_editor_t *le, char c);

/**
 * @brief The current line as a NUL-terminated string.
 *
 * Meaningful after le_feed() returned LE_LINE_READY. The buffer is writable
 * so it can be split in place by tok_split().
 *
 * @param le Line editor.
 * @return Pointer to the line buffer.
 */
char *le_line(line_editor_t *le);

/**
 * @brief Number of characters in the current line.
 * @param le Line editor.
 * @return Line length, excluding the NUL terminator.
 */
size_t le_length(const line_editor_t *le);

#ifdef __cplusplus
}
#endif

#endif /* LINE_EDITOR_H */

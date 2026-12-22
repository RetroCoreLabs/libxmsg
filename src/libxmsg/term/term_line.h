/*
 * term_line.h - a small line editor for a telnet command line.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The editor takes typed bytes one at a time and gives back what to echo and, at the end of a
 * line, the line. Backspace (0x08) and DEL (0x7F) take back the last character (echo BS SP BS).
 * CR ends a line; the LF or NUL a telnet client sends after CR (CR LF, CR NUL) is dropped. A
 * bare LF also ends a line. Other control bytes are ignored. Printable bytes beyond the buffer
 * are ignored. With echo off (a password) nothing is echoed except the CR LF at the end.
 *
 * Pure logic: no I/O.
 */
#ifndef XMSG_TERM_LINE_H
#define XMSG_TERM_LINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** The longest line kept, without its terminating zero. */
#define TERM_LINE_MAX 80u

/** Editor state. */
typedef struct TermLine
{
    char text[TERM_LINE_MAX + 1u]; /**< the line so far, zero-terminated */
    size_t len;
    bool echo;     /**< echo typed characters */
    bool after_cr; /**< the last byte was CR: a following LF or NUL is dropped */
} TermLine;

/**
 * @brief Start an empty line.
 * @param l    Editor.
 * @param echo Whether typed characters are echoed.
 */
void term_line_init(TermLine *l, bool echo);

/**
 * @brief Empty the line, wiping what was in it (it may have held a password).
 * @param l Editor.
 */
void term_line_clear(TermLine *l);

/**
 * @brief Feed one typed byte.
 * @param l        Editor.
 * @param b        The byte.
 * @param echo     Receives the bytes to echo (at most 3).
 * @param echo_len Receives their count.
 * @return 1 when the line is complete (in l->text; call term_line_clear() after use),
 *         0 when not, -1 for a NULL argument.
 */
int term_line_byte(TermLine *l, uint8_t b, uint8_t echo[3], size_t *echo_len);

/**
 * @brief Add text to the end of the line as if it had been typed (TAB completion).
 *        Only printable bytes are taken, and only while the line has room.
 * @param l    Editor.
 * @param text The text, zero-terminated.
 * @return The count of bytes added (the caller echoes exactly those), 0 for a NULL argument.
 */
size_t term_line_append(TermLine *l, const char *text);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_TERM_LINE_H */

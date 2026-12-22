/*
 * term_line.c - a small line editor.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include "libxmsg/term/term_line.h"

#include <string.h>

void term_line_init(TermLine *l, bool echo)
{
    if (l == NULL)
    {
        return;
    }
    memset(l, 0, sizeof *l);
    l->echo = echo;
}

void term_line_clear(TermLine *l)
{
    if (l == NULL)
    {
        return;
    }
    memset(l->text, 0, sizeof l->text);
    l->len = 0;
}

int term_line_byte(TermLine *l, uint8_t b, uint8_t echo[3], size_t *echo_len)
{
    bool was_cr;

    if (l == NULL || echo == NULL || echo_len == NULL)
    {
        return -1;
    }
    *echo_len = 0;
    was_cr = l->after_cr;
    l->after_cr = false;
    if (was_cr && (b == 0x0Au || b == 0x00u))
    {
        return 0; /* the second half of CR LF or CR NUL */
    }
    if (b == 0x0Du || b == 0x0Au)
    {
        l->after_cr = (b == 0x0Du);
        echo[0] = 0x0Du;
        echo[1] = 0x0Au;
        *echo_len = 2;
        l->text[l->len] = '\0';
        return 1;
    }
    if (b == 0x08u || b == 0x7Fu)
    {
        if (l->len > 0)
        {
            l->len--;
            l->text[l->len] = '\0';
            if (l->echo)
            {
                echo[0] = 0x08u;
                echo[1] = (uint8_t)' ';
                echo[2] = 0x08u;
                *echo_len = 3;
            }
        }
        return 0;
    }
    if (b < 0x20u || b > 0x7Eu || l->len >= TERM_LINE_MAX)
    {
        return 0;
    }
    l->text[l->len++] = (char)b;
    l->text[l->len] = '\0';
    if (l->echo)
    {
        echo[0] = b;
        *echo_len = 1;
    }
    return 0;
}

size_t term_line_append(TermLine *l, const char *text)
{
    size_t n = 0;

    if (l == NULL || text == NULL)
    {
        return 0;
    }
    while (text[n] != '\0' && l->len < TERM_LINE_MAX)
    {
        uint8_t b = (uint8_t)text[n];
        if (b < 0x20u || b > 0x7Eu)
        {
            break; /* the same rule as a typed byte: printable only */
        }
        l->text[l->len++] = (char)b;
        n++;
    }
    l->text[l->len] = '\0';
    return n;
}


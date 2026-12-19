/*
 * xmsg_tables.c - the serializers of the XMSG kernel tables (xmsg_tables.h).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include "libxmsg/kernel/xmsg_tables.h"

#include <string.h>

/* Each struct is 16-bit words only, in the symbol file's order (the _Static_asserts in the header
 * hold the sizes and the offsets of the fields the readers use), so its words are its bytes in
 * host order, copied as uint16_t. */
void xmsg_basefield_words(const XmsgBasefield *b, uint16_t out[XMSG_BASEFIELD_WORDS])
{
    memcpy(out, b, sizeof *b);
}

void xmsg_system_element_words(const XmsgSystemElement *s, uint16_t out[XMSG_SYSTEM_ELEMENT_WORDS])
{
    memcpy(out, s, sizeof *s);
}

void xmsg_port_element_words(const XmsgPortElement *p, uint16_t out[XMSG_PORT_ELEMENT_WORDS])
{
    memcpy(out, p, sizeof *p);
}

void xmsg_task_block_words(const XmsgTaskBlock *t, uint16_t out[XMSG_TASK_BLOCK_WORDS])
{
    memcpy(out, t, sizeof *t);
}

void xmsg_message_element_words(const XmsgMessageElement *m,
                                uint16_t out[XMSG_MESSAGE_ELEMENT_WORDS])
{
    memcpy(out, m, sizeof *m);
}

void xmsg_message_header_words(const XmsgMessageHeader *h, uint16_t out[XMSG_MESSAGE_HEADER_WORDS])
{
    memcpy(out, h, sizeof *h);
}

/* The word at addr in bank 0 when it is in a table: 1 and *w, else 0. */
static int bank0_word(const XmsgTables *t, uint32_t addr, uint16_t *w)
{
    const XmsgBasefield *b = &t->basefield;
    if (addr >= t->base && addr < (uint32_t)t->base + XMSG_BASEFIELD_WORDS)
    {
        uint16_t words[XMSG_BASEFIELD_WORDS];
        xmsg_basefield_words(b, words);
        *w = words[addr - t->base];
        return 1;
    }
    if (b->xshea != 0u && addr >= b->xshea && addr < (uint32_t)b->xshea + XMSG_XSHEA_HEADS)
    {
        *w = t->heads[addr - b->xshea];
        return 1;
    }
    const uint32_t ports_end = (uint32_t)b->x8prt + (uint32_t)b->x7prt * XMSG_PORT_ELEMENT_WORDS;
    if (t->ports && addr >= b->x8prt && addr < ports_end)
    {
        const uint32_t d = addr - b->x8prt;
        uint16_t words[XMSG_PORT_ELEMENT_WORDS];
        xmsg_port_element_words(&t->ports[d / XMSG_PORT_ELEMENT_WORDS], words);
        *w = words[d % XMSG_PORT_ELEMENT_WORDS];
        return 1;
    }
    const uint32_t tasks_end = (uint32_t)b->x8tsk + (uint32_t)b->x7tsk * XMSG_TASK_BLOCK_WORDS;
    if (t->tasks && addr >= b->x8tsk && addr < tasks_end)
    {
        const uint32_t d = addr - b->x8tsk;
        uint16_t words[XMSG_TASK_BLOCK_WORDS];
        xmsg_task_block_words(&t->tasks[d / XMSG_TASK_BLOCK_WORDS], words);
        *w = words[d % XMSG_TASK_BLOCK_WORDS];
        return 1;
    }
    const uint32_t mes_end = (uint32_t)b->x8mes + (uint32_t)b->x7mes * XMSG_MESSAGE_ELEMENT_WORDS;
    if (t->messages && addr >= b->x8mes && addr < mes_end)
    {
        const uint32_t d = addr - b->x8mes;
        uint16_t words[XMSG_MESSAGE_ELEMENT_WORDS];
        xmsg_message_element_words(&t->messages[d / XMSG_MESSAGE_ELEMENT_WORDS], words);
        *w = words[d % XMSG_MESSAGE_ELEMENT_WORDS];
        return 1;
    }
    return 0;
}

/* The word at addr in bank XBTBK when it is in the system table: 1 and *w, else 0. */
static int table_bank_word(const XmsgTables *t, uint32_t addr, uint16_t *w)
{
    const XmsgBasefield *b = &t->basefield;
    const uint32_t end = (uint32_t)b->x8sir + (uint32_t)b->x7sir * XMSG_SYSTEM_ELEMENT_WORDS;
    if (!t->systems || addr < b->x8sir || addr >= end)
    {
        return 0;
    }
    const uint32_t d = addr - b->x8sir;
    uint16_t words[XMSG_SYSTEM_ELEMENT_WORDS];
    xmsg_system_element_words(&t->systems[d / XMSG_SYSTEM_ELEMENT_WORDS], words);
    *w = words[d % XMSG_SYSTEM_ELEMENT_WORDS];
    return 1;
}

int xmsg_tables_read(const XmsgTables *t, uint16_t bank, uint16_t addr, uint16_t n, uint16_t *out,
                     const char **why)
{
    if (!t || !out)
    {
        if (why)
        {
            *why = "XFABR: no XMSG tables";
        }
        return 0;
    }
    if (bank != 0u && bank != t->basefield.xbtbk)
    {
        if (why)
        {
            *why = "XFABR: a bank other than 0 and XBTBK (the bank of the system table)";
        }
        return 0;
    }
    if ((uint32_t)addr + n > 0x10000u)
    {
        if (why)
        {
            *why = "XFABR: the words read pass the end of the 64K-word bank";
        }
        return 0;
    }
    int any = 0;
    for (uint16_t i = 0; i < n; i++)
    {
        uint16_t w = 0u;
        const uint32_t a = (uint32_t)addr + i;
        const int in = bank == 0u ? bank0_word(t, a, &w) : table_bank_word(t, a, &w);
        /* owner decision 2026-12-13: 0, never read by XMSG-COMMAND (a word in none of the tables) */
        out[i] = in ? w : 0u;
        any |= in;
    }
    if (!any)
    {
        if (why)
        {
            *why = bank == 0u ? "XFABR: no word of the read lies in the basefield, the XSHEA "
                                "heads, the port table or the task table"
                              : "XFABR: no word of the read in bank XBTBK lies in the system table";
        }
        return 0;
    }
    return 1;
}

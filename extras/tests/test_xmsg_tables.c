/*
 * test_xmsg_tables.c - the XMSG kernel tables in SINTRAN III's layout, against the blocks
 * XMSG-COMMAND M read with XFABR on lane 2.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Vectors: vectors/xfabr_lane2.h, made from nd-lang docs/measurements/xfabr-lane2-2026-12-13.md
 * (SINTRAN III VSX/500 L on nd100x, XMSG L03, LIST-SYSTEMS and LIST-PORTS, run 1).
 * The tables are filled field by field, by name, with the values lane 2 had; the blocks read back
 * must give lane 2's words wherever a table lies, and 0 elsewhere (owner decision 2026-12-13:
 * words in none of the tables are never read by XMSG-COMMAND). Port XPSTA bits 0 and 3 and every
 * task block word but XTRTA are 0 by the same decision, so they are compared masked.
 */
#include "libxmsg/kernel/xmsg_tables.h"

#include "test_util.h"
#include "vectors/xfabr_lane2.h"

#define BASE 0120200u

static XmsgSystemElement s_systems[01000];
static XmsgPortElement s_ports[0176];
static XmsgTaskBlock s_tasks[0120];
static XmsgMessageElement s_messages[0400];
static XmsgTables s_t;

/* The basefield words of the block at 120000B, from 120200B. */
static void basefield_layout_fits_the_symbol_file(void)
{
    uint16_t words[XMSG_BASEFIELD_WORDS];
    memcpy(words, &lane2_b0_120000[0200], sizeof words);
    XmsgBasefield b;
    memcpy(&b, words, sizeof b);
    /* the names lane 2's words were read against (the measurement page, "The basefield") */
    CHECK_EQ(b.xinit, 010214);
    CHECK_EQ(b.x8end, 0165510);
    CHECK_EQ(b.x7to1, 0226);
    CHECK_EQ(b.x7to2, 0310);
    CHECK_EQ(b.x7sir, 01000);
    CHECK_EQ(b.x7prt, 0176);
    CHECK_EQ(b.xbtbk, 7);
    CHECK_EQ(b.xbdes, 0120233);
    CHECK_EQ(b.x8tsk, 0152563);
    CHECK_EQ(b.x8prt, 0160023);
    CHECK_EQ(b.x8mes, 0161605);
    CHECK_EQ(b.x8sir, 011670);
    CHECK_EQ(b.xsyid, 0144);
    CHECK_EQ(b.xshea, 0120522);
    CHECK_EQ(b.xsuse, 1);
    CHECK_EQ(b.xsmus, 1);
    CHECK_EQ(b.xpuse, 011);
    CHECK_EQ(b.xpmax, 011);
    CHECK_EQ(b.xplim, 0176);
    CHECK_EQ(b.xztic, 0177777);
    uint16_t back[XMSG_BASEFIELD_WORDS];
    xmsg_basefield_words(&b, back);
    CHECK(memcmp(back, words, sizeof back) == 0);
    s_t.basefield = b;
}

/* XPSTA as the kernel keeps it: bits 15, 4, 2 only (bits 0 and 3: owner decision 2026-12-13, 0). */
static void set_port(unsigned no, uint16_t chn, uint16_t sta, uint16_t tpt, uint16_t chk)
{
    XmsgPortElement *p = &s_ports[no - 1u];
    p->xpchn = chn;
    p->xpsta = sta;
    p->xptpt = tpt;
    p->xpchk = chk;
}

/* The lane-2 state, by name: 9 ports open, the rest on the free chain in order; 5 task blocks
 * (XTRTA only); the local system 100 on hash head 4, the other elements on the free chain. */
static void fill_lane2_state(void)
{
    s_t.base = BASE;
    s_t.systems = s_systems;
    s_t.ports = s_ports;
    s_t.tasks = s_tasks;
    s_t.messages = s_messages;
    set_port(1, 0, 0100004, 0152563, 024);
    set_port(2, 0, 0100000, 0152667, 075);
    set_port(3, 0160032, 0100000, 0152667, 072);
    set_port(4, 0, 0100000, 0152731, 033);
    set_port(5, 0, 0100000, 0152773, 060);
    set_port(6, 0160057, 0100000, 0152773, 011);
    set_port(7, 0160050, 0100000, 0152731, 0166);
    set_port(8, 0160075, 0100000, 0152731, 007);
    set_port(9, 0, 0100000, 0152625, 014);
    for (unsigned no = 10; no <= 0176; no++) /* XPFRE 160122B: the free chain, the last 0 */
    {
        s_ports[no - 1u].xpchn = no < 0176 ? (uint16_t)(0160023u + 7u * no) : 0u;
    }
    s_tasks[0].xtrta = 014411; /* 152563B XROUT */
    s_tasks[1].xtrta = 023337; /* 152625B BAK01 */
    s_tasks[2].xtrta = 014465; /* 152667B XMFIDO */
    s_tasks[3].xtrta = 014567; /* 152731B ERS3WD */
    s_tasks[4].xtrta = 014671; /* 152773B BOPCOM */
    s_systems[0].xssid = 0144;
    for (unsigned i = 1; i < 01000; i++) /* XSFRE 011701B */
    {
        s_systems[i].xschn = i < 0777 ? (uint16_t)(011670u + 9u * (i + 1u)) : 0u;
    }
    s_t.heads[4] = 011670;
    /* The message table from X8MES 161605B (block 161400B). Every element's header is in bank 7
     * (XMHAB's low bits) at 21B words per element from 0 (XMHAW 0, 21B, 42B, ...). Elements 0-2:
     * 5MACT set and XMCHN their own address. Element 3 (161616B) is XMCUR, the message whose
     * header YMSWP swapped into the basefield: 5MACT clear and XMCHN 161621B, as lane 2 had them.
     * XMUSE 4, and from element 4 (XMFRE 161621B) the free chain in address order. */
    for (unsigned e = 0; e < 0400; e++)
    {
        XmsgMessageElement *m = &s_messages[e];
        const int active = e < 3u;
        m->xmchn = (uint16_t)(0161605u + 3u * (active ? e : e + 1u));
        if (e == 0377u)
        {
            m->xmchn = 0u;
        }
        m->xmhab = (uint16_t)(7u | (active ? 1u << XMSG_5MACT : 0u));
        m->xmhaw = (uint16_t)(021u * e);
    }
}

/* Word i of a block: what the tables must give, from lane 2's word, by what lies there. */
static uint16_t expected(uint16_t bank, uint32_t a, uint16_t lane2)
{
    const XmsgBasefield *b = &s_t.basefield;
    if (bank == 7u)
    {
        return (a >= b->x8sir && a < b->x8sir + 01000u * 9u) ? lane2 : 0u;
    }
    if (a >= BASE && a < BASE + XMSG_BASEFIELD_WORDS)
    {
        return lane2;
    }
    if (a >= b->xshea && a < b->xshea + 16u)
    {
        return lane2;
    }
    if (a >= b->x8prt && a < b->x8prt + 0176u * 7u)
    {
        /* XPSTA: bits 15, 4, 2 only (bits 0 and 3: owner decision 2026-12-13, 0) */
        return (a - b->x8prt) % 7u == 1u ? (uint16_t)(lane2 & 0100024u) : lane2;
    }
    if (a >= b->x8mes && a < b->x8mes + 0400u * 3u)
    {
        return lane2; /* the message table, filled by name */
    }
    if (a >= b->x8tsk && a < b->x8tsk + 0120u * 042u)
    {
        return (a - b->x8tsk) % 042u == 2u ? lane2 : 0u; /* XTRTA only */
    }
    return 0u;
}

static void block_is(uint16_t bank, uint16_t addr, const uint16_t *lane2, uint16_t n)
{
    uint16_t got[256];
    const char *why = NULL;
    CHECK_EQ(xmsg_tables_read(&s_t, bank, addr, n, got, &why), 1);
    int bad = 0;
    for (uint16_t i = 0; i < n; i++)
    {
        const uint16_t want = expected(bank, (uint32_t)addr + i, lane2[i]);
        if (got[i] != want && bad++ < 4)
        {
            printf("  bank %o %06o: got %06o, want %06o (lane 2 %06o)\n", bank, addr + i, got[i],
                   want, lane2[i]);
        }
    }
    CHECK_EQ(bad, 0);
}

static void blocks_match_lane2(void)
{
    /* the port free chain words of the blocks are lane 2's too: check one (port 10, 160122B) */
    CHECK_EQ(lane2_b0_160000[0122], 0160131);
    /* XPSTA of port 1 is 100004B: bit 2 (IOW) set, read by LIST-PORTS */
    block_is(0, 0120201, lane2_b0_120201, 1);
    block_is(0, 0120000, lane2_b0_120000, 256);
    block_is(0, 0120400, lane2_b0_120400, 256);
    block_is(7, 011400, lane2_b7_011400, 256);
    block_is(0, 0160000, lane2_b0_160000, 256);
    block_is(0, 0152400, lane2_b0_152400, 256);
    block_is(0, 0160400, lane2_b0_160400, 256);
    block_is(0, 0161000, lane2_b0_161000, 256);
    block_is(0, 0161400, lane2_b0_161400, 256);
}

static void reads_outside_stop(void)
{
    uint16_t got[256];
    const char *why = NULL;
    CHECK_EQ(xmsg_tables_read(&s_t, 0, 0100000, 256, got, &why), 0);
    CHECK(why != NULL);
    why = NULL;
    CHECK_EQ(xmsg_tables_read(&s_t, 3, 011400, 256, got, &why), 0);
    CHECK(why != NULL);
    CHECK_EQ(xmsg_tables_read(&s_t, 7, 0120000, 256, got, &why), 0);
}

/* The header struct is the basefield's swapped-in copy XMTHD..XMPRT, word for word: lane 2's XMCUR
 * header as the basefield holds it, serialized from the struct. */
static void header_is_the_basefield_copy(void)
{
    XmsgBasefield b;
    memcpy(&b, &lane2_b0_120000[0200], sizeof b);
    XmsgMessageHeader h;
    memcpy(&h, &b.xmthd, sizeof h);
    uint16_t words[XMSG_MESSAGE_HEADER_WORDS];
    xmsg_message_header_words(&h, words);
    for (unsigned i = 0; i < XMSG_MESSAGE_HEADER_WORDS; i++)
    {
        CHECK_EQ(words[i], lane2_b0_120000[0200 + 0134 + i]);
    }
    CHECK_EQ(h.xmdsy, b.xmdsy);
    CHECK_EQ(h.xmprt, b.xmprt);
}

int main(void)
{
    basefield_layout_fits_the_symbol_file();
    fill_lane2_state();
    blocks_match_lane2();
    reads_outside_stop();
    header_is_the_basefield_copy();
    TEST_DONE();
}

/*
 * test_xmsg_pool.c - XMSG's buffer pool and free chains, cut and reused in XMSG L03's order, and
 * the generation variables file.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The expected words follow the code of ZBINI, ZBGET, ZBREL, ZRALL and ZRREL in
 * XMSG-KERNEL-L03.BPUN (see the comments in src/libxmsg/kernel/xmsg_pool.c and xmsg_chain.c), on
 * the pool lane 2 has: bank 7, XBSTR 052000B, 25 pages (nd-lang
 * docs/measurements/xmsg-buffer-pool-lane2-2026-12-13.md).
 */
#include "libxmsg/kernel/xmsg_chain.h"
#include "libxmsg/kernel/xmsg_gendef.h"
#include "libxmsg/kernel/xmsg_pool.h"

#include "test_util.h"

#define BANK    7u
#define START   0052000u
#define END_RAW 0133777u /* 25 pages from 052000B, last word */

static uint16_t s_words[0062000];
static XmsgPool s_p;

static void fresh(void)
{
    memset(s_words, 0, sizeof s_words);
    CHECK_EQ(xmsg_pool_init(&s_p, s_words, sizeof s_words / sizeof s_words[0], START, BANK, START,
                            END_RAW),
             XMSG_POOL_OK);
}

static uint16_t w(uint16_t a)
{
    return xmsg_pool_word(&s_p, BANK, a);
}

/* ZBINI: XBEND rounded down to 133760B (lane 2's value), one free block, stop unit, tag. */
static void init_matches_lane2(void)
{
    fresh();
    CHECK_EQ(s_p.xbstr, 0052000u);
    CHECK_EQ(s_p.xbend, 0133760u);
    CHECK_EQ(w(0052000), 0014374u | 1u); /* 061760B words = 14374B units, free */
    CHECK_EQ(w(0133760), 2u);
    CHECK_EQ(w(0133756), BANK);
    CHECK_EQ(w(0133757), 0052000u);
    CHECK_EQ(xmsg_pool_free_words(&s_p), 0061760u);
}

static void block_sizes(void)
{
    CHECK_EQ(xmsg_pool_block_words(0400), 0220u); /* 128 words + 16 = 144 */
    CHECK_EQ(xmsg_pool_block_words(1), 020u);
    CHECK_EQ(xmsg_pool_block_words(0), 020u);
    CHECK_EQ(xmsg_pool_block_words(2500), 02360u); /* 1250 + 16 = 1266, down to 1264 */
}

/* First fit from XBSTR, cut from the low end; data at header + 1. */
static void get_first_fit_low_end(void)
{
    uint16_t b = 0, a1 = 0, a2 = 0, a3 = 0;
    fresh();
    CHECK_EQ(xmsg_pool_get(&s_p, 0400, &b, &a1), XMSG_POOL_OK);
    CHECK_EQ(b, BANK);
    CHECK_EQ(a1, 0052001u);
    CHECK_EQ(w(0052000), 0044u);
    CHECK_EQ(w(0052220), (uint16_t)((0014374u - 0044u) | 1u));
    CHECK_EQ(w(0052222), 0052000u); /* ZBGET's STATX 2 */
    CHECK_EQ(w(0133757), 0052220u); /* the rest's tag */
    CHECK_EQ(xmsg_pool_get(&s_p, 0400, &b, &a2), XMSG_POOL_OK);
    CHECK_EQ(a2, 0052221u);
    /* Free the first; a smaller one goes into its hole (first fit), the rest stays free. */
    CHECK_EQ(xmsg_pool_release(&s_p, BANK, a1), XMSG_POOL_OK);
    CHECK_EQ(w(0052220) & 2u, 2u); /* second block: "before me is free" */
    CHECK_EQ(xmsg_pool_get(&s_p, 100, &b, &a3), XMSG_POOL_OK);
    CHECK_EQ(a3, 0052001u);
    CHECK_EQ(w(0052100), (uint16_t)(0024u | 1u)); /* 0120 words left of the hole */
    /* All back: one free block over the whole pool again. */
    CHECK_EQ(xmsg_pool_release(&s_p, BANK, a2), XMSG_POOL_OK);
    CHECK_EQ(xmsg_pool_release(&s_p, BANK, a3), XMSG_POOL_OK);
    CHECK_EQ(w(0052000), 0014374u | 1u);
    CHECK_EQ(w(0133760), 2u);
    CHECK_EQ(w(0133757), 0052000u);
    CHECK_EQ(xmsg_pool_free_words(&s_p), 0061760u);
}

/* The pool runs out, as real XMSG's does; a double release and a wrong address are refused. */
static void runs_out_and_refuses(void)
{
    uint16_t b = 0, a = 0;
    int n = 0;
    fresh();
    while (xmsg_pool_get(&s_p, 2500, &b, &a) == XMSG_POOL_OK)
    {
        n++;
    }
    CHECK_EQ(n, 20); /* 25584 / 1264 words */
    CHECK_EQ(xmsg_pool_get(&s_p, 2500, &b, &a), XMSG_POOL_NO_SPACE);
    CHECK_EQ(xmsg_pool_release(&s_p, BANK, 0052001u), XMSG_POOL_OK);
    CHECK_EQ(xmsg_pool_release(&s_p, BANK, 0052001u), XMSG_POOL_NOT_A_BUFFER);
    CHECK_EQ(xmsg_pool_release(&s_p, BANK, 0052002u), XMSG_POOL_NOT_A_BUFFER);
}

/* Lane 2 after start-up (LIST-MESSAGES, probe X17B): three 100-byte messages of ERS3WD have
 * their buffers at 1652001B, 1652101B, 1652201B (bank 7). */
static void three_100_byte_buffers_as_lane2(void)
{
    uint16_t b = 0, a = 0;
    fresh();
    CHECK_EQ(xmsg_pool_get(&s_p, 100, &b, &a), XMSG_POOL_OK);
    CHECK_EQ(a, 0052001u);
    CHECK_EQ(xmsg_pool_get(&s_p, 100, &b, &a), XMSG_POOL_OK);
    CHECK_EQ(a, 0052101u);
    CHECK_EQ(xmsg_pool_get(&s_p, 100, &b, &a), XMSG_POOL_OK);
    CHECK_EQ(a, 0052201u);
}

static void bytes_high_first(void)
{
    fresh();
    CHECK_EQ(xmsg_pool_set_byte(&s_p, BANK, 0052001u, 0, 0x12), 0);
    CHECK_EQ(xmsg_pool_set_byte(&s_p, BANK, 0052001u, 1, 0x34), 0);
    CHECK_EQ(w(0052001), 0x1234u);
    CHECK_EQ(xmsg_pool_byte(&s_p, BANK, 0052001u, 1), 0x34u);
}

/* Free chains: address order at start, head taken, last given back first given out. */
static void chains_reuse_order(void)
{
    static uint16_t tab[0176 * 7];
    XmsgWords m = {tab, sizeof tab / sizeof tab[0], 0160023u};
    XmsgChainDesc d;
    uint16_t e = 0;
    int i;
    CHECK_EQ(xmsg_chain_init(&d, &m, 0160023u, 7, 0176), XMSG_CHAIN_OK);
    for (i = 0; i < 9; i++)
    {
        CHECK_EQ(xmsg_chain_alloc(&d, &m, &e), XMSG_CHAIN_OK);
    }
    CHECK_EQ(d.head, 0160122u); /* lane 2: XPFRE 160122B with XPUSE 9 */
    CHECK_EQ(d.use, 9u);
    CHECK_EQ(xmsg_chain_release(&d, &m, 0160041u), XMSG_CHAIN_OK);
    CHECK_EQ(xmsg_chain_release(&d, &m, 0160032u), XMSG_CHAIN_OK);
    CHECK_EQ(xmsg_chain_alloc(&d, &m, &e), XMSG_CHAIN_OK);
    CHECK_EQ(e, 0160032u);
    CHECK_EQ(xmsg_chain_alloc(&d, &m, &e), XMSG_CHAIN_OK);
    CHECK_EQ(e, 0160041u);
    CHECK_EQ(d.max, 9u);
    while (xmsg_chain_alloc(&d, &m, &e) == XMSG_CHAIN_OK)
    {
    }
    CHECK_EQ(d.use, 0176u);
    CHECK_EQ(xmsg_chain_alloc(&d, &m, &e), XMSG_CHAIN_FULL);
    /* ZRREX: in address order. */
    CHECK_EQ(xmsg_chain_release_ordered(&d, &m, 0160104u), XMSG_CHAIN_OK);
    CHECK_EQ(xmsg_chain_release_ordered(&d, &m, 0160032u), XMSG_CHAIN_OK);
    CHECK_EQ(d.head, 0160032u);
    CHECK_EQ(xmsg_words_get(&m, 0160032u), 0160104u);
}

static void gendef(void)
{
    static const char text[] =
        "%  File name: (UTILITY)XMSG-SYS-DEF-L:SYMB\r\n"
        "X4TSK, Maximum number of task descriptors__________________(old: 80):80\r\n"
        "X5PRT, Maximum number of ports_____________________________(old: 128):126\r\n"
        "X4BPG, Message buffer space in pages_______________________(old: 25):30\r\n";
    static const char bad[] = "%\r\nX4MES, Maximum number of message elements(old: 256):\r\n";
    XmsgGenVars v;
    int line = 0;
    CHECK_EQ(xmsg_gendef_parse(&v, text, sizeof text - 1, &line), 0);
    CHECK_EQ(v.x4tsk, 80u);
    CHECK_EQ(v.x5prt, 126u);
    CHECK_EQ(v.x4bpg, 30u);
    CHECK_EQ(v.x4mes, 256u); /* not in the text: ND's default */
    CHECK_EQ(v.x4mmx, 2500u);
    CHECK_EQ(v.from_file, (uint16_t)(XMSG_GEN_X4TSK | XMSG_GEN_X5PRT | XMSG_GEN_X4BPG));
    CHECK_EQ(xmsg_gendef_parse(&v, bad, sizeof bad - 1, &line), -1);
    CHECK_EQ(line, 2);
}

int main(void)
{
    init_matches_lane2();
    block_sizes();
    get_first_fit_low_end();
    runs_out_and_refuses();
    three_100_byte_buffers_as_lane2();
    bytes_high_first();
    chains_reuse_order();
    gendef();
    TEST_DONE();
}

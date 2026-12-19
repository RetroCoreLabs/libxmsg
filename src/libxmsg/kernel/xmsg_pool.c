/*
 * xmsg_pool.c - XMSG's message buffer pool, cut as ZBINI, ZBGET and ZBREL of XMSG L03 cut it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Every step below carries the address of the instruction it follows in XMSG-KERNEL-L03.BPUN
 * (loaded at 120000B), so it can be checked against the listing. All arithmetic is in 16-bit
 * words, as the ND-100 does it. See xmsg_pool.h for the layout.
 */
#include "libxmsg/kernel/xmsg_pool.h"

#define UNIT_MASK     0177760u /* 16-word unit (AND at 133051B) */
#define SIZE_MASK     0177774u /* header without its two flag bits (AND at 133262B / 133416B) */
#define HDR_FREE      01u      /* bit 0: this block is free */
#define HDR_PREV_FREE 02u      /* bit 1: the block before this one is free */

static uint16_t *at(XmsgPool *p, uint16_t addr)
{
    if (addr < p->base_addr || (size_t)(addr - p->base_addr) >= p->nwords)
    {
        return NULL;
    }
    return &p->words[addr - p->base_addr];
}

static uint16_t rd(XmsgPool *p, uint16_t addr)
{
    const uint16_t *w = at(p, addr);
    return w != NULL ? *w : 0u;
}

static void wr(XmsgPool *p, uint16_t addr, uint16_t value)
{
    uint16_t *w = at(p, addr);
    if (w != NULL)
    {
        *w = value;
    }
}

XmsgPoolResult xmsg_pool_init(XmsgPool *pool, uint16_t *words, size_t nwords, uint16_t base_addr,
                              uint16_t bank, uint16_t start, uint16_t end)
{
    uint32_t s;
    uint16_t e;
    uint16_t units;

    if (pool == NULL || words == NULL)
    {
        return XMSG_POOL_NO_ROOM;
    }
    /* 132770B-133000B: start rounded UP to a 16-word unit; a carry would move it to the next
     * bank, which this pool does not build. */
    s = ((uint32_t)start + 017u) & UNIT_MASK;
    if (s > 0177777u)
    {
        return XMSG_POOL_ACROSS_BANKS;
    }
    /* 133001B-133003B: end rounded DOWN to a 16-word unit. */
    e = (uint16_t)(end & UNIT_MASK);
    /* 133004B-133017B: the size in words; negative, or 32 words or less: A=2. */
    if (e < s || (uint32_t)(e - s) <= 040u)
    {
        return XMSG_POOL_TOO_SMALL;
    }
    /* 133020B-133027B: in units of 4 words; above 177774B units: A=1. Within one bank the size
     * is at most 177760B words = 37774B units, so this never trips here; kept as the code has it. */
    units = (uint16_t)((uint16_t)(e - s) >> 2);
    if (units > SIZE_MASK)
    {
        return XMSG_POOL_TOO_BIG;
    }
    pool->words = words;
    pool->nwords = nwords;
    pool->base_addr = base_addr;
    if (at(pool, (uint16_t)s) == NULL || at(pool, e) == NULL)
    {
        return XMSG_POOL_NO_ROOM;
    }
    pool->xbbnk = bank;
    pool->xbstr = (uint16_t)s;
    pool->xbebk = bank;
    pool->xbend = e;
    pool->xbsav = 0u;
    pool->xbbsc = 0u;
    /* 133030B-133033B: one free block over the whole space. */
    wr(pool, (uint16_t)s, (uint16_t)(units | HDR_FREE));
    /* 133034B-133037B: the stop unit at XBEND: size 0, "the block before me is free". */
    wr(pool, e, HDR_PREV_FREE);
    /* 133040B-133047B: the free block's tag, its bank and start, in the two words before XBEND. */
    wr(pool, (uint16_t)(e - 2u), bank);
    wr(pool, (uint16_t)(e - 1u), (uint16_t)s);
    return XMSG_POOL_OK;
}

uint16_t xmsg_pool_block_words(uint16_t bytes)
{
    /* 133060B-133062B: bytes to words, rounded up (the bit shifted out is added back). */
    uint16_t w = (uint16_t)((bytes >> 1) + (bytes & 1u));
    /* 133063B-133065B: +16 words, in units of 4, rounded down to a multiple of 4 units. */
    uint16_t units = (uint16_t)(((uint16_t)(w + 020u) >> 2) & SIZE_MASK);
    return (uint16_t)(units << 2);
}

XmsgPoolResult xmsg_pool_get(XmsgPool *pool, uint16_t bytes, uint16_t *bank, uint16_t *addr)
{
    uint16_t want;
    uint16_t x;

    if (pool == NULL || pool->words == NULL)
    {
        return XMSG_POOL_NO_ROOM;
    }
    want = (uint16_t)(xmsg_pool_block_words(bytes) >> 2); /* units, kept in XBBSC (133066B) */
    pool->xbbsc = want;
    x = pool->xbstr; /* 133056B-133057B: the walk starts at XBSTR every time */
    for (;;)
    {
        uint16_t hdr;
        /* 133067B-133073B: at XBEND the walk ends: no block big enough (T=0, 133253B). */
        if (x == pool->xbend)
        {
            return XMSG_POOL_NO_SPACE;
        }
        /* 133074B-133114B: outside [XBSTR, XBEND): A=3. */
        if (x > pool->xbend || x < pool->xbstr)
        {
            return XMSG_POOL_BROKEN;
        }
        hdr = rd(pool, x);                         /* 133117B */
        if ((hdr & HDR_FREE) != 0u && hdr >= want) /* 133120B-133123B, unsigned compare */
        {
            uint16_t used_words = (uint16_t)(want << 2);
            uint16_t rest = (uint16_t)((uint16_t)(hdr & (uint16_t)~HDR_FREE) - want); /* 133202B */
            uint16_t next = (uint16_t)(x + used_words);                               /* 133204B */
            /* 133126B-133131B: a block that would run past the end of the bank is not built. */
            if ((uint32_t)x + used_words - 1u > 0177777u)
            {
                return XMSG_POOL_ACROSS_BANKS;
            }
            /* 133174B-133200B: the taken block's header is the size only (in use, and the block
             * before a free block is never free). */
            wr(pool, x, want);
            pool->xbbsc = pool->xbbnk; /* 133201B: STT ,B 5 */
            if (rest == 0u)
            {
                /* 133211B-133214B: an exact fit: the next block's "before me is free" goes. */
                wr(pool, next, (uint16_t)(rd(pool, next) & (uint16_t)~HDR_PREV_FREE));
            }
            else
            {
                /* 133216B: the rest's word 2 gets the taken block's address (STATX 2). The
                 * purpose of this word is not known; ZBREL uses words 1-2 of a free block as its
                 * own scratch (133362B), so nothing reads it as a field. Kept because the code
                 * writes it and XMSG's memory shows it. */
                wr(pool, (uint16_t)(next + 2u), x);
                /* 133217B-133221B: the rest is a free block after the taken one. */
                wr(pool, next, (uint16_t)(rest | HDR_FREE));
                /* 133222B-133236B: and its tag (bank, start) in its last two words. */
                {
                    uint16_t tag = (uint16_t)(next + (uint16_t)(rest << 2) - 2u);
                    wr(pool, tag, pool->xbbnk);
                    wr(pool, (uint16_t)(tag + 1u), next);
                }
            }
            /* 133242B-133245B: the data starts at the word after the header. */
            *bank = pool->xbbnk;
            *addr = (uint16_t)(x + 1u);
            return XMSG_POOL_OK;
        }
        /* 133246B-133252B: next block: header without flags, in words. */
        {
            uint16_t step = (uint16_t)((hdr & SIZE_MASK) << 2);
            if (step == 0u || (uint32_t)x + step > 0177777u)
            {
                return XMSG_POOL_BROKEN; /* a 0-size block before XBEND: the walk would never end */
            }
            x = (uint16_t)(x + step);
        }
    }
}

XmsgPoolResult xmsg_pool_release(XmsgPool *pool, uint16_t bank, uint16_t addr)
{
    uint16_t x;
    uint16_t hdr;
    uint16_t after;
    uint16_t start;
    uint16_t units;

    if (pool == NULL || pool->words == NULL)
    {
        return XMSG_POOL_NO_ROOM;
    }
    pool->xbbsc = bank; /* 133266B */
    x = (uint16_t)(addr - 1u);
    /* 133267B-133274B: the header must sit on a 16-word unit. */
    if ((x & UNIT_MASK) != x || bank != pool->xbbnk)
    {
        return XMSG_POOL_NOT_A_BUFFER;
    }
    /* 133275B-133312B: inside [XBSTR, XBEND). */
    if (x >= pool->xbend || x < pool->xbstr)
    {
        return XMSG_POOL_NOT_A_BUFFER;
    }
    hdr = rd(pool, x); /* 133313B */
    if ((hdr & HDR_FREE) != 0u)
    {
        return XMSG_POOL_NOT_A_BUFFER; /* 133314B-133316B: already free */
    }
    /* 133317B-133323B: the block after this one. */
    after = (uint16_t)(x + (uint16_t)((hdr & SIZE_MASK) << 2));
    {
        uint16_t nh = rd(pool, after); /* 133324B */
        if ((nh & HDR_FREE) != 0u)
        {
            /* 133327B-133340B: free too: the joined block ends after it. */
            after = (uint16_t)(after + (uint16_t)((nh & SIZE_MASK) << 2));
        }
    }
    /* 133341B-133344B */
    pool->xbbsc = pool->xbbnk;
    start = x;
    /* 133345B-133360B: "the block before me is free": start at that block, found by its tag. */
    if ((hdr & HDR_PREV_FREE) != 0u)
    {
        start = rd(pool, (uint16_t)(x - 1u)); /* LDXTX 1 at X-2: the tag's address word */
    }
    /* 133361B-133362B: the joined block's words 1-2 hold the bank and address of the block after
     * it while ZBREL works (STDTX 1); they stay in memory. */
    wr(pool, (uint16_t)(start + 1u), pool->xbbnk);
    wr(pool, (uint16_t)(start + 2u), after);
    /* 133363B-133372B: its header: the size, free. */
    units = (uint16_t)((uint16_t)(after - start) >> 2);
    wr(pool, start, (uint16_t)(units | HDR_FREE));
    /* 133373B-133401B: the block after it: "the block before me is free". */
    wr(pool, after, (uint16_t)(rd(pool, after) | HDR_PREV_FREE));
    /* 133402B-133411B: its tag in its last two words. */
    wr(pool, (uint16_t)(after - 2u), pool->xbbnk);
    wr(pool, (uint16_t)(after - 1u), start);
    return XMSG_POOL_OK;
}

size_t xmsg_pool_free_words(const XmsgPool *pool)
{
    size_t sum = 0;
    uint16_t x;
    if (pool == NULL || pool->words == NULL)
    {
        return 0;
    }
    x = pool->xbstr;
    while (x < pool->xbend)
    {
        uint16_t hdr = xmsg_pool_word(pool, pool->xbbnk, x);
        uint16_t step = (uint16_t)((hdr & SIZE_MASK) << 2);
        if (step == 0u)
        {
            break;
        }
        if ((hdr & HDR_FREE) != 0u)
        {
            sum += step;
        }
        x = (uint16_t)(x + step);
    }
    return sum;
}

int xmsg_pool_holds(const XmsgPool *pool, uint16_t bank, uint16_t addr)
{
    return pool != NULL && pool->words != NULL && bank == pool->xbbnk && addr >= pool->base_addr &&
           (size_t)(addr - pool->base_addr) < pool->nwords;
}

uint16_t xmsg_pool_word(const XmsgPool *pool, uint16_t bank, uint16_t addr)
{
    return xmsg_pool_holds(pool, bank, addr) ? pool->words[addr - pool->base_addr] : 0u;
}

int xmsg_pool_set_word(XmsgPool *pool, uint16_t bank, uint16_t addr, uint16_t value)
{
    if (!xmsg_pool_holds(pool, bank, addr))
    {
        return -1;
    }
    pool->words[addr - pool->base_addr] = value;
    return 0;
}

uint8_t xmsg_pool_byte(const XmsgPool *pool, uint16_t bank, uint16_t addr, uint32_t index)
{
    uint32_t a = (uint32_t)addr + (index >> 1);
    uint16_t w;
    if (a > 0177777u)
    {
        return 0u;
    }
    w = xmsg_pool_word(pool, bank, (uint16_t)a);
    return (uint8_t)((index & 1u) == 0u ? (w >> 8) : (w & 0377u));
}

int xmsg_pool_set_byte(XmsgPool *pool, uint16_t bank, uint16_t addr, uint32_t index, uint8_t value)
{
    uint32_t a = (uint32_t)addr + (index >> 1);
    uint16_t w;
    if (a > 0177777u || !xmsg_pool_holds(pool, bank, (uint16_t)a))
    {
        return -1;
    }
    w = pool->words[(uint16_t)a - pool->base_addr];
    w = (index & 1u) == 0u ? (uint16_t)((w & 0377u) | ((uint16_t)value << 8))
                           : (uint16_t)((w & 0177400u) | value);
    pool->words[(uint16_t)a - pool->base_addr] = w;
    return 0;
}

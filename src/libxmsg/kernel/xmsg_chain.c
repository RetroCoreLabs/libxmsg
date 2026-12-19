/*
 * xmsg_chain.c - XMSG's free chains, given out and taken back as ZRALL, ZRREL and ZRREX of
 * XMSG L03 do it. Instruction addresses refer to XMSG-KERNEL-L03.BPUN loaded at 120000B.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include "libxmsg/kernel/xmsg_chain.h"

static int inside(const XmsgWords *mem, uint16_t a)
{
    return mem != NULL && mem->words != NULL && a >= mem->base &&
           (size_t)(a - mem->base) < mem->nwords;
}

uint16_t xmsg_words_get(const XmsgWords *mem, uint16_t a)
{
    return inside(mem, a) ? mem->words[a - mem->base] : 0u;
}

int xmsg_words_set(XmsgWords *mem, uint16_t a, uint16_t value)
{
    if (!inside(mem, a))
    {
        return -1;
    }
    mem->words[a - mem->base] = value;
    return 0;
}

XmsgChainResult xmsg_chain_init(XmsgChainDesc *d, XmsgWords *mem, uint16_t first, uint16_t size,
                                uint16_t count)
{
    uint16_t i;
    if (d == NULL || size == 0u)
    {
        return XMSG_CHAIN_OUTSIDE;
    }
    if (count > 0u &&
        (!inside(mem, first) || !inside(mem, (uint16_t)(first + (uint16_t)(size * count) - 1u))))
    {
        return XMSG_CHAIN_OUTSIDE;
    }
    /* Address order, the last element's chain word 0 (measured order, see the header). */
    for (i = 0; i < count; i++)
    {
        uint16_t e = (uint16_t)(first + (uint16_t)(i * size));
        uint16_t next = (i + 1u < count) ? (uint16_t)(e + size) : 0u;
        (void)xmsg_words_set(mem, e, next);
    }
    d->head = count > 0u ? first : 0u;
    d->use = 0u;
    d->max = 0u;
    d->limit = count;
    return XMSG_CHAIN_OK;
}

XmsgChainResult xmsg_chain_alloc(XmsgChainDesc *d, XmsgWords *mem, uint16_t *elem)
{
    uint16_t e;
    if (d == NULL || elem == NULL)
    {
        return XMSG_CHAIN_OUTSIDE;
    }
    e = d->head; /* 132620B */
    if (e == 0u)
    {
        /* 132622B-132627B: no free element: at the limit it is "full" (A=0, skip return);
         * below it the chain and the count disagree (plain return). */
        return d->use == d->limit ? XMSG_CHAIN_FULL : XMSG_CHAIN_BROKEN;
    }
    /* 132630B-132634B: a free element while the count is at the limit: plain return. */
    if (d->use == d->limit)
    {
        return XMSG_CHAIN_BROKEN;
    }
    if (!inside(mem, e))
    {
        return XMSG_CHAIN_OUTSIDE;
    }
    d->use++;            /* 132635B-132636B */
    if (d->max < d->use) /* 132637B-132642B */
    {
        d->max = d->use;
    }
    d->head = xmsg_words_get(mem, e); /* 132643B-132646B: the head moves to the next one */
    *elem = e;
    return XMSG_CHAIN_OK;
}

XmsgChainResult xmsg_chain_release(XmsgChainDesc *d, XmsgWords *mem, uint16_t elem)
{
    if (d == NULL || !inside(mem, elem))
    {
        return XMSG_CHAIN_OUTSIDE;
    }
    /* 132653B-132656B: use - 1 below 0: plain return, nothing changed. */
    if (d->use == 0u)
    {
        return XMSG_CHAIN_BROKEN;
    }
    d->use--;                                 /* 132657B */
    (void)xmsg_words_set(mem, elem, d->head); /* 132660B-132663B: in front of the head */
    d->head = elem;
    return XMSG_CHAIN_OK;
}

XmsgChainResult xmsg_chain_release_ordered(XmsgChainDesc *d, XmsgWords *mem, uint16_t elem)
{
    uint16_t prev = 0u; /* 0 = the descriptor's head word */
    uint16_t t;
    if (d == NULL || !inside(mem, elem))
    {
        return XMSG_CHAIN_OUTSIDE;
    }
    if (d->use == 0u) /* 132666B-132671B */
    {
        return XMSG_CHAIN_BROKEN;
    }
    d->use--; /* 132672B */
    t = d->head;
    /* 132673B-132703B: walk while the next element lies below this one (unsigned compare). The
     * test at 132701B (element equal to the one just stepped to) can never hold after a "below"
     * step, so an element that is on the chain already is put in again in front of itself, as
     * the real code does. */
    while (t != 0u && t < elem)
    {
        prev = t;
        t = xmsg_words_get(mem, t);
    }
    /* 132704B-132706B */
    if (prev == 0u)
    {
        d->head = elem;
    }
    else
    {
        (void)xmsg_words_set(mem, prev, elem);
    }
    (void)xmsg_words_set(mem, elem, t);
    return XMSG_CHAIN_OK;
}

/*
 * xmsg_chain.h - XMSG's free chains: the free port, task, message, link, datagram and frame
 * elements of the kernel's tables, given out and taken back the way XMSG L03's ZRALL, ZRREL and
 * ZRREX do it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Source: the code of XMSG-KERNEL-L03.BPUN read with nd100-dis (routine addresses from
 * XMSG-SYMBOL-L03.SYMB: ZRALL 132617B, ZRREL 132652B, ZRREX 132665B). Each is called with X = the
 * offset of a four-word descriptor in the basefield, B = the basefield, so X+B is e.g. XPFRE:
 *     +0 head of the free chain (address of the first free element, 0 = none)
 *     +1 number of elements in use      (XPUSE, XMUSE, XTUSE ...)
 *     +2 most ever in use               (XPMAX, XMMAX, XTMAX ...)
 *     +3 the limit                      (XPLIM, XMLIM, XTLIM ...)
 * Word 0 of every element is its chain word (XPCHN, XMCHN, XTCHN ...).
 *
 * The order (read in the code, and seen on lane 2):
 *  - ZRALL takes the HEAD of the free chain;
 *  - ZRREL puts the element back at the HEAD: the last given back is the first given out again
 *    (port release in 131421B-131431B and message release in 130624B-130632B go through ZRREL;
 *    nd-lang probe MONXC measured "last closed, first given" for ports);
 *  - ZRREX puts the element back in address order (no caller found by a search for its address
 *    as a constant; kept because it is in the kernel);
 *  - after start-up the free heads on lane 2 are the element right after the ones in use, for
 *    ports (XPFRE 160122B = 10th element, XPUSE 9), tasks (XTFRE 153035B = 6th, XTUSE 5) and
 *    messages (XMFRE 161621B = 5th, XMUSE 4): the chains start in address order. The code that
 *    builds them at start-up is not in the kernel image and was NOT read; the order is measured.
 *
 * The elements live in a table memory the caller owns; the chain functions reach it through
 * XmsgWords, so the same code serves every table.
 */
#ifndef XMSG_KERNEL_CHAIN_H
#define XMSG_KERNEL_CHAIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** A stretch of table memory: words[a - base] is the word at address a. */
typedef struct XmsgWords
{
    uint16_t *words;
    size_t nwords;
    uint16_t base;
} XmsgWords;

/** A free-chain descriptor, the four basefield words named above. */
typedef struct XmsgChainDesc
{
    uint16_t head;
    uint16_t use;
    uint16_t max;
    uint16_t limit;
} XmsgChainDesc;

typedef enum XmsgChainResult
{
    /** ZRALL/ZRREL skip return with an element. */
    XMSG_CHAIN_OK = 0,
    /** ZRALL skip return with A=0: no free element and the use count is at the limit. */
    XMSG_CHAIN_FULL = 1,
    /**
     * ZRALL/ZRREL/ZRREX plain return: the chain and the counts disagree (ZRALL: head 0 but use
     * below the limit, or a head while use is at the limit; ZRREL/ZRREX: use already 0).
     */
    XMSG_CHAIN_BROKEN = 2,
    /** An element address outside the table memory. */
    XMSG_CHAIN_OUTSIDE = 3
} XmsgChainResult;

/**
 * Build the free chain of `count` elements of `size` words from address `first`, in address
 * order (the order lane 2 shows after start-up), use 0, max 0, limit `count`.
 */
XmsgChainResult xmsg_chain_init(XmsgChainDesc *d, XmsgWords *mem, uint16_t first, uint16_t size,
                                uint16_t count);

/** ZRALL: take the head element. On XMSG_CHAIN_OK *elem is its address. */
XmsgChainResult xmsg_chain_alloc(XmsgChainDesc *d, XmsgWords *mem, uint16_t *elem);

/** ZRREL: put `elem` back at the head. */
XmsgChainResult xmsg_chain_release(XmsgChainDesc *d, XmsgWords *mem, uint16_t elem);

/** ZRREX: put `elem` back in address order. */
XmsgChainResult xmsg_chain_release_ordered(XmsgChainDesc *d, XmsgWords *mem, uint16_t elem);

/** The word at address a of the table memory; 0 outside it. */
uint16_t xmsg_words_get(const XmsgWords *mem, uint16_t a);

/** Write the word at address a. Returns 0, or -1 outside the table memory. */
int xmsg_words_set(XmsgWords *mem, uint16_t a, uint16_t value);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_KERNEL_CHAIN_H */

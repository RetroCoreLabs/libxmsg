/*
 * xmsg_pool.h - XMSG's message buffer pool: one stretch of 16-bit ND words, cut into blocks by size
 * the way XMSG L03's own buffer routines ZBINI, ZBGET and ZBREL cut it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Source: the code of XMSG-KERNEL-L03.BPUN (NDInsight SINTRAN/XMSG/nd-files; loaded at 120000B,
 * 56000B words), read instruction by instruction with nd100-dis; routine addresses from
 * XMSG-SYMBOL-L03.SYMB: ZBINI 132766B, ZBGET 133054B, ZBREL 133263B. Each is called with X = the
 * address of XBBNK in the basefield (XBDES), so the six words XBBNK, XBSTR, XBEBK, XBEND, XBSAV,
 * XBBSC are the pool's descriptor. Write-up and the lane-2 check: nd-lang
 * docs/measurements/xmsg-buffer-pool-lane2-2026-12-13.md.
 *
 * The layout the routines keep (read):
 *  - blocks are a whole number of 16-word units; the first word of each block is its header:
 *    the size in units of 4 words (so always a multiple of 4) in bits 2-15, bit 0 set when the
 *    block is free, bit 1 set when the block BEFORE it is free;
 *  - a free block's last two words hold the bank and the address of its own first word, so the
 *    block after it can find its start (the boundary tag);
 *  - the 16-word unit at XBEND is not buffer space: its header word holds 2 (size 0, "the block
 *    before me is free"), and stops every walk;
 *  - ZBGET walks the blocks in address order from XBSTR and takes the FIRST free block big enough;
 *    the buffer is cut from the low end of that block and the rest stays free after it;
 *  - a buffer of N bytes takes ((ceil(N/2) + 16) rounded down to 16) words, header included; the
 *    data starts at the word after the header, and that address is what the message header's
 *    XMDAB/XMDAW holds;
 *  - ZBREL joins the freed block with a free block after it and a free block before it.
 *
 * The pool is held as words, never as host bytes: a byte of a message is the high or the low half
 * of an ND word (high byte first), read and written through xmsg_pool_byte / xmsg_pool_set_byte.
 *
 * Not built (refused by name): a pool that crosses a bank boundary. ZBGET and ZBREL have code for
 * a block that runs into the next bank (133130B-133173B, 133223B-133226B); it is not carried over
 * here, and xmsg_pool_init refuses such a pool with XMSG_POOL_ACROSS_BANKS.
 */
#ifndef XMSG_KERNEL_POOL_H
#define XMSG_KERNEL_POOL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** Results. The numbered ones are the codes XMSG's routines give in A. */
typedef enum XmsgPoolResult
{
    XMSG_POOL_OK = 0,
    /** ZBINI A=1: the pool is too big for a header (more than 177774B units). */
    XMSG_POOL_TOO_BIG = 1,
    /** ZBINI A=2: the end lies before the start, or the pool is 32 words or less. */
    XMSG_POOL_TOO_SMALL = 2,
    /** ZBGET A=3: the walk left the pool (headers broken). */
    XMSG_POOL_BROKEN = 3,
    /** ZBREL A=4: the address is not a buffer of this pool, or the block is already free. */
    XMSG_POOL_NOT_A_BUFFER = 4,
    /** ZBGET's other answer (T=0 at its skip return): no free block is big enough. */
    XMSG_POOL_NO_SPACE = 5,
    /** Not built: a pool across a bank boundary (see the file comment). */
    XMSG_POOL_ACROSS_BANKS = 6,
    /** The caller's word array does not cover the pool. */
    XMSG_POOL_NO_ROOM = 7
} XmsgPoolResult;

/**
 * The pool. The six descriptor words have XMSG's basefield names; the basefield in the kernel
 * shows them from here. `words` holds the pool's words from `base_addr` on: words[a - base_addr]
 * is the word at address a of bank `bank`.
 */
typedef struct XmsgPool
{
    uint16_t xbbnk; /* XBBNK bank of the start of the buffer space */
    uint16_t xbstr; /* XBSTR start of the buffer space, rounded up to 16 words by ZBINI */
    uint16_t xbebk; /* XBEBK bank of the end */
    uint16_t xbend; /* XBEND end, rounded down to 16 words by ZBINI: the stop unit */
    uint16_t xbsav; /* XBSAV the B register a routine saved (the caller's B; 0 here) */
    uint16_t xbbsc; /* XBBSC the routines' scratch word, left as the last routine left it */
    uint16_t *words;
    size_t nwords;
    uint16_t base_addr;
} XmsgPool;

/**
 * ZBINI: set the pool up over `words` (nwords words, the first at address `base_addr` of `bank`)
 * for the space from `start` to `end` in that bank, as XMSG's start-up gives ZBINI XBSTR and XBEND.
 * The whole space becomes one free block. Returns XMSG_POOL_OK or a result above.
 */
XmsgPoolResult xmsg_pool_init(XmsgPool *pool, uint16_t *words, size_t nwords, uint16_t base_addr,
                              uint16_t bank, uint16_t start, uint16_t end);

/** The number of words a buffer of `bytes` bytes takes, header included (ZBGET 133060B-133065B). */
uint16_t xmsg_pool_block_words(uint16_t bytes);

/**
 * ZBGET: a buffer of `bytes` bytes. On XMSG_POOL_OK *bank and *addr are where its data starts
 * (the values for XMDAB and XMDAW).
 */
XmsgPoolResult xmsg_pool_get(XmsgPool *pool, uint16_t bytes, uint16_t *bank, uint16_t *addr);

/** ZBREL: give back the buffer whose data starts at (bank, addr). */
XmsgPoolResult xmsg_pool_release(XmsgPool *pool, uint16_t bank, uint16_t addr);

/** Free words in the pool: the sum of the free blocks, headers included. */
size_t xmsg_pool_free_words(const XmsgPool *pool);

/** True when (bank, addr) is a word of the pool's array. */
int xmsg_pool_holds(const XmsgPool *pool, uint16_t bank, uint16_t addr);

/** The word at (bank, addr); 0 when the pool does not hold it (callers check xmsg_pool_holds). */
uint16_t xmsg_pool_word(const XmsgPool *pool, uint16_t bank, uint16_t addr);

/** Write the word at (bank, addr). Returns 0, or -1 when the pool does not hold it. */
int xmsg_pool_set_word(XmsgPool *pool, uint16_t bank, uint16_t addr, uint16_t value);

/** Byte `index` counted from the word at (bank, addr), high byte first (ND byte order). */
uint8_t xmsg_pool_byte(const XmsgPool *pool, uint16_t bank, uint16_t addr, uint32_t index);

/** Write byte `index` counted from the word at (bank, addr). Returns 0, or -1 outside the pool. */
int xmsg_pool_set_byte(XmsgPool *pool, uint16_t bank, uint16_t addr, uint32_t index, uint8_t value);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_KERNEL_POOL_H */

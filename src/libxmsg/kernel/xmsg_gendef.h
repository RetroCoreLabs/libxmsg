/*
 * xmsg_gendef.h - XMSG's generation variables (the table sizes) read from the text of
 * (UTILITY)XMSG-SYS-DEF-L:SYMB, with ND's shipped values when a variable or the file is missing.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Source: the file itself (NDInsight SINTRAN/XMSG/nd-files/XMSG-SYS-DEF-L.SYMB, written
 * 06-JUL-98) and the XMSG product description ND-210373L section 10.5: one variable a line,
 *     NAME, meaning____(old: v):v
 * and "the value at the END of each variable" is the one used, in decimal. Real XMSG takes the
 * values when it is loaded and started; they do not change while it runs.
 *
 * The defaults are that file's values: 80 tasks, 128 ports, 768 names, 256 message elements,
 * 2500 bytes largest message, 25 pages of buffer space. A SINTRAN can be generated with others:
 * the lane-2 pack's (SYSTEM)XMSG-SYMBOL-LIST:SYMB has X5PRT=176B (126 ports), which is why
 * lane 2 shows 126 port elements (nd-lang docs/measurements/xmsg-buffer-pool-lane2-2026-12-13.md).
 */
#ifndef XMSG_KERNEL_GENDEF_H
#define XMSG_KERNEL_GENDEF_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/** The generation variables the kernel uses, by their XMSG names. */
typedef struct XmsgGenVars
{
    uint16_t x4tsk; /* X4TSK maximum number of task descriptors */
    uint16_t x5prt; /* X5PRT maximum number of ports */
    uint16_t x4nam; /* X4NAM maximum number of named systems/ports */
    uint16_t x4mes; /* X4MES maximum number of message elements */
    uint16_t x4mmx; /* X4MMX maximum message size in bytes */
    uint16_t x4bpg; /* X4BPG message buffer space in pages */
    /** Bit per field above: 1 = the value came from the file, 0 = ND's default. */
    uint16_t from_file;
} XmsgGenVars;

enum
{
    XMSG_GEN_X4TSK = 1u << 0,
    XMSG_GEN_X5PRT = 1u << 1,
    XMSG_GEN_X4NAM = 1u << 2,
    XMSG_GEN_X4MES = 1u << 3,
    XMSG_GEN_X4MMX = 1u << 4,
    XMSG_GEN_X4BPG = 1u << 5
};

/** ND's shipped values (the file's own, 06-JUL-98). */
void xmsg_gendef_defaults(XmsgGenVars *v);

/**
 * Read the variables from the file's text (len bytes; the parity bit of each byte is ignored, as
 * SINTRAN text files may carry it). Variables the text does not have keep ND's default.
 * Returns 0, or -1 when a line for one of the variables above has no number after its last colon,
 * or a number of 0 or above 65535; *bad_line is then that line's number (from 1).
 */
int xmsg_gendef_parse(XmsgGenVars *v, const char *text, size_t len, int *bad_line);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_KERNEL_GENDEF_H */

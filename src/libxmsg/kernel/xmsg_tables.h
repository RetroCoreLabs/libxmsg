/*
 * xmsg_tables.h - the XMSG kernel's own tables in SINTRAN III's layout: the basefield, the system
 * element, the port element and the task block, and the serializers that give them out as the
 * 16-bit words a privileged program reads with XFABR.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Sources (NDInsight SINTRAN/XMSG/nd-files, ND's own commented symbol files of XMSG version L):
 *  - XMSG-POFTABS-L03.SYMB: the basefield (`DISP 5BASE=0` to "END OF BASEFIELD DEFINITION"), the
 *    port element (`DISP 5PLEN=0`, 7 words) and its XPSTA bits, the system element
 *    (`DISP XS5LN=0`, 9 words) and its XSSTA bits;
 *  - XMSG-SYSTABS-L03.SYMB: the task block (`DISP 5TLEN=0`, 42B words).
 * Every field of those definitions is here, in their order, with the word offset in octal. The
 * basefield takes the `@LIB 8XPTX-,` copy of PSTAT (the ND-100 one) and not the `@LIB 8XPTX` one
 * marked "Spare": with that choice the words lane 2 read fit the definition word for word
 * (nd-lang docs/measurements/xfabr-lane2-2026-12-13.md, "The basefield at 120200B").
 *
 * These structs are the kernel's live state: the kernel creates, changes and removes systems,
 * ports and tasks in them as XMSG runs, and every MON call that gives a field out looks it up here
 * at call time. A field the kernel holds no value for stays 0 (owner decision 2026-12-13); each
 * such field is named where the kernel fills the structs.
 *
 * All words are 16 bits, as on the ND-100. Octal everywhere, as in the symbol files.
 */
#ifndef XMSG_KERNEL_TABLES_H
#define XMSG_KERNEL_TABLES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* ---- the basefield: XMSG-POFTABS-L03.SYMB `DISP 5BASE=0`, 177B words ---------------------- */
typedef struct XmsgBasefield
{
    /* static information assembled in */
    uint16_t xinit; /* +000 XINIT  set non-zero by initialisation */
    uint16_t x8end; /* +001 X8END  last word usable in kernel for buffers/tables */
    uint16_t x7mmx; /* +002 X7MMX  max. message size in bytes */
    uint16_t x7fsz; /* +003 X7FSZ  maximum frame size in bytes */
    uint16_t x7to1; /* +004 X7TO1  timeout for reception of a datagram (XTUs) */
    uint16_t x7to2; /* +005 X7TO2  timeout for transmit of a datagram (XTUs) */
    uint16_t x7tra; /* +006 X7TRA  number of trace buffers */
    uint16_t x7mts; /* +007 X7MTS  max memory usable by a task at any time */
    uint16_t x7rtv; /* +010 X7RTV  max number of RT programs */
    uint16_t x7sir; /* +011 X7SIR  size of the system ident and routing table */
    uint16_t x7lnk; /* +012 X7LNK  max number of links accessible */
    uint16_t x7tsk; /* +013 X7TSK  number of task elements */
    uint16_t x7prt; /* +014 X7PRT  number of port elements */
    uint16_t x7mes; /* +015 X7MES  number of message elements */
    uint16_t x7com; /* +016 X7COM  number of communication datagram elements */
    uint16_t x7frm; /* +017 X7FRM  number of receive frame buffers */
    uint16_t xqstr; /* +020 XQSTR  start of the level 5 queue table */
    uint16_t xqend; /* +021 XQEND  address following the end of that table */
    uint16_t x8fch; /* +022 X8FCH  head of the function chain */
    /* crash information */
    uint16_t xcrar; /* +023 XCRAR  reason (internal code in XMSG-VALUES) */
    uint16_t xcrap; /* +024 XCRAP  called from */
    /* set by the level 14 driver */
    uint16_t pstat; /* +025 PSTAT  paging status in bit 15 (`@LIB 8XPTX-,` copy) */
    uint16_t s14br; /* +026 S14BR  saved level 14 B register */
    uint16_t xpvl;  /* +027 XPVL   previous level (multiplied by 8) */
    uint16_t xindx; /* +030 XINDX  index of the RT description in the RT table */
    /* physical memory allocation, set up by XROUT initialisation */
    uint16_t xbpbk; /* +031 XBPBK  bank the kernel is loaded in */
    uint16_t xbtbk; /* +032 XBTBK  bank the tables are loaded in */
    uint16_t xbbnk; /* +033 XBBNK  bank of the start of message buffer space */
    uint16_t xbstr; /* +034 XBSTR  start of buffer space (within XBBNK) */
    uint16_t xbebk; /* +035 XBEBK  bank where message buffer space ends */
    uint16_t xbend; /* +036 XBEND  end of buffer space (within XBEBK) */
    uint16_t xbsav; /* +037 XBSAV  save location of the buffer allocation routines */
    uint16_t xbbsc; /* +040 XBBSC  scratch location of the buffer allocation routines */
    uint16_t xbdes; /* +041 XBDES  address of XBBNK */
    uint16_t x8lnk; /* +042 X8LNK  start of the link table */
    uint16_t x8tsk; /* +043 X8TSK  start of the task table */
    uint16_t x8prt; /* +044 X8PRT  start of the port table */
    uint16_t x8mes; /* +045 X8MES  start of the message table (PIT part) */
    uint16_t x8com; /* +046 X8COM  start of the communication blocks */
    uint16_t x8frm; /* +047 X8FRM  start of the receive frame blocks */
    uint16_t x8tra; /* +050 X8TRA  first trace buffer descriptor */
    uint16_t x8fun; /* +051 X8FUN  start of the function vector */
    uint16_t x8rtv; /* +052 X8RTV  RT vector (2 words per RT program) */
    uint16_t x8sir; /* +053 X8SIR  start of the system ident and routing table (in XBTBK) */
    uint16_t x8mcb; /* +054 X8MCB  multi-call buffer start */
    uint16_t x8trb; /* +055 X8TRB  first trace buffer (in XBTBK) */
    uint16_t x8fbf; /* +056 X8FBF  first frame buffer (in XBTBK) */
    uint16_t x8lbf; /* +057 X8LBF  last word used for frame buffers */
    /* multi-system info and routing connection */
    uint16_t xsyid; /* +060 XSYID  local system number */
    uint16_t xrfna; /* +061 XRFNA  not 0: forwarding not allowed */
    uint16_t xrprt; /* +062 XRPRT  routing port number (XROUT) */
    uint16_t xcprn; /* +063 XCPRN  COSMOS routing manager port and random number, or 0 */
    uint16_t xrsys; /* +064 XRSYS  current remote system */
    /* kernel work area */
    uint16_t xctpt; /* +065 XCTPT  caller's task block */
    uint16_t xstat; /* +066 XSTAT  result status */
    uint16_t xfunc; /* +067 XFUNC  current function number */
    uint16_t xpcln; /* +070 XPCLN  current length parameter */
    uint16_t xpdsp; /* +071 XPDSP  displacement within message in bytes */
    /* network layer */
    uint16_t xshea; /* +072 XSHEA  header for XS elements: the address of the 16 hash heads */
    uint16_t xsfre; /* +073 XSFRE  header of the free chain of XS elements */
    uint16_t xsuse; /* +074 XSUSE  XS elements in use */
    uint16_t xsmus; /* +075 XSMUS  most XS elements used */
    uint16_t xncna; /* +076 XNCNA  current network address */
    uint16_t xncsm; /* +077 XNCSM  checksum state for XNCNA */
    uint16_t xnptr; /* +100 XNPTR  bytes sent of the current message */
    uint16_t xncms; /* +101 XNCMS  message being sent */
    uint16_t xnseq; /* +102 XNSEQ  datagram reference number */
    uint16_t xntqh; /* +103 XNTQH  transmit queue head */
    uint16_t xnwqh; /* +104 XNWQH  wait queue for start-up */
    uint16_t xncxd; /* +105 XNCXD  current XD block */
    uint16_t xnrqh; /* +106 XNRQH  queue of messages under reception */
    uint16_t xnxqh; /* +107 XNXQH  transmit queue without delivery confirmation */
    /* link descriptors */
    uint16_t xlfre; /* +110 XLFRE */
    uint16_t xluse; /* +111 XLUSE */
    uint16_t xlmax; /* +112 XLMAX */
    uint16_t xllim; /* +113 XLLIM */
    uint16_t xlcxl; /* +114 XLCXL */
    /* task descriptors */
    uint16_t xtfre; /* +115 XTFRE */
    uint16_t xtuse; /* +116 XTUSE */
    uint16_t xtmax; /* +117 XTMAX */
    uint16_t xtlim; /* +120 XTLIM */
    /* ports */
    uint16_t xpfre; /* +121 XPFRE  header of the free chain */
    uint16_t xpuse; /* +122 XPUSE  entries in use */
    uint16_t xpmax; /* +123 XPMAX  most entries used */
    uint16_t xplim; /* +124 XPLIM  total number of entries */
    uint16_t xploc; /* +125 XPLOC  current local port */
    uint16_t xprem; /* +126 XPREM  current remote port */
    /* messages */
    uint16_t xmfre; /* +127 XMFRE */
    uint16_t xmuse; /* +130 XMUSE */
    uint16_t xmmax; /* +131 XMMAX */
    uint16_t xmlim; /* +132 XMLIM */
    uint16_t xmcur; /* +133 XMCUR */
    /* the message header swapped in by YMSWP */
    uint16_t xmthd; /* +134 XMTHD */
    uint16_t xmsta; /* +135 XMSTA */
    uint16_t xmdsy; /* +136 XMDSY */
    uint16_t xmdpt; /* +137 XMDPT */
    uint16_t xmssy; /* +140 XMSSY */
    uint16_t xmspt; /* +141 XMSPT */
    uint16_t xmcsm; /* +142 XMCSM */
    uint16_t xmlix; /* +143 XMLIX */
    uint16_t xmsiz; /* +144 XMSIZ */
    uint16_t xmdab; /* +145 XMDAB */
    uint16_t xmdaw; /* +146 XMDAW */
    uint16_t xmlen; /* +147 XMLEN */
    uint16_t xmscr; /* +150 XMSCR */
    uint16_t xmtim; /* +151 XMTIM */
    uint16_t xmtpt; /* +152 XMTPT */
    uint16_t xmall; /* +153 XMALL */
    uint16_t xmprt; /* +154 XMPRT */
    /* transmit datagram elements */
    uint16_t xdfre; /* +155 XDFRE */
    uint16_t xduse; /* +156 XDUSE */
    uint16_t xdmax; /* +157 XDMAX */
    uint16_t xdlim; /* +160 XDLIM */
    uint16_t xdtrn; /* +161 XDTRN */
    /* receive frame elements */
    uint16_t xffre; /* +162 XFFRE */
    uint16_t xfuse; /* +163 XFUSE */
    uint16_t xfmax; /* +164 XFMAX */
    uint16_t xflim; /* +165 XFLIM */
    /* trace */
    uint16_t xzrta; /* +166 XZRTA */
    uint16_t xzfno; /* +167 XZFNO */
    uint16_t xzbno; /* +170 XZBNO */
    uint16_t xzsno; /* +171 XZSNO */
    uint16_t xzfil; /* +172 XZFIL */
    uint16_t xzemp; /* +173 XZEMP */
    uint16_t xzmis; /* +174 XZMIS */
    uint16_t xzflg; /* +175 XZFLG */
    uint16_t xztic; /* +176 XZTIC  set to -1 each clock tick */
} XmsgBasefield;

#define XMSG_BASEFIELD_WORDS 0177u

/* The 16 hash heads of the system elements, at the address in XSHEA (lane 2: XSHEA 120522B, the
 * heads 120522B-120541B). XMSG-COMMAND's format FXST1 reads `XSHEA+T0.` for T0 0..15. */
#define XMSG_XSHEA_HEADS 16u

/* ---- the system element: XMSG-POFTABS-L03.SYMB `DISP XS5LN=0`, 9 words ------------------ */
typedef struct XmsgSystemElement
{
    uint16_t xschn; /* +0 XSCHN  chain through active or free blocks */
    uint16_t xssid; /* +1 XSSID  system id, 0 if free */
    uint16_t xslnk; /* +2 XSLNK  link to use, 0 if not accessible */
    uint16_t xssad; /* +3 XSSAD  secondary address (via a gateway) */
    uint16_t xsssq; /* +4 XSSSQ  send sequence number */
    uint16_t xsscn; /* +5 XSSCN  send control and counter (0 dead, <0 init, >0 run) */
    uint16_t xsrsq; /* +6 XSRSQ  receive sequence number */
    uint16_t xssta; /* +7 XSSTA  system status word */
    uint16_t xshop; /* +8 XSHOP  number of hops to this system */
} XmsgSystemElement;

#define XMSG_SYSTEM_ELEMENT_WORDS 9u
/* XSSTA bits (octal in the symbol file: 10, 11, 12) */
#define XMSG_5SFRI 8u  /* defined as friend */
#define XMSG_5SLEC 9u  /* checksum on datagrams enabled in the local system */
#define XMSG_5SREC 10u /* checksum on datagrams enabled in the remote system */

/* ---- the port element: XMSG-POFTABS-L03.SYMB `DISP 5PLEN=0`, 7 words -------------------- */
typedef struct XmsgPortElement
{
    uint16_t xpchn; /* +0 XPCHN  chain for free ports, or the ports of one task */
    uint16_t xpsta; /* +1 XPSTA  port status word */
    uint16_t xptpt; /* +2 XPTPT  the owner's task block */
    uint16_t xpchk; /* +3 XPCHK  check part of the magic number */
    uint16_t xpqhd; /* +4 XPQHD  message queue head */
    uint16_t xplen; /* +5 XPLEN  message queue length */
    uint16_t xpcms; /* +6 XPCMS  port current message (XPIMC when 5PIMX is set) */
} XmsgPortElement;

#define XMSG_PORT_ELEMENT_WORDS 7u
/* XPSTA bits (octal in the symbol file: 0, 2, 3, 4, 16, 17) */
#define XMSG_5PKOC 0u  /* kick XROUT on close (set by XROUT) */
#define XMSG_5PWAI 2u  /* a receive with wait was done on this port */
#define XMSG_5PROU 3u  /* this port is the routing port (XROUT) */
#define XMSG_5PWAK 4u  /* filling the empty queue gives a wake-up */
#define XMSG_5PIMX 14u /* immediate execution of the code at XPIMC */
#define XMSG_5PACT 15u /* port active */

/* ---- the task block: XMSG-SYSTABS-L03.SYMB `DISP 5TLEN=0`, 42B words -------------------- */
typedef struct XmsgTaskBlock
{
    uint16_t xtchn;    /* +00 XTCHN  chain for free / waiting for resources */
    uint16_t xtsta;    /* +01 XTSTA  status word */
    uint16_t xtrta;    /* +02 XTRTA  RT address, or 0 for a driver */
    uint16_t xtprt;    /* +03 XTPRT  port chain header */
    uint16_t xtmem[2]; /* +04 XTMEM  bytes of memory in use (double word) */
    uint16_t xtcms;    /* +06 XTCMS  task current message */
    uint16_t xtsts;    /* +07 XTSTS  bit 15 paging status, bits 0-4 interrupt level */
    uint16_t xtprg;    /* +10 XTPRG  save area: P */
    uint16_t xtxrg;    /* +11 XTXRG  X */
    uint16_t xttrg;    /* +12 XTTRG  T */
    uint16_t xtarg;    /* +13 XTARG  A */
    uint16_t xtdrg;    /* +14 XTDRG  D */
    uint16_t xtlrg;    /* +15 XTLRG  L */
    uint16_t xtsrg;    /* +16 XTSRG  S */
    uint16_t xtbrg;    /* +17 XTBRG  B */
    uint16_t xtapr;    /* +20 XTAPR  saved ACTPRI while on level 1 in XMSG */
    uint16_t xttap;    /* +21 XTTAP  bank of a data transfer (XTTDF, the same word) */
    uint16_t xtubf;    /* +22 XTUBF  user buffer address */
    uint16_t xtsbk;    /* +23 XTSBK  system buffer bank */
    uint16_t xtsbf;    /* +24 XTSBF  system buffer address */
    uint16_t xtcnt;    /* +25 XTCNT  transfer count in bytes */
    uint16_t xttcn;    /* +26 XTTCN  multicall pointer */
    uint16_t xthom;    /* +27 XTHOM  restart address in XMSG, or 0 */
    uint16_t xtasg;    /* +30 XTASG  actual segments 1 and 2 */
    uint16_t xtusg;    /* +31 XTUSG  PIT number and user segment */
    uint16_t xtach;    /* +32 XTACH  chain of free allocated messages */
    uint16_t xtams;    /* +33 XTAMS  size of an allocated message in bytes */
    uint16_t xtuac;    /* +34 XTUAC  chain of free allocated messages for exclusive use */
    uint16_t xtums;    /* +35 XTUMS  size of an exclusive allocated message */
    uint16_t xtmmh;    /* +36 XTMMH  max memory allowed, high word */
    uint16_t xtmml;    /* +37 XTMML  max memory allowed, low word */
    uint16_t xtfun;    /* +40 XTFUN  current or most recent function */
    uint16_t xtcon;    /* +41 XTCON  function continue address, or 0 */
} XmsgTaskBlock;

#define XMSG_TASK_BLOCK_WORDS 042u

/* ---- the message table element: XMSG-POFTABS-L03.SYMB `DISP 5MLEN=0`, 3 words ------------- */
typedef struct XmsgMessageElement
{
    /* +0 XMCHN  chain through the lists of messages (free chain XMFRE, port queues) */
    uint16_t xmchn;
    uint16_t xmhab; /* +1 XMHAB  bank of the message header, with the 5MACT and 5MPCM bits */
    uint16_t xmhaw; /* +2 XMHAW  word in that bank of the message header */
} XmsgMessageElement;

#define XMSG_MESSAGE_ELEMENT_WORDS 3u
/* XMHAB bits (octal in the symbol file: 17, 16). The kernel L03 sets 5MACT when it takes an
 * element (YMGET 130442B-130445B: LDA ,X 1; AND with a mask word; BSET ONE 170; STA ,X 1). The
 * mask's value and which bits YMSWP takes as the bank were not read. */
#define XMSG_5MACT 15u /* message unit in use */
#define XMSG_5MPCM 14u /* message is port current (the port's address is in XMPRT) */

/* ---- the message header (XM-block): XMSG-POFTABS-L03.SYMB, XM5BS to XM5BE, 21B words -------
 * The same 17 words as the basefield's swapped-in copy XMTHD..XMPRT (+134 to +154), which YMSWP
 * fills from the header of the current message XMCUR. The first 7 words (XM5HS to XM5HE, XMTHD to
 * XMCSM) go over the link exactly as they lie ("Next block is sent directly over link. Do NOT
 * split up!"). */
typedef struct XmsgMessageHeader
{
    uint16_t xmthd; /* +00 XMTHD  XNET transport header, X5THD; XMGAD for gateway software */
    uint16_t xmsta; /* +01 XMSTA  message status word (bit 17B must be set) */
    uint16_t xmdsy; /* +02 XMDSY  destination system (XMDST, the magic number, with XMDPT) */
    uint16_t xmdpt; /* +03 XMDPT  destination port/random */
    uint16_t xmssy; /* +04 XMSSY  sending system (XMSRC, with XMSPT) */
    uint16_t xmspt; /* +05 XMSPT  sending port/random */
    uint16_t xmcsm; /* +06 XMCSM  datagram checksum, or without checksum the message size (XMSIZ) */
    /* +07 XMLIX  link index (kernel to net, net to kernel); IOC: low part of XMPOM */
    uint16_t xmlix;
    uint16_t xmsiz; /* +10 XMSIZ  direct message buffer size in bytes */
    uint16_t xmdab; /* +11 XMDAB  bank of the direct data buffer */
    uint16_t xmdaw; /* +12 XMDAW  word in bank of the direct data buffer */
    uint16_t xmlen; /* +13 XMLEN  current direct message length in bytes */
    uint16_t xmscr; /* +14 XMSCR  while owned: the read/write pointer; net to kernel: status */
    uint16_t xmtim; /* +15 XMTIM  network timeout */
    uint16_t xmtpt; /* +16 XMTPT  the owner's task block */
    uint16_t xmall; /* +17 XMALL  the task that allocated it; XMSNA while being received */
    uint16_t xmprt; /* +20 XMPRT  the port for which it is current; XMSEQ datagram number */
} XmsgMessageHeader;

#define XMSG_MESSAGE_HEADER_WORDS 021u
/* XM5HL: the transport header's length in bytes, XMTHD to XMCSM (7 words) */
#define XMSG_XM5HL 016u
/* X5THD: put in XMTHD (version 2, protocol 1) */
#define XMSG_X5THD 020400u
/* XMSTA bits (octal in the symbol file), those a send modifies first (mask 5MMSM 777B) */
#define XMSG_5MRED 0u /* the whole message has been read */
#define XMSG_5MRTN 1u /* the message is being returned (non-delivery) */
#define XMSG_5MSEC 2u /* secure: return if not deliverable */
#define XMSG_5MBNC 3u /* bounce the message on the way out */
#define XMSG_5MHIP 4u /* high-priority message */
#define XMSG_5MROU 5u /* sent by the routing program */
#define XMSG_5MPRV 6u /* sent by a privileged task */
#define XMSG_5MRND 7u /* return on non-delivery (send secure, no wait) */
#define XMSG_5MWRI 8u /* the message has been written into (10B) */
#define XMSG_5MMSM 0777u
#define XMSG_5MBUF 9u  /* the data space was allocated from XMSG buffer space (11B) */
#define XMSG_5MRCV 10u /* received message, it can be forwarded (12B) */
#define XMSG_5MALL 12u /* allocated message, not released on XFREL (14B) */
#define XMSG_5MUAL 13u /* exclusive use (15B) */

_Static_assert(sizeof(XmsgBasefield) == XMSG_BASEFIELD_WORDS * 2u, "basefield is 177B words");
_Static_assert(offsetof(XmsgBasefield, xsyid) == 060u * 2u, "XSYID at +060");
_Static_assert(offsetof(XmsgBasefield, xshea) == 072u * 2u, "XSHEA at +072");
_Static_assert(offsetof(XmsgBasefield, xpfre) == 0121u * 2u, "XPFRE at +121");
_Static_assert(offsetof(XmsgBasefield, xztic) == 0176u * 2u, "XZTIC at +176");
_Static_assert(sizeof(XmsgSystemElement) == XMSG_SYSTEM_ELEMENT_WORDS * 2u, "XS5LN is 9 words");
_Static_assert(sizeof(XmsgPortElement) == XMSG_PORT_ELEMENT_WORDS * 2u, "5PLEN is 7 words");
_Static_assert(sizeof(XmsgTaskBlock) == XMSG_TASK_BLOCK_WORDS * 2u, "5TLEN is 42B words");
_Static_assert(offsetof(XmsgTaskBlock, xtcon) == 041u * 2u, "XTCON at +41");
_Static_assert(sizeof(XmsgMessageElement) == XMSG_MESSAGE_ELEMENT_WORDS * 2u, "5MLEN is 3 words");
_Static_assert(sizeof(XmsgMessageHeader) == XMSG_MESSAGE_HEADER_WORDS * 2u, "XM5LN is 21B words");
_Static_assert(offsetof(XmsgMessageHeader, xmlix) == XMSG_XM5HL, "XM5HL: XMTHD..XMCSM is 7 words");
_Static_assert(offsetof(XmsgMessageHeader, xmprt) == 020u * 2u, "XMPRT at +20");
_Static_assert(offsetof(XmsgBasefield, xmprt) - offsetof(XmsgBasefield, xmthd) ==
                   offsetof(XmsgMessageHeader, xmprt),
               "the basefield's swapped-in header XMTHD..XMPRT has the header's layout");

/* One serializer per struct: the words in SINTRAN's order, out[0] the struct's first word. */
void xmsg_basefield_words(const XmsgBasefield *b, uint16_t out[XMSG_BASEFIELD_WORDS]);
void xmsg_system_element_words(const XmsgSystemElement *s, uint16_t out[XMSG_SYSTEM_ELEMENT_WORDS]);
void xmsg_port_element_words(const XmsgPortElement *p, uint16_t out[XMSG_PORT_ELEMENT_WORDS]);
void xmsg_task_block_words(const XmsgTaskBlock *t, uint16_t out[XMSG_TASK_BLOCK_WORDS]);
void xmsg_message_element_words(const XmsgMessageElement *m,
                                uint16_t out[XMSG_MESSAGE_ELEMENT_WORDS]);
void xmsg_message_header_words(const XmsgMessageHeader *h, uint16_t out[XMSG_MESSAGE_HEADER_WORDS]);

/* The whole table area as one kernel holds it, for the address-space reader below. The tables are
 * where the basefield says (X8PRT, X8TSK, X8SIR in bank XBTBK, the heads at XSHEA); the counts are
 * X7PRT, X7TSK, X7SIR. */
typedef struct XmsgTables
{
    uint16_t base; /* the basefield's address, what XFSIN gives (lane 2: 120200B) */
    XmsgBasefield basefield;
    uint16_t heads[XMSG_XSHEA_HEADS]; /* at basefield.xshea */
    const XmsgSystemElement *systems; /* basefield.x7sir elements from x8sir, bank xbtbk */
    const XmsgPortElement *ports;     /* basefield.x7prt elements from x8prt */
    const XmsgTaskBlock *tasks;       /* basefield.x7tsk blocks from x8tsk */
    /* basefield.x7mes elements from x8mes, or NULL: then the message table's words are in none of
     * the tables, as before the message table was added. */
    const XmsgMessageElement *messages;
} XmsgTables;

/* What XFABR gives: n words of XMSG's area from address addr in bank (T bits 14-8) into out.
 * Bank 0 is the kernel's own space (basefield, heads, port and task tables), bank XBTBK the system
 * table. A word inside the area read but in none of these tables is 0: owner decision 2026-12-13,
 * such words (the kernel's code and work words around the basefield, the level-5 queue table, and
 * the message table from X8MES when `messages` is NULL) are never read by XMSG-COMMAND. A read none of whose words lies in a
 * table, or in another bank, gives 0 and *why names it; 1 when the words were given. */
int xmsg_tables_read(const XmsgTables *t, uint16_t bank, uint16_t addr, uint16_t n, uint16_t *out,
                     const char **why);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_KERNEL_TABLES_H */

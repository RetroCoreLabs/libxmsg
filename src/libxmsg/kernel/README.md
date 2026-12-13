# kernel: the XMSG kernel's tables

The tables an XMSG kernel keeps, with the fields and word layout of SINTRAN III's XMSG version L
(ND's own symbol files XMSG-POFTABS-L03.SYMB and XMSG-SYSTABS-L03.SYMB), and the readers that give
them out as 16-bit words the way a privileged program reads them with XFABR.

| File | What it does |
|---|---|
| [`xmsg_tables.h`](xmsg_tables.h), [`xmsg_tables.c`](xmsg_tables.c) | The basefield, the system element, the port element, the task block, the message table element and the message header as C structs; one serializer each; the reader of XMSG's area for XFABR. |
| [`xmsg_pool.h`](xmsg_pool.h), [`xmsg_pool.c`](xmsg_pool.c) | The message buffer pool as 16-bit words, cut first-fit into 16-word blocks with boundary tags, as XMSG L03's ZBINI, ZBGET and ZBREL do. |
| [`xmsg_chain.h`](xmsg_chain.h), [`xmsg_chain.c`](xmsg_chain.c) | The free chains of the tables (ports, tasks, messages ...): ZRALL takes the head, ZRREL puts back at the head, ZRREX in address order. |
| [`xmsg_gendef.h`](xmsg_gendef.h), [`xmsg_gendef.c`](xmsg_gendef.c) | The generation variables (table sizes) from the text of (UTILITY)XMSG-SYS-DEF-L:SYMB, ND's shipped values when missing. |

The kernel that keeps these structs as its live state is ndmonlib's (`src/support/mon_xmsg.c`).
Tests: `extras/tests/test_xmsg_tables.c`, against the blocks measured on SINTRAN III L;
`extras/tests/test_xmsg_pool.c`, the pool, the chains and the variables file. The pool, chains and
variables are not yet used by ndmonlib's kernel.

[Back to the libxmsg README](../README.md)

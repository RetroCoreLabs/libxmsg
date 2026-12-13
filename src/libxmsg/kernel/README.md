# kernel: the XMSG kernel's tables

The tables an XMSG kernel keeps, with the fields and word layout of SINTRAN III's XMSG version L
(ND's own symbol files XMSG-POFTABS-L03.SYMB and XMSG-SYSTABS-L03.SYMB), and the readers that give
them out as 16-bit words the way a privileged program reads them with XFABR.

| File | What it does |
|---|---|
| [`xmsg_tables.h`](xmsg_tables.h), [`xmsg_tables.c`](xmsg_tables.c) | The basefield, the system element, the port element and the task block as C structs; one serializer each; the reader of XMSG's area for XFABR. |

The kernel that keeps these structs as its live state is ndmonlib's (`src/support/mon_xmsg.c`).
Test: `extras/tests/test_xmsg_tables.c`, against the blocks measured on SINTRAN III L.

[Back to the libxmsg README](../README.md)

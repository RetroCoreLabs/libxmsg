# Link

The link under an XMSG node: what carries one information field to the machine at the other
end, in order and once. The node talks to it only through the table in `xmsg_link.h`, so it does
not care which kind of link it has.

| File | What it does |
|---|---|
| [`xmsg_link.h`](xmsg_link.h) | The interface: the functions a link offers the node, and the calls it makes back. |
| [`xmsg_link_lapb.h`](xmsg_link_lapb.h), [`xmsg_link_lapb.c`](xmsg_link_lapb.c) | The link over an HDLC line: LAPB and the byte framer (or whole frames for line hardware). Moved out of the node unchanged on 2026-12-19. |

| [`xmsg_link_ndeth.h`](xmsg_link_ndeth.h), [`xmsg_link_ndeth.c`](xmsg_link_ndeth.c) | The link over Ethernet: the ND link layer SINTRAN and COSMOS use there (802.3 frames, LLC SAP A8, the 11-byte ND link header, acknowledgement = sequence + 1, send window 6). A port of RetroIO's `NdLinkLayer`, tested against a captured file read between D100 and D102 (`extras/tests/test_link_ndeth.c`). The node does not use it yet: nothing builds a node on it, and no transport carries its frames. |

[Back to the repository README](../../../README.md)

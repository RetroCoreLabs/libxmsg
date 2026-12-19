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

## Open defects of the Ethernet link

Measured 2026-12-19 with `extras/tests/integration/test_nd100x_eth.c` against a private copy of
nd100x's BIGDISK0-K-100.IMG (SINTRAN K, COSMOS on the Ethernet II card, system 100) over RETH.
The test is RED until both are fixed.

1. **Our connection request is refused.** We send 0F (sequence 0, destination id 0, trailing =
   our system number); the machine answers each one with a disconnect request 60. Only when the
   machine sends its own 0F, about 4 s later, does a connection form (we confirm it with 1F).
   The link still reports UP after the first 60. Why the machine refuses our 0F is not known.
2. **Our first datagram on the machine's connection is never acknowledged.** Before the
   machine's own 0F we had sent one data frame (sequence 0, refused with 60). On the new
   connection our reply went out with sequence 1; the machine never acknowledged it and repeated
   its request 46 s later. That our numbering should start again at 0 on a connection the peer
   opens is a GUESS, NOT VALIDATED.


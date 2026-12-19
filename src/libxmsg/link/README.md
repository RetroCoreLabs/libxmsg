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

## The Ethernet link against a real SINTRAN (2026-12-19)

Measured with `extras/tests/integration/test_nd100x_eth.c` against private copies of nd100x's
BIGDISK0-K-100.IMG (SINTRAN K, COSMOS on the Ethernet II card, system 100) over RETH, every
frame read in order, and compared with RetroIO's capture
`2026-11-21-xmsg-restart-d102-over-ethernet-hub.pcap`.

- **Our connection request is right; it is refused when it comes too early.** The machine
  answers a 0F that arrives after its console line "ENNS0-COSMOS Ethernet II Option" but before
  "Network server ENNS0 started" with a disconnect request 60 (trailing 0001). The same frame
  sent after "started" is confirmed with 1F. Two runs each way. After a refusal the link asks
  once more, then waits; the machine opens a connection itself about 9.5 s after boot, and that
  one works. The link reports UP only when a connection stands (our request confirmed, the
  peer's request confirmed, or the peer sending data or acknowledgements), never after a 60.
- **A new connection counts from 0 both ways** (capture frames 124 and 126; the machine's first
  data frame on its own connection). Our frame numbered 1 there was never acknowledged.
- **No settle time on Ethernet.** After confirming our request the machine sent its 1F again
  every ~230 ms, ten times, then dropped the connection: it wants data at once (D102 sent its
  first data frame 4 ms after the 1F in the capture). The node is ready as soon as the link is UP.

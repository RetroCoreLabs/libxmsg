# Link

The link under an XMSG node: what carries one information field to the machine at the other
end, in order and once. The node talks to it only through the table in `xmsg_link.h`, so it does
not care which kind of link it has.

| File | What it does |
|---|---|
| [`xmsg_link.h`](xmsg_link.h) | The interface: the functions a link offers the node, and the calls it makes back. |
| [`xmsg_link_lapb.h`](xmsg_link_lapb.h), [`xmsg_link_lapb.c`](xmsg_link_lapb.c) | The link over an HDLC line: LAPB and the byte framer (or whole frames for line hardware). |

| [`xmsg_link_ndeth.h`](xmsg_link_ndeth.h), [`xmsg_link_ndeth.c`](xmsg_link_ndeth.c) | The link over Ethernet: the ND link layer SINTRAN and COSMOS use there (802.3 frames, LLC SAP A8, the 11-byte ND link header, acknowledgement = sequence + 1, send window 6). A port of RetroIO's `NdLinkLayer`, tested against a captured file read between D100 and D102 (`extras/tests/test_link_ndeth.c`). The node does not use it yet: nothing builds a node on it, and no transport carries its frames. |

[Back to the repository README](../../../README.md)

## How the Ethernet link behaves

Measured against a SINTRAN K machine (COSMOS on the Ethernet II card) and a captured restart
between two real machines; the tests are in `extras/tests/test_link_ndeth.c` and
`extras/tests/integration/test_nd100x_eth.c`.

- **A connection request that comes too early is refused.** Before the machine's network
  server has started it answers a request with a disconnect; the same request after the start
  is confirmed. After a refusal the link asks once more, then waits. The link reports UP only
  when a connection stands, never after a refusal.
- **A new connection counts from 0 both ways.**
- **No settle time.** The machine wants data as soon as it has confirmed a request, so the node
  is ready as soon as the link is UP.
- **The request is repeated the way SINTRAN repeats its own:** eleven sends 200 ms apart, then
  bursts 15 s apart and doubling up to 240 s, each burst with the next link id. Beyond 240 s
  SINTRAN's gap was not measured.
- **The first link id is the host's own** (`local_link_id`). How SINTRAN picks its first id is
  not known; it differs from boot to boot.

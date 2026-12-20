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

## How a SINTRAN K opens a connection on Ethernet (2026-12-19)

Measured on a private hub with a private SINTRAN K (system 100), in a capture with nobody typing
START-LINK. The K asked for system 102, which was not on the hub yet:

- each request is 14 bytes (LLC and the 11-byte link header, no data): destination link id 0,
  its own link id, its own system number. Ours has the same shape;
- each request goes out eleven times with the same link id, 141 to 362 ms apart;
- the bursts start 15, 30, 60, 120 and 240 s after each other, each with its link id one up
  (03E4 to 03E9); when our request came it confirmed with the next id again (03EA);
- the first id differed in four boots of one image (04C0, 04C6, 04BF, 03E4). Where it comes from
  is NOT known.

The link now repeats its own request the same way (`link_tick`): eleven sends 200 ms apart, bursts
15 s apart and doubling, each with the next link id. 200 ms lies inside the measured spread; the
gap after 240 s was not measured and stays at 240 s (NOT VALIDATED). Test:
`our_request_is_repeated_like_sintrans` in extras/tests/test_link_ndeth.c.

### Where the K's first link id comes from: still NOT KNOWN (2026-12-20)

- A fifth boot of the same fresh image, with its Ethernet going to a listener that never answers,
  started at 03D9 and went up by one per burst (03D9 to 03DD). Five boots, five first ids: 04C0,
  04C6, 04BF, 03E4, 03D9.
- NDInsight's note SINTRAN/XMSG/DOC/COSMOS-ETHERNET-LINK-CONTROL-FRAMES-2026-08-03.md says the
  Ethernet card's own firmware never touches this header, so the id is set on the ND-100 side, in
  the network server ENNS0. That note was read, not checked again here.
- A full read of physical memory through nd100x's debugger port, taken while the K was on its
  first to fifth burst, found the id only in the request frames in the card's memory window. No
  other word held a value from 03D9 to 03DD in a way that marks it as the counter. So the id is
  not plainly kept as one word holding the current value. How it is made is NOT KNOWN.
- Next: read ENNS0 (NDInsight Installation/Communication/Ethernet/x/linked/ENNS0-LNK.PROG, run
  through nd100-dis) for the code that fills the request frame, or stop on the write of the
  frame's id word in the card window and read the instructions before it.

- 2026-12-20, three more boots of the same fresh image (first ids 04BD, 04AE, 048F), measured
  through nd100x's debugger port:
  - nowhere in main memory, outside the card's memory window, is there a copy of the request
    header (`0B 02 0F 00`, searched byte by byte). ENNS0 does not build the header in its own
    memory; it is written into the card's memory, by ENNS0 or by the card firmware (which one is
    NOT KNOWN);
  - the card's memory held one request frame per id (04BD to 04C1, one buffer each), so the
    eleven sends of a burst go out from one buffer. That the card repeats them is NOT VALIDATED;
  - in one boot the burst after 04C2 came 300 s later, not the 480 s a doubling gives. Seen once.
- What did not work, so it is not tried again: arming write watches from the start (the machine
  stopped during boot), register watches (nd100x refuses them), and a second debugger
  connection to the same running nd100x (the first stays half-open and the second is never
  served).

Until that is read, the link keeps its own first id (the host's `local_link_id`).

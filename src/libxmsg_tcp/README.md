# libxmsg_tcp (optional)

HDLC over TCP for PC programs: listen or connect, one peer at a time, the byte stream nd100x's `--hdlc` option speaks. A separate library (`xmsg::tcp`, option `XMSG_WITH_TCP`) that the core never depends on. On Arduino, ESP-IDF and Pico builds it compiles to nothing. Tested between two library nodes; not yet against nd100x.

| File | What it does |
|---|---|
| [`xmsg_tcp.h`](xmsg_tcp.h), [`xmsg_tcp.c`](xmsg_tcp.c) | The transport. The header shows the loop to write around it. |
| [`xmsg_reth.h`](xmsg_reth.h), [`xmsg_reth.c`](xmsg_reth.c) | RETH on top of it: whole Ethernet frames over the TCP connection (a "RETH" hello each way, then a 2-byte length before each frame), the format RetroIO and nd100x's Ethernet card use. It is the transport of the ND Ethernet link (`xmsg_node_init_ndeth`). Tested with every frame of a captured D100/D102 file read, two library nodes, and a private nd100x running SINTRAN K with COSMOS on its Ethernet card (`extras/tests/integration/test_nd100x_eth.c`). |

[Back to the repository README](../../README.md)

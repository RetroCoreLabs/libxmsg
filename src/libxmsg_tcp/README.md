# libxmsg_tcp (optional)

HDLC over TCP for PC programs: listen or connect, one peer at a time, the byte stream nd100x's `--hdlc` option speaks. A separate library (`xmsg::tcp`, option `XMSG_WITH_TCP`) that the core never depends on. On Arduino, ESP-IDF and Pico builds it compiles to nothing. Tested between two library nodes; not yet against nd100x.

| File | What it does |
|---|---|
| [`xmsg_tcp.h`](xmsg_tcp.h), [`xmsg_tcp.c`](xmsg_tcp.c) | The transport. The header shows the loop to write around it. |

[Back to the repository README](../../README.md)

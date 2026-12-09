# libxmsg_tcp: HDLC over TCP for PC programs

![libxmsg_tcp: HDLC over TCP for a PC](../../assets/libxmsg_tcp-map.svg)

## Why it is here

libxmsg has no sockets, so a PC program has to bring its own transport. Several PC programs need
the same one: the RFC 1662 byte stream over TCP that nd100x's `--hdlc` option speaks (a gateway
board can offer the same stream). Rather than copy it into each program, it lives here as a
separate library that the core never depends on. On Arduino, ESP-IDF and Pico builds it compiles
to nothing.

## What it does

One `XmsgTcp` is one line: **at most one peer at a time**, either dialled out with
`xmsg_tcp_connect()` or accepted with `xmsg_tcp_listen()` and `xmsg_tcp_accept()`. It gives your
node a transport to write to and gives you the bytes that arrive. It works on Windows, Linux and
other POSIX systems. Nothing blocks except `xmsg_tcp_connect()` (name lookup and the TCP
handshake). It uses no thread: use one `XmsgTcp` from one thread.

## How you use it

Set the node's framing to `XMSG_FRAMING_ASYNC`, point the node's transport port at the
`XmsgTcp`, then run this loop (from the header):

1. when a peer appears, call `xmsg_node_link_start()`;
2. call `xmsg_tcp_recv()` and hand what it returns to `xmsg_node_feed()`;
3. when `xmsg_tcp_recv()` reports the peer gone (negative), call `xmsg_node_transport_lost()`;
4. call `xmsg_node_tick()`.

The file client's live test, `extras/tests/integration/test_nd100x_fa.c`, runs this loop against
nd100x with its own small socket helper.

## How it is used by client and server tools

The library is neutral: a **client** tool dials out (`connect`) to nd100x or a gateway; a **server**
tool listens (`listen`, `accept`) and lets the machine or gateway come to it. The node above it
does not know which.

## How it is tested

Between two library nodes over a real TCP connection, including the file server and client
(`extras/tests/test_cosmos_loop.c` runs its cases over a TCP pair as well as a memory pair).

## What is not finished

Not yet tested against nd100x. The README says the same: [Status](../../../README.md#status).

/*
 * xmsg_tcp.h - an optional HDLC-over-TCP transport for PC programs.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * libxmsg itself has no sockets: a program supplies its own transport (xmsg_ports.h). Several PC
 * programs need the same one, the RFC 1662 byte stream over TCP that nd100x's --hdlc option
 * speaks, so it lives here as a SEPARATE library (xmsg::tcp, CMake option XMSG_WITH_TCP) that the
 * core never depends on (Ronny, 2026-12-07). Linux, other POSIX systems and Windows only: on
 * Arduino, ESP-IDF and Pico builds the source file compiles to nothing.
 *
 * One XmsgTcp is one line: at most one peer at a time, dialled (xmsg_tcp_connect) or accepted
 * (xmsg_tcp_listen + xmsg_tcp_accept). The node must use XMSG_FRAMING_ASYNC.
 *
 * Typical loop:
 *   - when a peer appears, call xmsg_node_link_start();
 *   - call xmsg_tcp_recv() and hand what it returns to xmsg_node_feed();
 *   - when xmsg_tcp_recv() reports the peer gone (negative), call xmsg_node_transport_lost();
 *   - call xmsg_node_tick().
 *
 * Nothing blocks except xmsg_tcp_connect() (name lookup and the TCP handshake). Threads: none;
 * use one XmsgTcp from one thread.
 */
#ifndef XMSG_TCP_H
#define XMSG_TCP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libxmsg/xmsg_errors.h"
#include "libxmsg/xmsg_ports.h"

#ifdef __cplusplus
extern "C"
{
#endif

/** One TCP line. Set up with xmsg_tcp_init(); the fields are private. */
typedef struct XmsgTcp
{
    intptr_t listener; /**< listening socket, or -1 */
    intptr_t peer;     /**< connected socket, or -1 */
    bool started;      /**< Windows: WSAStartup done, to be undone by xmsg_tcp_close() */
} XmsgTcp;

/** @brief No sockets open. Call before anything else. */
void xmsg_tcp_init(XmsgTcp *t);

/**
 * @brief Dial a listening peer, for example nd100x --hdlc=1:1362. Blocks until the connection
 *        is made or refused.
 * @param t    Line.
 * @param host Name or address.
 * @param port TCP port, 1..65535.
 * @return XMSG_OK; XMSG_EINVAL; XMSG_ESTATE when a peer is already connected; XMSG_EIO when no
 *         connection could be made.
 */
int xmsg_tcp_connect(XmsgTcp *t, const char *host, uint16_t port);

/**
 * @brief Listen for a peer.
 * @param t       Line.
 * @param address IPv4 address to listen on; NULL means 127.0.0.1 (this machine only). Pass
 *                "0.0.0.0" to accept from other machines.
 * @param port    TCP port; 0 lets the system pick one (read it with xmsg_tcp_listen_port()).
 * @return XMSG_OK; XMSG_EINVAL; XMSG_ESTATE when already listening; XMSG_EIO when the port
 *         cannot be opened (for example already in use).
 */
int xmsg_tcp_listen(XmsgTcp *t, const char *address, uint16_t port);

/** @brief The port being listened on, or 0 when not listening. */
uint16_t xmsg_tcp_listen_port(const XmsgTcp *t);

/**
 * @brief Take a waiting connection. While a peer is connected, further callers are left waiting.
 * @return 1 when a peer has just been accepted; 0 when there is none; XMSG_ESTATE when not
 *         listening; XMSG_EIO on a socket failure.
 */
int xmsg_tcp_accept(XmsgTcp *t);

/** @brief Whether a peer is connected. */
bool xmsg_tcp_connected(const XmsgTcp *t);

/**
 * @brief Read what has arrived, without waiting.
 * @return The number of bytes; 0 when nothing waits; XMSG_ESTATE with no peer; XMSG_EINVAL;
 *         XMSG_EIO when the peer closed or the connection failed (it is then dropped).
 */
int xmsg_tcp_recv(XmsgTcp *t, uint8_t *buffer, size_t capacity);

/**
 * @brief The transport table for XmsgPorts. Its write never blocks: it returns the bytes taken,
 *        0 when the socket is full, and a negative value with no peer. `t` must outlive the node.
 */
XmsgTransportPort xmsg_tcp_port(XmsgTcp *t);

/** @brief Drop the peer, keep listening. */
void xmsg_tcp_disconnect(XmsgTcp *t);

/** @brief Close the peer and the listener. */
void xmsg_tcp_close(XmsgTcp *t);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_TCP_H */

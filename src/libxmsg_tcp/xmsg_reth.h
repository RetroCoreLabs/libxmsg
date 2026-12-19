/*
 * xmsg_reth.h - RETH: whole Ethernet frames over one TCP connection, for the ND Ethernet link.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * RETH ("RetroCore ETHernet bridge") is the emulators' way of joining two Ethernet cards over TCP;
 * real ND hardware has nothing like it. Wire format, read in RetroIO's TcpEthernetBackend.cs and
 * nd100x's tools/reth-tap/reth-tap.c (2026-12-19):
 *   - each end first sends five bytes, "RETH" and a version byte (1), and checks the four magic
 *     bytes the other end sent (RetroIO does not check the version byte; nor does this code);
 *   - then every frame is a 2-byte big-endian length, 1..2048, followed by the frame (destination
 *     MAC onward, no FCS);
 *   - a length of 0 or over 2048 drops the connection (RetroIO: a bad length would put the reader
 *     out of step, so it gives up rather than guess where the next frame starts).
 * A reader must not expect one frame per read: the peer may write the length on its own.
 *
 * RetroServer's Ethernet hub (RetroIO RetroIO.Protocols.Xmsg.Hub, HubServer.cs and Member.cs, read
 * 2026-12-19) speaks the same format to a machine, with one difference: its hello always carries
 * version 2 ("a hub"), whatever the member sent. A member that says 1 ("a machine", as this code
 * does) gets plain frames; only on a hub-to-hub link (version 2 both ways) does each frame carry
 * a TTL byte and a 4-byte origin id in front. This reader ignores the version byte, so it joins a
 * hub as a machine unchanged: a file read through a private RetroServer hub, with a private
 * nd100x on the same hub, came back byte for byte (2026-12-19).
 *
 * Use it under the ND Ethernet link (libxmsg/link/xmsg_link_ndeth.h) through
 * xmsg_node_init_ndeth(): xmsg_reth_transport() is the link's NdEthTransport, and each frame
 * xmsg_reth_poll() delivers goes to xmsg_node_feed_frame(). Same platforms and threading rule
 * as xmsg_tcp.h. Nothing blocks.
 */
#ifndef XMSG_RETH_H
#define XMSG_RETH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libxmsg/link/xmsg_link_ndeth.h"
#include "libxmsg_tcp/xmsg_tcp.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* clang-format off */
#define XMSG_RETH_HELLO_LEN 5u    /**< "RETH" and the version byte */
#define XMSG_RETH_VERSION   1u    /**< the version byte both RetroIO and nd100x send */
#define XMSG_RETH_MAX_FRAME 2048u /**< largest frame either side accepts */
#define XMSG_RETH_OUT_SIZE  32768u /**< bytes waiting to be sent before the peer counts as stuck */
/* clang-format on */

/** The receiving half: turns the byte stream back into frames. Pure; no sockets. */
typedef struct XmsgRethReader
{
    uint8_t hello[XMSG_RETH_HELLO_LEN];
    size_t hello_have; /**< bytes of the peer's hello so far; XMSG_RETH_HELLO_LEN when checked */
    uint8_t prefix[2];
    size_t prefix_have;
    size_t frame_len; /**< length of the frame being read, from its prefix */
    size_t frame_have;
    uint8_t frame[XMSG_RETH_MAX_FRAME];
    bool failed; /**< bad magic or bad length: the stream can not be read any further */
} XmsgRethReader;

/** Called with each whole frame. */
typedef void (*XmsgRethFrameFn)(void *ctx, const uint8_t *frame, size_t len);

/** @brief Expect the peer's hello first. */
void xmsg_reth_reader_init(XmsgRethReader *r);

/**
 * @brief Take received bytes; call `on_frame` for each frame they complete.
 * @return XMSG_OK; XMSG_EPROTO when the magic or a length is wrong (and on every later call);
 *         XMSG_EINVAL.
 */
int xmsg_reth_reader_feed(XmsgRethReader *r, const uint8_t *bytes, size_t len,
                          XmsgRethFrameFn on_frame, void *ctx);

/** @brief Whether the peer's hello has come and was right. */
bool xmsg_reth_reader_greeted(const XmsgRethReader *r);

/** One RETH connection on a connected XmsgTcp. Large (about 35 KiB): keep it static. */
typedef struct XmsgReth
{
    XmsgTcp *tcp;
    XmsgRethReader reader;
    uint8_t out[XMSG_RETH_OUT_SIZE];
    size_t out_len;
} XmsgReth;

/**
 * @brief Start on a connection that has just been made (xmsg_tcp_connect or xmsg_tcp_accept):
 *        queues our hello and expects the peer's.
 * @return XMSG_OK; XMSG_EINVAL; XMSG_ESTATE when `tcp` has no peer.
 */
int xmsg_reth_start(XmsgReth *r, XmsgTcp *tcp);

/**
 * @brief Queue one frame: its length, then the frame. It goes out on the next xmsg_reth_poll()
 *        (and is tried at once).
 * @return The frame length; XMSG_EINVAL for a length of 0 or over XMSG_RETH_MAX_FRAME;
 *         XMSG_ESTATE with no peer; XMSG_EIO when the peer has stopped taking bytes and
 *         XMSG_RETH_OUT_SIZE are waiting.
 */
int xmsg_reth_send(XmsgReth *r, const uint8_t *frame, size_t len);

/**
 * @brief Send what waits, read what has come, and call `on_frame` for each whole frame.
 * @return XMSG_OK; XMSG_EIO when the peer closed, the connection failed or the peer sent
 *         something that is not RETH (the connection is then dropped).
 */
int xmsg_reth_poll(XmsgReth *r, XmsgRethFrameFn on_frame, void *ctx);

/** @brief The transport for xmsg_node_init_ndeth(): its send_frame is xmsg_reth_send(). */
NdEthTransport xmsg_reth_transport(XmsgReth *r);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_RETH_H */

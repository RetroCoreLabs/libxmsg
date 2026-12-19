/*
 * xmsg_link.h - the link under an XMSG node: what the node needs from whatever carries its
 * information fields to the machine at the other end.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The node (xmsg_node.c) builds datagrams, numbers them, acknowledges them and runs the sessions.
 * Below it is a LINK: something that carries one information field (the SINTRAN header onward)
 * to the peer, in order and once, and hands the peer's information fields up the same way. On an
 * HDLC line that is LAPB with its byte framer (xmsg_link_lapb.h). On Ethernet it will be the ND
 * link layer that SINTRAN and COSMOS use there (xmsg_link_ndeth.h, a port of RetroIO
 * NdLinkLayer.cs; design: nd-lang docs/xmsg-link-interface-2026-12-19.md). The node
 * talks to the link only through the table below, so it does not care which link it has, and a
 * frame tap for capture files (XmsgFrameTap below) sits in the link without the node knowing.
 *
 * The table was read off what the node asked LAPB for before the link existed (37 direct LAPB
 * calls in xmsg_node.c, 2026-12-17): start, stop, the carrier lost, the state, the free window
 * slots, reserve / commit / cancel of one information field written straight into the link's own
 * buffer (no copy), the peer's node number, received bytes or frames, the timers, and pushing
 * frames out to the transport.
 *
 * Same rules as the rest of the library: no heap, no threads, nothing blocks. Every function is
 * called from the thread that calls xmsg_node_tick().
 */
#ifndef XMSG_LINK_H
#define XMSG_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief What the link tells the node. The node fills it in when it sets the link up.
 *
 * The order of the calls for one received frame is fixed, and the node depends on it:
 * frame_seen, then any number of info and state calls (made while the link takes the frame in),
 * then frame_done.
 */
typedef struct XmsgLinkUp
{
    void *ctx;
    /** A frame arrived (any kind, before the link looks at it): the settle clock restarts. */
    void (*frame_seen)(void *ctx, uint32_t now_ms);
    /** One information field from the peer, in order, delivered once. The buffer is the link's;
     *  copy what must be kept. */
    void (*info)(void *ctx, const uint8_t *info, size_t len);
    /** The link changed state. `state` is the link's own state number (for the LAPB link a
     *  LapbState), `up` is whether information fields can be carried. */
    void (*state)(void *ctx, int state, bool up, const char *reason);
    /** The frame given with frame_seen has been taken in: the node may send now. */
    void (*frame_done)(void *ctx, uint32_t now_ms);
} XmsgLinkUp;

/**
 * An observer at the link's lower edge, where whole frames pass (design: nd-lang
 * docs/xmsg-link-interface-2026-12-19.md, section 3.3). NULL by default; the link calls it with
 * every frame it sends (`outgoing` 1, just before the frame goes to the transport) and every frame
 * it receives (`outgoing` 0, as it came, before anything is done with it). What a "frame" is:
 *   - the ND Ethernet link: the whole Ethernet frame, destination MAC onward, no FCS;
 *   - the LAPB link: address, control and information, without flags, escapes or FCS (the form
 *     Wireshark's LAPB dissector reads; checked in its packet-lapb.c, 2026-12-19). Received frames
 *     with a bad FCS never reach the tap.
 * The tap must not call back into the link or the node. xmsg::pcap (libxmsg_pcap/xmsg_pcap.h)
 * turns it into a capture file.
 */
typedef struct XmsgFrameTap
{
    void *ctx;
    void (*frame)(void *ctx, int outgoing, const uint8_t *frame, size_t len, uint32_t now_ms);
} XmsgFrameTap;

/** @brief The functions of one kind of link. Every pointer is set; `self` is the link's state. */
typedef struct XmsgLinkOps
{
    /** Bring the link up (LAPB: SABM). XMSG_OK or an error from the link. */
    int (*start)(void *self, uint32_t now_ms);
    /** Take the link down politely (LAPB: DISC). */
    int (*stop)(void *self, uint32_t now_ms);
    /** The transport is gone: drop everything, down without sending, framers reset. */
    void (*carrier_lost)(void *self);
    /** The link's own state number (see XmsgLinkUp.state). */
    int (*state)(const void *self);
    /** A name for a state number, for logs. */
    const char *(*state_name)(int state);
    /** Information fields that can be committed now (send window room). */
    int (*free_slots)(const void *self);
    /** A buffer for one information field inside the link; XMSG_OK, or an error when there is
     *  no room. Exactly one of commit or cancel follows. */
    int (*reserve)(void *self, uint8_t **info, size_t *cap);
    /** Send the reserved field, `len` bytes of it. */
    int (*commit)(void *self, size_t len, uint32_t now_ms);
    /** Give the reserved buffer back unsent. */
    void (*cancel)(void *self);
    /** The peer's node number once the link has learned it; -1 before. */
    int32_t (*peer_node)(const void *self);
    /** Received bytes from a byte-stream transport. XMSG_ESTATE when this link takes frames. */
    int (*rx_bytes)(void *self, const uint8_t *bytes, size_t len, uint32_t now_ms);
    /** One received whole frame from a frame transport. XMSG_ESTATE when this link takes bytes,
     *  XMSG_EPROTO when its check fails. */
    int (*rx_frame)(void *self, const uint8_t *frame, size_t len, uint32_t now_ms);
    /** Timers (retransmission, keep-alive). */
    int (*tick)(void *self, uint32_t now_ms);
    /** Hand waiting frames to the transport as far as it takes them. 0, or negative when the
     *  transport reported itself gone (the node then treats the carrier as lost). */
    int (*push)(void *self, uint32_t now_ms);
    /** Show every frame to `tap` from now on (copied); NULL, or a tap with no function, stops it. */
    void (*set_tap)(void *self, const XmsgFrameTap *tap);
} XmsgLinkOps;

/** @brief One link: its functions and its state. */
typedef struct XmsgLink
{
    const XmsgLinkOps *ops;
    void *self;
} XmsgLink;

#ifdef __cplusplus
}
#endif

#endif /* XMSG_LINK_H */

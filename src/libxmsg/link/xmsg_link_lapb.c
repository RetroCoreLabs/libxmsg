/*
 * xmsg_link_lapb.c - the XMSG link over an HDLC line: LAPB and the byte framer
 * (xmsg_link_lapb.h).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Moved out of xmsg_node.c on 2026-12-19 without a change in what it does: the receive path
 * (xmsg_node_feed / xmsg_node_feed_frame / node_rx_frame), the transmit path (drain_transport)
 * and the LAPB calls the node made directly. The node's order of events for a received frame is
 * kept through XmsgLinkUp: frame_seen (settle clock), the LAPB frame (its info and state
 * callbacks), frame_done (the node's pump).
 */
#include "libxmsg/link/xmsg_link_lapb.h"

#include <string.h>

#include "libhdlc/hdlc.h"
#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg_errors.h"

/* ------------------------------------------------------------------------------------------ */
/* LAPB's callbacks, passed up                                                                 */
/* ------------------------------------------------------------------------------------------ */

static void on_lapb_info(void *ctx, const uint8_t *info, size_t len)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)ctx;
    l->up.info(l->up.ctx, info, len);
}

static void on_lapb_state(void *ctx, LapbState state, bool up, const char *reason)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)ctx;
    l->up.state(l->up.ctx, (int)state, up, reason);
}

/* ------------------------------------------------------------------------------------------ */
/* The table                                                                                   */
/* ------------------------------------------------------------------------------------------ */

static int link_start(void *self, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    return lapb_connect(l->lapb, now_ms);
}

static int link_stop(void *self, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    return lapb_disconnect(l->lapb, now_ms);
}

static void link_carrier_lost(void *self)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    lapb_force_down(l->lapb);
    byte_frame_rx_reset(&l->rx);
    byte_frame_tx_init(&l->tx, l->accm, true);
    l->tx_len = 0;
    l->tx_sent = 0;
    l->tx_frame_open = false;
}

static int link_state(const void *self)
{
    const XmsgLinkLapb *l = (const XmsgLinkLapb *)self;
    return (int)lapb_state(l->lapb);
}

static const char *link_state_name(int state)
{
    return lapb_state_name((LapbState)state);
}

static int link_free_slots(const void *self)
{
    const XmsgLinkLapb *l = (const XmsgLinkLapb *)self;
    return lapb_tx_free_slots(l->lapb);
}

static int link_reserve(void *self, uint8_t **info, size_t *cap)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    return lapb_tx_reserve(l->lapb, info, cap);
}

static int link_commit(void *self, size_t len, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    return lapb_tx_commit(l->lapb, len, now_ms);
}

static void link_cancel(void *self)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    lapb_tx_cancel(l->lapb);
}

static int32_t link_peer_node(const void *self)
{
    const XmsgLinkLapb *l = (const XmsgLinkLapb *)self;
    return lapb_peer_node(l->lapb);
}

/* Show one frame to the tap, if there is one. Frames here have no flags, escapes or FCS. */
static void tap_frame(const XmsgLinkLapb *l, int outgoing, const uint8_t *frame, size_t len,
                      uint32_t now_ms)
{
    if (l->tap.frame != NULL)
    {
        l->tap.frame(l->tap.ctx, outgoing, frame, len, now_ms);
    }
}

/* One received LAPB frame: the node hears of it first (settle clock), then LAPB takes it. */
static void rx_one_frame(XmsgLinkLapb *l, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    tap_frame(l, 0, frame, len, now_ms);
    l->up.frame_seen(l->up.ctx, now_ms);
    (void)lapb_rx_frame(l->lapb, frame, len, now_ms);
}

static int link_rx_bytes(void *self, const uint8_t *bytes, size_t len, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    size_t off = 0;
    if (l->framing != XMSG_FRAMING_ASYNC)
    {
        return XMSG_ESTATE;
    }
    while (off < len)
    {
        size_t used = 0;
        byte_frame_rx_status st = byte_frame_rx_feed(&l->rx, bytes + off, len - off, &used);
        off += used;
        if (st == BYTE_FRAME_RX_FRAME)
        {
            size_t fl;
            const uint8_t *f = byte_frame_rx_frame(&l->rx, &fl);
            rx_one_frame(l, f, fl, now_ms);
            l->up.frame_done(l->up.ctx, now_ms);
        }
        else if (st != BYTE_FRAME_RX_NEED_MORE)
        {
            XMSG_LOG(XMSG_LOG_HDLC, XMSG_LOG_DEBUG, "framing status %d", (int)st);
        }
    }
    return XMSG_OK;
}

static int link_rx_frame(void *self, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    if (l->framing != XMSG_FRAMING_RAW)
    {
        return XMSG_ESTATE;
    }
    if (!l->transport_adds_fcs)
    {
        if (!hdlc_fcs_is_good(frame, len))
        {
            l->rx.stats.fcs_errors++;
            return XMSG_EPROTO;
        }
        len -= HDLC_FCS_SIZE;
    }
    rx_one_frame(l, frame, len, now_ms);
    return XMSG_OK;
}

static int link_tick(void *self, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    return lapb_tick(l->lapb, now_ms);
}

/* Push encoded bytes to the transport; keep what it did not take. */
static int link_push(void *self, uint32_t now_ms)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    for (;;)
    {
        if (l->tx_sent < l->tx_len)
        {
            int w = l->transport.write(l->transport.ctx, l->tx_scratch + l->tx_sent,
                                       l->tx_len - l->tx_sent);
            if (w < 0)
            {
                XMSG_LOG(XMSG_LOG_NODE, XMSG_LOG_ERROR, "transport write failed (%d); link lost",
                         w);
                return w;
            }
            l->tx_sent += (size_t)w;
            if (l->tx_sent < l->tx_len)
            {
                return 0; /* the transport is full; tick retries */
            }
        }
        /* Scratch is empty: more of the current frame, or the next frame. */
        l->tx_len = 0;
        l->tx_sent = 0;
        if (l->framing == XMSG_FRAMING_ASYNC)
        {
            if (!l->tx_frame_open)
            {
                int fl = lapb_pull_tx(l->lapb, l->tx_frame, sizeof l->tx_frame);
                if (fl <= 0)
                {
                    return 0;
                }
                tap_frame(l, 1, l->tx_frame, (size_t)fl, now_ms);
                byte_frame_tx_begin(&l->tx, l->tx_frame, (size_t)fl);
                l->tx_frame_open = true;
            }
            l->tx_len = byte_frame_tx_produce(&l->tx, l->tx_scratch, sizeof l->tx_scratch);
            if (byte_frame_tx_done(&l->tx))
            {
                l->tx_frame_open = false;
            }
            if (l->tx_len == 0)
            {
                return 0;
            }
        }
        else
        {
            int fl = lapb_pull_tx(l->lapb, l->tx_frame, sizeof l->tx_frame);
            if (fl <= 0)
            {
                return 0;
            }
            tap_frame(l, 1, l->tx_frame, (size_t)fl, now_ms);
            memcpy(l->tx_scratch, l->tx_frame, (size_t)fl);
            l->tx_len = (size_t)fl;
            if (!l->transport_adds_fcs)
            {
                hdlc_fcs_append(l->tx_scratch + fl, hdlc_fcs_compute(l->tx_scratch, (size_t)fl));
                l->tx_len += HDLC_FCS_SIZE;
            }
        }
    }
}

static void link_set_tap(void *self, const XmsgFrameTap *tap)
{
    XmsgLinkLapb *l = (XmsgLinkLapb *)self;
    if (tap != NULL)
    {
        l->tap = *tap;
    }
    else
    {
        memset(&l->tap, 0, sizeof l->tap);
    }
}

static const XmsgLinkOps s_lapb_ops = {
    .start = link_start,
    .stop = link_stop,
    .carrier_lost = link_carrier_lost,
    .state = link_state,
    .state_name = link_state_name,
    .free_slots = link_free_slots,
    .reserve = link_reserve,
    .commit = link_commit,
    .cancel = link_cancel,
    .peer_node = link_peer_node,
    .rx_bytes = link_rx_bytes,
    .rx_frame = link_rx_frame,
    .tick = link_tick,
    .push = link_push,
    .set_tap = link_set_tap,
};

/* ------------------------------------------------------------------------------------------ */
/* Set-up                                                                                      */
/* ------------------------------------------------------------------------------------------ */

int xmsg_link_lapb_init(XmsgLinkLapb *l, LapbLink *lapb, const LapbConfig *lapb_cfg,
                        XmsgFraming framing, bool transport_adds_fcs, uint32_t accm,
                        const XmsgTransportPort *transport, const XmsgLinkUp *up, XmsgLink *out)
{
    if (l == NULL || lapb == NULL || lapb_cfg == NULL || transport == NULL ||
        transport->write == NULL || up == NULL || up->frame_seen == NULL || up->info == NULL ||
        up->state == NULL || up->frame_done == NULL || out == NULL)
    {
        return XMSG_EINVAL;
    }
    memset(l, 0, sizeof *l);
    l->lapb = lapb;
    l->transport = *transport;
    l->up = *up;
    l->framing = framing;
    l->transport_adds_fcs = transport_adds_fcs;
    l->accm = accm;
    if (byte_frame_rx_init(&l->rx, l->rx_buf, sizeof l->rx_buf, true) != 0)
    {
        return XMSG_EINVAL;
    }
    byte_frame_tx_init(&l->tx, l->accm, true);
    if (lapb_init(l->lapb, lapb_cfg, l, on_lapb_info, on_lapb_state) != XMSG_OK)
    {
        return XMSG_EINVAL;
    }
    out->ops = &s_lapb_ops;
    out->self = l;
    return XMSG_OK;
}

const byte_frame_rx_stats *xmsg_link_lapb_rx_stats(const XmsgLinkLapb *l)
{
    return &l->rx.stats;
}

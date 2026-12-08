/*
 * fa_server_xmsg.c - the COSMOS file server on a libxmsg node. See fa_server_xmsg.h.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include "libcosmos/fa/fa_server_xmsg.h"

#include <string.h>

#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg_errors.h"
#include "libxmsg/xmsg_time.h"

#define DEFAULT_ACK_TIMEOUT_MS 5000u

static FaServerXmsgPort *port_of(XmsgSession *s)
{
    return (FaServerXmsgPort *)s;
}

static void update_wants_tx(FaServerXmsgPort *p)
{
    p->base.wants_tx = (p->q_count != 0u && !p->inflight);
}

static void port_clear(FaServerXmsgPort *p)
{
    FaServerXmsg *owner = p->owner;

    memset(p, 0, sizeof *p);
    p->owner = owner;
}

/* The conversation is over (its close was delivered) or cannot go on: free the port. */
static void port_detach(FaServerXmsgPort *p)
{
    if (p->base.attached)
    {
        (void)xmsg_node_detach(p->owner->node, &p->base);
    }
    port_clear(p);
}

/* The port carrying a seat's conversation now: attached (or about to be, for the letter being
 * taken) and not closing. A closing port belongs to a conversation that has ended; its seat may
 * already be someone else's. */
static FaServerXmsgPort *live_port(FaServerXmsg *x, unsigned seat)
{
    unsigned i;

    for (i = 0; i < x->port_count; i++)
    {
        FaServerXmsgPort *p = &x->ports[i];
        if (p->base.attached && !p->closing && p->seat == seat)
        {
            return p;
        }
    }
    return NULL;
}

/* Which request of the seat a frame answers. A data message is only good while the seat is
 * still on that request: its bytes are read from the seat's block when it is sent. */
static void stamp_request(const FaServerSeat *st, FaServerXmsgItem *it)
{
    it->for_op = st->op;
    it->for_seq = st->seq;
    it->for_counter = st->req_counter;
}

static bool still_current(const FaServerSeat *st, const FaServerXmsgItem *it)
{
    return st->used && st->op == it->for_op && st->seq == it->for_seq &&
           st->req_counter == it->for_counter;
}

/* fa_server's `deliver`: queue the message on the seat's port. */
static void deliver(void *ctx, uint32_t carrier_ref, unsigned seat, const uint8_t *body, size_t len)
{
    FaServerXmsg *x = (FaServerXmsg *)ctx;
    FaServerXmsgPort *p;
    FaServerXmsgItem *it;

    (void)carrier_ref;
    p = live_port(x, seat);
    if (p == NULL && x->taking != NULL)
    {
        /* The confirm of the letter being taken: its port is attached after the server has
         * chosen the seat. */
        p = x->taking;
        p->seat = seat;
        x->taking_used = true;
    }
    if (p == NULL)
    {
        x->stats.no_port++;
        return;
    }
    if (p->q_count >= FA_SERVER_XMSG_QUEUE)
    {
        x->stats.queue_full++;
        XMSG_LOG(XMSG_LOG_COSMOS, XMSG_LOG_ERROR, "fa server seat %u: send queue full, frame lost",
                 seat);
        return;
    }
    it = &p->queue[(p->q_head + p->q_count) % FA_SERVER_XMSG_QUEUE];
    memset(it, 0, sizeof *it);
    it->len = (uint16_t)len;
    if (len == FA_DATA_MESSAGE_SIZE)
    {
        /* A data message: keep the envelope, take the bytes from the block when sending. Which
         * half it is shows in the counter's bit 7 (clear on the first; fa_envelope.h). */
        memcpy(it->body, body, FA_ENVELOPE_SIZE);
        it->half = ((body[4] & 0x80u) == 0u) ? 1u : 2u;
        stamp_request(&x->server.cfg.seats[seat], it);
    }
    else if (len <= sizeof it->body)
    {
        memcpy(it->body, body, len);
    }
    else
    {
        x->stats.queue_full++;
        return;
    }
    if (len >= 2u && body[0] == (uint8_t)(FA_TYPE_CLOSE >> 8u) &&
        body[1] == (uint8_t)(FA_TYPE_CLOSE & 0xFFu))
    {
        p->closing = true;
    }
    p->q_count++;
    update_wants_tx(p);
}

static void drop_head(FaServerXmsgPort *p)
{
    p->q_head = (uint8_t)((p->q_head + 1u) % FA_SERVER_XMSG_QUEUE);
    p->q_count--;
}

static int send_head(FaServerXmsgPort *p, uint32_t now_ms)
{
    FaServerXmsg *x = p->owner;
    const FaServerXmsgItem *it = &p->queue[p->q_head];
    XmsgSubhdr sub;
    uint8_t *body;
    size_t cap;
    uint16_t flags1;
    int rc;

    rc = xmsg_node_send_begin(x->node, &body, &cap);
    if (rc != XMSG_OK)
    {
        return rc;
    }
    if (cap < it->len)
    {
        xmsg_node_send_cancel(x->node);
        return XMSG_EINVAL;
    }
    if (it->half != 0u)
    {
        const uint8_t *block = x->server.cfg.seats[p->seat].block;
        memcpy(body, it->body, FA_ENVELOPE_SIZE);
        memcpy(body + FA_ENVELOPE_SIZE, block + (size_t)(it->half - 1u) * FA_DATA_BYTES,
               FA_DATA_BYTES);
    }
    else
    {
        memcpy(body, it->body, it->len);
    }
    memset(&sub, 0, sizeof sub);
    sub.frame_flags = FA_SERVER_XMSG_FRAME_FLAGS;
    sub.role = FA_SERVER_XMSG_ROLE;
    sub.dst_system = p->base.peer_system;
    sub.dst_port = p->base.peer_port;
    sub.src_port = p->base.local_port;
    sub.xmcsm = it->len;
    rc = xmsg_node_send_commit(x->node, p->base.peer_node, &sub, it->len, now_ms, &flags1);
    if (rc != XMSG_OK)
    {
        xmsg_node_send_cancel(x->node);
        return rc;
    }
    p->inflight = true;
    p->inflight_flags1 = flags1;
    p->inflight_since_ms = now_ms;
    x->stats.frames_out++;
    return XMSG_OK;
}

/* The head frame went through: take it off, and end the conversation after the close. */
static void pop_head(FaServerXmsgPort *p)
{
    drop_head(p);
    p->inflight = false;
    p->xense_tries = 0;
    if (p->closing && p->q_count == 0u)
    {
        port_detach(p);
        return;
    }
    update_wants_tx(p);
}

/* ------------------------------------------------------------------------------------------- */
/* Session operations                                                                           */
/* ------------------------------------------------------------------------------------------- */

static void port_on_datagram(XmsgSession *s, const XmsgDatagram *dg, uint32_t now_ms)
{
    FaServerXmsgPort *p = port_of(s);
    FaServerXmsg *x = p->owner;

    (void)now_ms;
    if (dg->repeat)
    {
        /* The node acknowledged it again; the message itself was handled when it first came. */
        x->stats.repeats_in++;
        return;
    }
    if (p->closing)
    {
        return; /* the conversation has ended; its seat may already be another's */
    }
    fa_server_message(&x->server, dg->body, dg->body_len);
}

static int port_poll_tx(XmsgSession *s, uint32_t now_ms)
{
    FaServerXmsgPort *p = port_of(s);
    FaServerXmsg *x = p->owner;
    int rc;

    /* A data message for a request the seat has moved past: the client only asks again once it
     * has both halves of the block, so this copy (an answer repeated for a repeated request)
     * is not needed, and the block now holds other bytes. */
    while (!p->inflight && p->q_count != 0u && p->queue[p->q_head].half != 0u &&
           !still_current(&x->server.cfg.seats[p->seat], &p->queue[p->q_head]))
    {
        x->stats.stale_dropped++;
        drop_head(p);
    }
    if (p->inflight || p->q_count == 0u)
    {
        update_wants_tx(p);
        return 0;
    }
    rc = send_head(p, now_ms);
    if (rc != XMSG_OK)
    {
        return 0; /* window full or link settling: the next poll */
    }
    update_wants_tx(p);
    return 1;
}

static void port_tick(XmsgSession *s, uint32_t now_ms)
{
    FaServerXmsgPort *p = port_of(s);
    FaServerXmsg *x = p->owner;

    if (p->inflight && xmsg_elapsed_ms(now_ms, p->inflight_since_ms) >= x->ack_timeout_ms)
    {
        XMSG_LOG(XMSG_LOG_COSMOS, XMSG_LOG_WARN,
                 "fa server seat %u: frame 0x%04X not acknowledged, sent again", p->seat,
                 p->inflight_flags1);
        x->stats.resends++;
        p->inflight = false;
        update_wants_tx(p);
    }
}

static void port_on_delivered(XmsgSession *s, uint16_t flags1)
{
    FaServerXmsgPort *p = port_of(s);

    if (p->inflight && flags1 == p->inflight_flags1)
    {
        pop_head(p);
    }
}

static void port_on_error(XmsgSession *s, int16_t code, uint16_t flags1)
{
    FaServerXmsgPort *p = port_of(s);
    FaServerXmsg *x = p->owner;

    if (!p->inflight || flags1 != p->inflight_flags1)
    {
        return;
    }
    if (code == XMSG_XE_XENSE && p->xense_tries < FA_SERVER_XMSG_XENSE_TRIES)
    {
        p->xense_tries++;
        x->stats.resends++;
        p->inflight = false;
        update_wants_tx(p);
        return;
    }
    XMSG_LOG(XMSG_LOG_COSMOS, XMSG_LOG_ERROR, "fa server seat %u: frame 0x%04X refused, error %d",
             p->seat, flags1, (int)code);
    x->stats.given_up++;
    pop_head(p);
}

static void port_on_peer_restart(XmsgSession *s)
{
    FaServerXmsgPort *p = port_of(s);

    if (p->inflight)
    {
        p->owner->stats.resends++;
        p->inflight = false;
        update_wants_tx(p);
    }
}

static const XmsgSessionOps s_port_ops = {
    port_on_datagram,  port_poll_tx,  port_tick,
    port_on_delivered, port_on_error, port_on_peer_restart,
};

/* ------------------------------------------------------------------------------------------- */
/* The interface                                                                                */
/* ------------------------------------------------------------------------------------------- */

int fa_server_xmsg_init(FaServerXmsg *x, XmsgNode *node, const FaServerXmsgConfig *cfg)
{
    FaServerConfig sc;
    unsigned i;

    if (x == NULL || node == NULL || cfg == NULL || cfg->ports == NULL || cfg->port_count == 0u)
    {
        return XMSG_EINVAL;
    }
    memset(x, 0, sizeof *x);
    sc = cfg->server;
    sc.deliver = deliver;
    sc.deliver_ctx = x;
    if (!fa_server_init(&x->server, &sc))
    {
        return XMSG_EINVAL;
    }
    x->node = node;
    x->ports = cfg->ports;
    x->port_count = cfg->port_count;
    x->ack_timeout_ms = (cfg->ack_timeout_ms != 0u) ? cfg->ack_timeout_ms : DEFAULT_ACK_TIMEOUT_MS;
    for (i = 0; i < x->port_count; i++)
    {
        memset(&x->ports[i], 0, sizeof x->ports[i]);
        x->ports[i].owner = x;
    }
    return XMSG_OK;
}

int fa_server_xmsg_offer(FaServerXmsg *x, const XmsgDatagram *dg, uint32_t now_ms)
{
    FaServerXmsgPort *p = NULL;
    uint32_t ref;
    unsigned i;
    int seat;
    int rc;

    (void)now_ms;
    if (x == NULL || dg == NULL || !fa_server_is_letter(dg->body, dg->body_len))
    {
        return 0;
    }
    if (dg->repeat)
    {
        x->stats.repeats_in++;
        return 1;
    }
    for (i = 0; i < x->port_count; i++)
    {
        if (!x->ports[i].base.attached)
        {
            p = &x->ports[i];
            break;
        }
    }
    /* The client's system and port word tell two of its letters apart (with the word inside).
     * A letter repeated for a conversation that exists finds its live port in deliver. */
    ref = ((uint32_t)dg->sub.src_system << 16u) | dg->sub.src_port;
    x->taking = p;
    x->taking_used = false;
    seat = fa_server_letter(&x->server, ref, dg->body, dg->body_len);
    x->taking = NULL;
    if (seat < 0)
    {
        return 1; /* refused: no seat, or malformed */
    }
    if (!x->taking_used)
    {
        if (live_port(x, (unsigned)seat) == NULL)
        {
            /* A new seat but every port is busy (ports still closing): the seat goes back. */
            XMSG_LOG(XMSG_LOG_COSMOS, XMSG_LOG_WARN,
                     "fa server: no free port for a letter from system %u: dropped",
                     dg->sub.src_system);
            x->stats.no_session++;
            fa_server_forget(&x->server, (unsigned)seat);
        }
        return 1; /* else a repeat, answered again on its own port */
    }
    p->base.ops = &s_port_ops;
    p->base.peer_node = dg->hdr.src_node;
    p->base.peer_system = dg->sub.src_system;
    p->base.peer_port = dg->sub.src_port;
    rc = xmsg_node_attach(x->node, &p->base);
    if (rc != XMSG_OK)
    {
        XMSG_LOG(XMSG_LOG_COSMOS, XMSG_LOG_WARN,
                 "fa server: no session place for a letter from system %u: dropped",
                 dg->sub.src_system);
        x->stats.no_session++;
        fa_server_forget(&x->server, (unsigned)seat);
        port_clear(p);
        return 1;
    }
    XMSG_LOG(XMSG_LOG_COSMOS, XMSG_LOG_INFO,
             "fa server: letter from node %u system %u port 0x%04X: seat %d, port 0x%04X",
             dg->hdr.src_node, dg->sub.src_system, dg->sub.src_port, seat, p->base.local_port);
    update_wants_tx(p);
    return 1;
}

void fa_server_xmsg_job_done(FaServerXmsg *x, FaServerJob *job)
{
    if (x != NULL)
    {
        fa_server_job_done(&x->server, job);
    }
}

/*
 * xmsg_link_ndeth.c - the XMSG link over Ethernet: the ND link layer (xmsg_link_ndeth.h).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * A port of RetroIO NdLinkLayer.cs, function by function, made on 2026-12-19. The comments keep
 * the measurements the C# was built from, shortened; RetroIO's file has them in full. Where the
 * C# raises an event this port logs a line and counts (NdEthStats), and passes the datagram, the
 * state and the frame order up through XmsgLinkUp.
 *
 * WHAT IS DELIBERATELY NOT HERE, as in the C#: no retransmission and no reject handling. No
 * capture ever showed either. If the peer's acknowledgement is lost the queue does not drain and
 * this link stops sending; that is visible in xmsg_link_ndeth_outstanding() and the queue. The
 * alternative tried before - no window at all - flooded D100 and broke the conversation outright
 * (2026-08-10).
 */
#include "libxmsg/link/xmsg_link_ndeth.h"

#include <string.h>

#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg_errors.h"

enum
{
    REOPEN_NONE = 0,
    REOPEN_WAIT_DISCONNECT_CONFIRM = 1,
    REOPEN_WAIT_CONNECTION_CONFIRM = 2
};

/* ------------------------------------------------------------------------------------------ */
/* Addresses, the header, the frame (RetroIO NdMacAddress, NdLinkHeader, Ieee8023Frame)        */
/* ------------------------------------------------------------------------------------------ */

void ndeth_mac_from_system(uint16_t system_number, uint8_t physical_user,
                           uint8_t out[NDETH_MAC_LEN])
{
    /* ND-60.197.01 section 2.4: "ND system numbers ... are contained (in reversed order) in
     * characters 4-5 of the address string". Low byte first: system 9999 (0x270F) is
     * 08 00 26 0F 27 00. Systems below 256 read right either way, which is why it is named. */
    out[0] = 0x08;
    out[1] = 0x00;
    out[2] = 0x26;
    out[3] = (uint8_t)(system_number & 0xFFu);
    out[4] = (uint8_t)(system_number >> 8);
    out[5] = physical_user;
}

bool ndeth_mac_system(const uint8_t mac[NDETH_MAC_LEN], uint16_t *system_number)
{
    if (mac[0] != 0x08 || mac[1] != 0x00 || mac[2] != 0x26)
    {
        return false;
    }
    *system_number = (uint16_t)(mac[3] | (mac[4] << 8));
    return true;
}

uint8_t ndeth_next_sequence(uint8_t sequence)
{
    return (uint8_t)((sequence + 1u) % NDETH_SEQ_MODULUS);
}

bool ndeth_header_parse(const uint8_t *src, size_t len, NdEthHeader *out)
{
    if (src == NULL || out == NULL || len < NDETH_HDR_LEN || src[0] != NDETH_HDR_SIGNATURE0 ||
        src[1] != NDETH_HDR_SIGNATURE1)
    {
        return false;
    }
    out->kind = src[2];
    out->sequence = src[4];
    out->dest_link_id = (uint16_t)((src[5] << 8) | src[6]);
    out->own_link_id = (uint16_t)((src[7] << 8) | src[8]);
    out->trailing = (uint16_t)((src[9] << 8) | src[10]);
    return true;
}

void ndeth_header_write(const NdEthHeader *h, uint8_t out[NDETH_HDR_LEN])
{
    out[0] = NDETH_HDR_SIGNATURE0;
    out[1] = NDETH_HDR_SIGNATURE1;
    out[2] = h->kind;
    out[3] = 0x00;
    out[4] = h->sequence;
    out[5] = (uint8_t)(h->dest_link_id >> 8);
    out[6] = (uint8_t)(h->dest_link_id & 0xFFu);
    out[7] = (uint8_t)(h->own_link_id >> 8);
    out[8] = (uint8_t)(h->own_link_id & 0xFFu);
    out[9] = (uint8_t)(h->trailing >> 8);
    out[10] = (uint8_t)(h->trailing & 0xFFu);
}

size_t ndeth_frame_build(const uint8_t dest[NDETH_MAC_LEN], const uint8_t src[NDETH_MAC_LEN],
                         const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap)
{
    size_t declared = NDETH_LLC_LEN + payload_len;
    size_t total = NDETH_PAYLOAD_OFFSET + payload_len;
    size_t framed = (total < NDETH_MIN_FRAME) ? NDETH_MIN_FRAME : total;
    if (out == NULL || declared > NDETH_MAX_LLC_LENGTH || cap < framed ||
        (payload == NULL && payload_len > 0u))
    {
        return 0;
    }
    memcpy(out, dest, NDETH_MAC_LEN);
    memcpy(out + NDETH_MAC_LEN, src, NDETH_MAC_LEN);
    out[NDETH_LENGTH_OFFSET] = (uint8_t)(declared >> 8);
    out[NDETH_LENGTH_OFFSET + 1u] = (uint8_t)(declared & 0xFFu);
    out[NDETH_LLC_OFFSET] = NDETH_SAP;
    out[NDETH_LLC_OFFSET + 1u] = NDETH_SAP;
    out[NDETH_LLC_OFFSET + 2u] = NDETH_LLC_UI;
    if (payload_len > 0u)
    {
        memcpy(out + NDETH_PAYLOAD_OFFSET, payload, payload_len);
    }
    /* The padding is not part of the message: the declared length above is what counts. */
    if (framed > total)
    {
        memset(out + total, 0, framed - total);
    }
    return framed;
}

bool ndeth_frame_parse(const uint8_t *frame, size_t len, const uint8_t **dest, const uint8_t **src,
                       const uint8_t **payload, size_t *payload_len)
{
    size_t declared;
    if (frame == NULL || len < NDETH_PAYLOAD_OFFSET)
    {
        return false;
    }
    declared = (size_t)((frame[NDETH_LENGTH_OFFSET] << 8) | frame[NDETH_LENGTH_OFFSET + 1u]);
    /* Above 1500 the field is an EtherType: a DIX frame (the TCP/IP product shares the card). */
    if (declared > NDETH_MAX_LLC_LENGTH || declared < NDETH_LLC_LEN)
    {
        return false;
    }
    if (frame[NDETH_LLC_OFFSET] != NDETH_SAP || frame[NDETH_LLC_OFFSET + 1u] != NDETH_SAP ||
        frame[NDETH_LLC_OFFSET + 2u] != NDETH_LLC_UI)
    {
        return false;
    }
    if (NDETH_PAYLOAD_OFFSET + (declared - NDETH_LLC_LEN) > len)
    {
        return false;
    }
    *dest = frame;
    *src = frame + NDETH_MAC_LEN;
    *payload = frame + NDETH_PAYLOAD_OFFSET;
    *payload_len = declared - NDETH_LLC_LEN;
    return true;
}

/* ------------------------------------------------------------------------------------------ */
/* Sending                                                                                     */
/* ------------------------------------------------------------------------------------------ */

static unsigned seq_distance(uint8_t from, uint8_t to)
{
    return (unsigned)((to - from + NDETH_SEQ_MODULUS) % NDETH_SEQ_MODULUS);
}

unsigned xmsg_link_ndeth_outstanding(const XmsgLinkNdEth *l)
{
    return seq_distance(l->peer_next_expected, l->next_sequence);
}

/* NDETH_SEND_WINDOW once the peer has placed us, one before that, and nothing at all while a
 * reopen runs: there is no connection for a data frame to belong to. */
unsigned xmsg_link_ndeth_window(const XmsgLinkNdEth *l)
{
    if (l->reopen != REOPEN_NONE)
    {
        return 0;
    }
    return l->have_peer_position ? NDETH_SEND_WINDOW : NDETH_UNPOSITIONED_WINDOW;
}

static void send_frame(XmsgLinkNdEth *l, const uint8_t dest[NDETH_MAC_LEN], const NdEthHeader *h,
                       const uint8_t *datagram, size_t len)
{
    uint8_t *payload = l->frame + NDETH_PAYLOAD_OFFSET;
    size_t n;
    int r;
    /* The LLC payload is built in place: header, then the datagram. */
    ndeth_header_write(h, payload);
    if (len > 0u)
    {
        memmove(payload + NDETH_HDR_LEN, datagram, len);
    }
    n = ndeth_frame_build(dest, l->local_mac, payload, NDETH_HDR_LEN + len, l->frame,
                          sizeof l->frame);
    if (n == 0u)
    {
        XMSG_LOG(XMSG_LOG_NODE, XMSG_LOG_ERROR, "eth link: frame of %u bytes does not fit",
                 (unsigned)len);
        return;
    }
    if (l->tap.frame != NULL)
    {
        l->tap.frame(l->tap.ctx, 1, l->frame, n, l->tap_now_ms);
    }
    r = l->transport.send_frame(l->transport.ctx, l->frame, n);
    if (r < 0 && l->transport_error == 0)
    {
        l->transport_error = r;
    }
}

/* Destination's link id first, ours second - the order of every captured frame. */
static void send_control(XmsgLinkNdEth *l, uint8_t kind, uint8_t sequence, uint16_t dest_link_id,
                         uint16_t trailing)
{
    NdEthHeader h = {kind, sequence, dest_link_id, l->local_link_id, trailing};
    send_frame(l, l->peer_mac, &h, NULL, 0);
}

static void transmit_datagram(XmsgLinkNdEth *l, const uint8_t *datagram, size_t len)
{
    NdEthHeader h = {NDETH_KIND_DATA, l->next_sequence, l->peer_link_id, l->local_link_id,
                     (uint16_t)len};
    l->next_sequence = ndeth_next_sequence(l->next_sequence);
    send_frame(l, l->peer_mac, &h, datagram, len);
}

static void keep_unpositioned(XmsgLinkNdEth *l, const uint8_t *datagram, size_t len)
{
    memcpy(l->unpositioned, datagram, len);
    l->unpositioned_len = (uint16_t)len;
    l->have_unpositioned = true;
}

/* Send as many queued datagrams as the window now allows. */
static void drain_waiting(XmsgLinkNdEth *l)
{
    while (l->queue_count > 0u && xmsg_link_ndeth_outstanding(l) < xmsg_link_ndeth_window(l))
    {
        unsigned i = l->queue_head;
        l->queue_head = (l->queue_head + 1u) % NDETH_MAX_QUEUED;
        l->queue_count--;
        if (!l->have_peer_position)
        {
            keep_unpositioned(l, l->queue[i], l->queue_len[i]);
        }
        transmit_datagram(l, l->queue[i], l->queue_len[i]);
    }
}

int xmsg_link_ndeth_send(XmsgLinkNdEth *l, const uint8_t *datagram, size_t len)
{
    unsigned slot;
    if (l == NULL || datagram == NULL || len == 0u || len > NDETH_MAX_DATAGRAM)
    {
        return XMSG_EINVAL;
    }
    /* A frame addressed to nobody is not worth putting on the segment. */
    if (!l->has_learned_peer)
    {
        return XMSG_ESTATE;
    }
    if (xmsg_link_ndeth_outstanding(l) < xmsg_link_ndeth_window(l))
    {
        /* Until the peer has told us where our numbering is, keep the ONE frame we send, so it
         * can go again at the right sequence if the peer threw it away (take_acknowledgement). */
        if (!l->have_peer_position)
        {
            keep_unpositioned(l, datagram, len);
        }
        transmit_datagram(l, datagram, len);
        return XMSG_OK;
    }
    if (l->queue_count >= NDETH_MAX_QUEUED)
    {
        l->stats.datagrams_refused_queue_full++;
        return XMSG_ENOSPC;
    }
    /* PARKED, NOT SENT, and the caller is told which: returning success for both is how a hung
     * TAD connect once looked like a healthy exchange in every log (RetroIO, 2026-08-17). */
    slot = (l->queue_head + l->queue_count) % NDETH_MAX_QUEUED;
    memcpy(l->queue[slot], datagram, len);
    l->queue_len[slot] = (uint16_t)len;
    l->queue_count++;
    return XMSG_EAGAIN;
}

/* ------------------------------------------------------------------------------------------ */
/* Receiving                                                                                   */
/* ------------------------------------------------------------------------------------------ */

static void report_state(XmsgLinkNdEth *l, const char *reason)
{
    int s;
    if (l->reopen != REOPEN_NONE)
    {
        s = NDETH_STATE_REOPENING;
    }
    else if (l->has_learned_peer && l->connected)
    {
        s = NDETH_STATE_UP;
    }
    else
    {
        s = NDETH_STATE_NO_PEER;
    }
    if (s != l->last_state)
    {
        l->last_state = s;
        l->up.state(l->up.ctx, s, s == NDETH_STATE_UP, reason);
    }
}

/* An acknowledgement: learn where the peer thinks our numbering is if this is the first one.
 * MEASURED 2026-08-11: a restarted node opened at 0 while D100 still expected 49, and D100 threw
 * every frame away in silence. Its first acknowledgement says which sequence it wants; that is
 * the only evidence there is. After that, only forward: an older value would reopen a window
 * already used. */
static void take_acknowledgement(XmsgLinkNdEth *l, uint8_t acknowledged)
{
    if (!l->have_peer_position)
    {
        l->have_peer_position = true;
        if (acknowledged == l->next_sequence)
        {
            l->peer_next_expected = acknowledged; /* in step already */
            return;
        }
        /* The peer is elsewhere, so the frame we sent was thrown away: move to where it waits and
         * send that frame again. Only one can be in this position (NDETH_UNPOSITIONED_WINDOW). */
        l->peer_next_expected = acknowledged;
        l->next_sequence = acknowledged;
        if (l->have_unpositioned)
        {
            l->have_unpositioned = false;
            transmit_datagram(l, l->unpositioned, l->unpositioned_len);
        }
        return;
    }
    l->have_unpositioned = false;
    if (seq_distance(l->peer_next_expected, acknowledged) <=
        seq_distance(l->peer_next_expected, l->next_sequence))
    {
        l->peer_next_expected = acknowledged;
        return;
    }
    /* STALE: refused, and said so. One is a duplicate in flight; a RUN of them with a climbing
     * queue is the deadlock found 2026-08-17 (frames parked behind a window that never opened). */
    l->stats.stale_acknowledgements++;
    XMSG_LOG(XMSG_LOG_NODE, XMSG_LOG_WARN,
             "eth link: stale acknowledgement %u (peer at %u, next %u, %u queued)",
             (unsigned)acknowledged, (unsigned)l->peer_next_expected, (unsigned)l->next_sequence,
             l->queue_count);
}

/* Is this data frame one the peer has already sent us? Behind and ahead are split at half the
 * sequence space. A frame AHEAD is let through (one went missing; refusing it would stop the link
 * for good, as nothing retransmits) and moves the expectation on. */
static bool is_repeat(XmsgLinkNdEth *l, uint8_t sequence)
{
    if (!l->have_seen_peer_data)
    {
        l->have_seen_peer_data = true;
        l->next_expected_from_peer = ndeth_next_sequence(sequence);
        return false;
    }
    if (seq_distance(l->next_expected_from_peer, sequence) >= NDETH_SEQ_MODULUS / 2u)
    {
        return true;
    }
    l->next_expected_from_peer = ndeth_next_sequence(sequence);
    return false;
}

/* The send state belongs to the connection and dies with it: nothing is outstanding on a link that
 * is gone, the new one has to place us again, and a frame kept for a resend is stale. Without this
 * a frame left unacknowledged at a disconnect kept the window (1 < 1) shut for ever - how a live
 * TAD connect hung on 2026-08-17, and how a restarted node never sent again on 2026-08-27. The
 * queue is KEPT: those callers were told "queued", not "refused". */
static void forget_send_state(XmsgLinkNdEth *l)
{
    l->peer_next_expected = l->next_sequence;
    l->have_peer_position = false;
    l->have_unpositioned = false;
}

/* A new connection counts from 0 both ways. MEASURED: in RetroIO's capture
 * 2026-11-21-xmsg-restart-d102-over-ethernet-hub.pcap, after 0F/1F (frames 122-123) the first data
 * frame each way carries sequence 0 (frames 124 and 126); on 2026-12-19 a private nd100x's first
 * data frame on a connection it opened carried 0, and our frame numbered 1 there was never
 * acknowledged. */
static void count_from_zero(XmsgLinkNdEth *l)
{
    l->next_sequence = NDETH_INITIAL_SEQUENCE;
    l->peer_next_expected = NDETH_INITIAL_SEQUENCE;
    l->have_peer_position = false;
    l->have_unpositioned = false;
    l->have_seen_peer_data = false;
    l->next_expected_from_peer = NDETH_INITIAL_SEQUENCE;
}

/* Our connection request as it stands (the link id it was opened with, our sequence). */
static void send_connection_request(XmsgLinkNdEth *l)
{
    NdEthHeader h;
    /* The connection request: no destination id yet, ours second, our own system number in the
     * trailing field, no payload (the shape of D100's requests; accepted by D100 2026-11-21; the
     * same shape as a SINTRAN K's own, 14 bytes declared, private hub 2026-12-19). */
    h.kind = NDETH_KIND_CONNECTION_REQUEST;
    h.sequence = l->next_sequence;
    h.dest_link_id = 0;
    h.own_link_id = l->local_link_id;
    h.trailing = l->local_system;
    send_frame(l, l->peer_mac, &h, NULL, 0);
    l->stats.connection_requests_sent++;
    l->req_sent++;
    l->req_last_ms = l->tap_now_ms;
}

/* Take a new link id, forget the old connection, ask the peer for a new one. A SINTRAN K takes the
 * next id up for each new burst of requests and again for the confirm of a peer's request (03E4 ..
 * 03E9, then 03EA; MEASURED 2026-12-19); its first id differs from boot to boot (04C0, 04C6, 04BF,
 * 03E4 in four boots of one image) and where it comes from is NOT known. Never 0, which means "no
 * link yet". The request is repeated by link_tick. */
static void open_new_connection(XmsgLinkNdEth *l)
{
    l->local_link_id = (uint16_t)(l->local_link_id + 1u);
    if (l->local_link_id == 0u)
    {
        l->local_link_id = 1u;
    }
    l->peer_link_id = 0;
    count_from_zero(l);
    l->connected = false;
    l->reopen = REOPEN_WAIT_CONNECTION_CONFIRM;
    l->req_sent = 0;
    l->req_burst_ms = l->tap_now_ms;
    if (l->req_gap_ms == 0u)
    {
        l->req_gap_ms = NDETH_REQUEST_FIRST_GAP_MS;
    }
    send_connection_request(l);
}

void xmsg_link_ndeth_reopen(XmsgLinkNdEth *l, uint16_t peer_system)
{
    if (l == NULL)
    {
        return;
    }
    if (!l->has_learned_peer)
    {
        ndeth_mac_from_system(peer_system, 0, l->peer_mac);
    }
    l->reopen_retries_left = 1;
    if (l->peer_link_id != 0u)
    {
        l->reopen = REOPEN_WAIT_DISCONNECT_CONFIRM;
        send_control(l, NDETH_KIND_DISCONNECT_REQUEST_60, NDETH_REOPEN_DISCONNECT_SEQUENCE,
                     l->peer_link_id, NDETH_REOPEN_DISCONNECT_TRAILING);
    }
    else
    {
        open_new_connection(l);
    }
    report_state(l, "reopen: connection being replaced");
}

static void learn_peer(XmsgLinkNdEth *l, const uint8_t *src, uint16_t peer_link_id, bool have_id)
{
    memcpy(l->peer_mac, src, NDETH_MAC_LEN);
    if (have_id)
    {
        l->peer_link_id = peer_link_id;
    }
    if (!l->has_learned_peer)
    {
        l->has_learned_peer = true;
        /* Raised BEFORE the frame that taught us is delivered up: a node that waited for the
         * frame to be taken in found its reply to that very datagram refused (2026-08-04). */
        report_state(l, "peer learned");
    }
}

/* Answer a connection request. Field order from D100's own trace of a request: the FIRST id
 * field is the destination's, the SECOND the sender's own. Filled the other way round, D100
 * answered every confirm "DR BY NS reason 1". The kind byte 0x1F was accepted by D100 on
 * 2026-08-27 (it went straight on to data). */
static void send_connection_confirm(XmsgLinkNdEth *l, const NdEthHeader *request)
{
    NdEthHeader h = {NDETH_KIND_CONNECTION_CONFIRM, request->sequence, request->own_link_id,
                     l->local_link_id, l->local_system};
    send_frame(l, l->peer_mac, &h, NULL, 0);
    l->stats.connection_confirms_sent++;
}

static void handle_disconnect_request(XmsgLinkNdEth *l, const NdEthHeader *h)
{
    l->stats.disconnect_requests_received++;
    /* A REAL MACHINE CONFIRMS A 0x60 (MEASURED 2026-11-21: 0x7F, the same sequence byte, the ids
     * swapped, trailing 0). Whether a 0x6F is confirmed too has not been seen. */
    if (h->kind == NDETH_KIND_DISCONNECT_REQUEST_60)
    {
        send_control(l, NDETH_KIND_DISCONNECT_CONFIRM_7F, h->sequence, h->own_link_id, 0);
        l->stats.disconnect_confirms_sent++;
    }
    /* Our reopen's connection request was refused: confirm (a 0x6F here too, as the reopen
     * cannot go on without closing it) and ask once more, then give up. */
    if (l->reopen == REOPEN_WAIT_CONNECTION_CONFIRM)
    {
        if (h->kind != NDETH_KIND_DISCONNECT_REQUEST_60)
        {
            send_control(l, NDETH_KIND_DISCONNECT_CONFIRM_7F, h->sequence, h->own_link_id, 0);
            l->stats.disconnect_confirms_sent++;
        }
        if (l->reopen_retries_left > 0)
        {
            l->reopen_retries_left--;
            open_new_connection(l);
            return;
        }
        l->reopen = REOPEN_NONE;
    }
    forget_send_state(l);
    l->connected = false; /* the connection is gone, or was never made */
    XMSG_LOG(XMSG_LOG_NODE, XMSG_LOG_WARN, "eth link: disconnect request 0x%02X from the peer",
             (unsigned)h->kind);
    report_state(l, "disconnect request from the peer");
    drain_waiting(l);
}

static void handle_data(XmsgLinkNdEth *l, const NdEthHeader *h, const uint8_t *datagram,
                        size_t available)
{
    size_t len = (h->trailing <= available) ? h->trailing : available;
    l->stats.data_frames_received++;
    /* Acknowledge FIRST and unconditionally, a repeat too: the peer repeats precisely because it
     * did not see our acknowledgement. */
    if (is_repeat(l, h->sequence))
    {
        l->stats.duplicate_data_frames_received++;
        XMSG_LOG(XMSG_LOG_NODE, XMSG_LOG_WARN,
                 "eth link: the peer sent data frame %u again (expecting %u)",
                 (unsigned)h->sequence, (unsigned)l->next_expected_from_peer);
    }
    {
        /* The acknowledgement carries the NEXT EXPECTED sequence, wrapping in seven bits. */
        NdEthHeader ack = {NDETH_KIND_ACKNOWLEDGE, ndeth_next_sequence(h->sequence),
                           l->peer_link_id, l->local_link_id, 0};
        send_frame(l, l->peer_mac, &ack, NULL, 0);
    }
    /* A REPEAT IS STILL DELIVERED UPWARD. Dropping it was tried for one afternoon (2026-08-11)
     * and a live file pull stalled for good: D100's retransmission is driven by the datagram
     * layer above, which waits for an acknowledgement the layers above build from the datagram
     * itself. Swallow the repeat and that acknowledgement is never rebuilt. */
    if (len > 0u)
    {
        l->up.info(l->up.ctx, datagram, len);
    }
}

int xmsg_link_ndeth_rx(XmsgLinkNdEth *l, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    const uint8_t *dest;
    const uint8_t *src;
    const uint8_t *payload;
    size_t payload_len;
    NdEthHeader h;
    (void)now_ms;

    if (l == NULL)
    {
        return XMSG_EPROTO;
    }
    /* Every frame that reaches the link is shown as it came, before it is judged: a frame thrown
     * away below is exactly what a capture is for. */
    l->tap_now_ms = now_ms;
    if (l->tap.frame != NULL)
    {
        l->tap.frame(l->tap.ctx, 0, frame, len, now_ms);
    }
    if (!ndeth_frame_parse(frame, len, &dest, &src, &payload, &payload_len))
    {
        return XMSG_EPROTO;
    }
    /* Our own frame looped back by the segment: taking it would acknowledge our own data. */
    if (memcmp(src, l->local_mac, NDETH_MAC_LEN) == 0)
    {
        return XMSG_EPROTO;
    }
    /* Not for us. Only a destination with the ND prefix is filtered, so a non-ND one (broadcast
     * included) still passes - whether COSMOS ever sends one is NOT known, so the C# leaves it
     * open and so does this. Binding to one peer on a shared segment is the caller's job. */
    if (dest[0] == 0x08 && dest[1] == 0x00 && dest[2] == 0x26 &&
        memcmp(dest, l->local_mac, NDETH_MAC_LEN) != 0)
    {
        return XMSG_EPROTO;
    }
    if (!ndeth_header_parse(payload, payload_len, &h))
    {
        return XMSG_EPROTO;
    }

    /* The peer's own id is the SECOND field. A connection request carries no id of ours and
     * cannot teach the peer's id from the first field, but its second field is the peer's own,
     * as on every frame; the C# learns only from a non-zero second field, and so does this. */
    learn_peer(l, src, h.own_link_id, h.own_link_id != 0u);

    /* Data and acknowledgements mean the peer holds a connection with us. */
    if ((h.kind == NDETH_KIND_ACKNOWLEDGE || h.kind == NDETH_KIND_DATA) &&
        l->reopen == REOPEN_NONE && !l->connected)
    {
        l->connected = true;
        report_state(l, "the peer sends on a connection");
    }
    if (h.kind == NDETH_KIND_ACKNOWLEDGE)
    {
        l->stats.acknowledgements_received++;
        take_acknowledgement(l, h.sequence);
        drain_waiting(l);
        return XMSG_OK;
    }
    if (h.kind == NDETH_KIND_DISCONNECT_CONFIRM_70 || h.kind == NDETH_KIND_DISCONNECT_CONFIRM_7F)
    {
        l->stats.disconnect_confirms_received++;
        if (l->reopen == REOPEN_WAIT_DISCONNECT_CONFIRM)
        {
            open_new_connection(l);
        }
        return XMSG_OK;
    }
    if (h.kind == NDETH_KIND_CONNECTION_CONFIRM)
    {
        l->stats.connection_confirms_received++;
        if (l->reopen == REOPEN_WAIT_CONNECTION_CONFIRM)
        {
            /* The peer's new link id was learned above. */
            l->reopen = REOPEN_NONE;
            l->connected = true;
            report_state(l, "connection confirmed");
            drain_waiting(l);
        }
        /* Otherwise a late confirm of a request whose connection already stands: counted only. */
        return XMSG_OK;
    }
    if (h.kind == NDETH_KIND_CONNECTION_REQUEST)
    {
        l->stats.connection_requests_received++;
        send_connection_confirm(l, &h);
        /* A connection request ends the old connection just as a disconnect does (MEASURED live
         * 2026-08-27: a frame left outstanding on the old link kept us silent for 58 minutes),
         * and the new one counts from 0 (count_from_zero). */
        count_from_zero(l);
        l->connected = true;
        /* The peer's request, once confirmed, IS the connection, so a reopen of ours still
         * waiting is over (MEASURED 2026-12-09: our unanswered request held every answer back). */
        if (l->reopen == REOPEN_WAIT_CONNECTION_CONFIRM)
        {
            l->reopen = REOPEN_NONE;
        }
        report_state(l, "the peer's connection request confirmed");
        drain_waiting(l);
        return XMSG_OK;
    }
    if ((h.kind & 0xF0u) == 0x60u)
    {
        handle_disconnect_request(l, &h);
        return XMSG_OK;
    }
    if (h.kind != NDETH_KIND_DATA)
    {
        /* Reported, not dropped in silence: a kind we do not handle is how the next thing to
         * build gets found. */
        l->stats.unknown_kinds_received++;
        XMSG_LOG(XMSG_LOG_NODE, XMSG_LOG_WARN, "eth link: unknown ND frame kind 0x%02X",
                 (unsigned)h.kind);
        return XMSG_OK;
    }
    handle_data(l, &h, payload + NDETH_HDR_LEN, payload_len - NDETH_HDR_LEN);
    return XMSG_OK;
}

/* ------------------------------------------------------------------------------------------ */
/* The link table (xmsg_link.h)                                                                */
/* ------------------------------------------------------------------------------------------ */

/* start: the C# has no "start". Ours: with a configured peer, open a connection the way a
 * restarted SINTRAN does (Reopen, accepted by D100 2026-11-21); with none, wait for the peer to
 * speak first, as RetroIO's runner did before Reopen existed. */
static int link_start(void *self, uint32_t now_ms)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    l->tap_now_ms = now_ms;
    if (l->peer_system != 0u)
    {
        xmsg_link_ndeth_reopen(l, l->peer_system);
    }
    return XMSG_OK;
}

/* stop: the C# has no polite close either. Ours: the disconnect request a reopen begins with,
 * when a connection is known, and the link counts as down. */
static int link_stop(void *self, uint32_t now_ms)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    l->tap_now_ms = now_ms;
    if (l->has_learned_peer && l->peer_link_id != 0u)
    {
        send_control(l, NDETH_KIND_DISCONNECT_REQUEST_60, NDETH_REOPEN_DISCONNECT_SEQUENCE,
                     l->peer_link_id, NDETH_REOPEN_DISCONNECT_TRAILING);
    }
    l->has_learned_peer = false;
    l->connected = false;
    l->reopen = REOPEN_NONE;
    forget_send_state(l);
    report_state(l, "stopped");
    return XMSG_OK;
}

static void link_carrier_lost(void *self)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    l->has_learned_peer = false;
    l->peer_link_id = 0;
    l->connected = false;
    l->reopen = REOPEN_NONE;
    l->queue_count = 0;
    l->reserved = false;
    forget_send_state(l);
    report_state(l, "transport lost");
}

static int link_state(const void *self)
{
    return ((const XmsgLinkNdEth *)self)->last_state;
}

static const char *link_state_name(int state)
{
    switch (state)
    {
    case NDETH_STATE_NO_PEER:
        return "NO_PEER";
    case NDETH_STATE_REOPENING:
        return "REOPENING";
    case NDETH_STATE_UP:
        return "UP";
    default:
        return "?";
    }
}

/* Room for the node to commit: the queue behind the window, since a datagram the window has no
 * room for waits there rather than being refused. */
static int link_free_slots(const void *self)
{
    const XmsgLinkNdEth *l = (const XmsgLinkNdEth *)self;
    if (!l->has_learned_peer)
    {
        return 0;
    }
    return (int)(NDETH_MAX_QUEUED - l->queue_count);
}

static int link_reserve(void *self, uint8_t **info, size_t *cap)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    if (l->reserved || !l->has_learned_peer || l->queue_count >= NDETH_MAX_QUEUED)
    {
        return XMSG_EAGAIN;
    }
    l->reserved = true;
    *info = l->reserve_buf;
    *cap = sizeof l->reserve_buf;
    return XMSG_OK;
}

static int link_commit(void *self, size_t len, uint32_t now_ms)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    int r;
    l->tap_now_ms = now_ms;
    if (!l->reserved)
    {
        return XMSG_ESTATE;
    }
    l->reserved = false;
    r = xmsg_link_ndeth_send(l, l->reserve_buf, len);
    return (r == XMSG_EAGAIN) ? XMSG_OK : r; /* queued counts as taken: it leaves in order */
}

static void link_cancel(void *self)
{
    ((XmsgLinkNdEth *)self)->reserved = false;
}

static int32_t link_peer_node(const void *self)
{
    const XmsgLinkNdEth *l = (const XmsgLinkNdEth *)self;
    uint16_t sys;
    if (!l->has_learned_peer || !ndeth_mac_system(l->peer_mac, &sys))
    {
        return -1;
    }
    return (int32_t)sys;
}

static int link_rx_bytes(void *self, const uint8_t *bytes, size_t len, uint32_t now_ms)
{
    (void)self;
    (void)bytes;
    (void)len;
    (void)now_ms;
    return XMSG_ESTATE; /* this link takes whole frames */
}

static int link_rx_frame(void *self, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    int r;
    l->up.frame_seen(l->up.ctx, now_ms);
    r = xmsg_link_ndeth_rx(l, frame, len, now_ms);
    l->up.frame_done(l->up.ctx, now_ms);
    return r;
}

/* The only timer: our connection request while it waits for its confirm, repeated as a SINTRAN K
 * repeats its own (open_new_connection). Data frames are not retransmitted (the C# has no
 * retransmission; see the top of this file). */
static int link_tick(void *self, uint32_t now_ms)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    l->tap_now_ms = now_ms;
    if (l->reopen != REOPEN_WAIT_CONNECTION_CONFIRM)
    {
        l->req_gap_ms = 0;
        return XMSG_OK;
    }
    if (l->req_sent < NDETH_REQUEST_SENDS)
    {
        if (now_ms - l->req_last_ms >= NDETH_REQUEST_INTERVAL_MS)
        {
            send_connection_request(l);
        }
    }
    else if (now_ms - l->req_burst_ms >= l->req_gap_ms)
    {
        const uint32_t gap = l->req_gap_ms;
        open_new_connection(l);
        l->req_gap_ms =
            (gap >= NDETH_REQUEST_LAST_GAP_MS / 2u) ? NDETH_REQUEST_LAST_GAP_MS : gap * 2u;
    }
    return XMSG_OK;
}

/* Frames go to the transport as they are made; push reports a transport that has gone. */
static int link_push(void *self, uint32_t now_ms)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    int e = l->transport_error;
    l->tap_now_ms = now_ms;
    l->transport_error = 0;
    return (e < 0) ? e : 0;
}

static void link_set_tap(void *self, const XmsgFrameTap *tap)
{
    XmsgLinkNdEth *l = (XmsgLinkNdEth *)self;
    if (tap != NULL)
    {
        l->tap = *tap;
    }
    else
    {
        memset(&l->tap, 0, sizeof l->tap);
    }
}

static const XmsgLinkOps s_ndeth_ops = {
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

int xmsg_link_ndeth_init(XmsgLinkNdEth *l, uint16_t local_system, uint16_t local_link_id,
                         uint16_t peer_system, const NdEthTransport *transport,
                         const XmsgLinkUp *up, XmsgLink *out)
{
    if (l == NULL || transport == NULL || transport->send_frame == NULL || up == NULL ||
        up->frame_seen == NULL || up->info == NULL || up->state == NULL || up->frame_done == NULL ||
        out == NULL || local_link_id == 0u)
    {
        return XMSG_EINVAL;
    }
    memset(l, 0, sizeof *l);
    l->transport = *transport;
    l->up = *up;
    l->local_system = local_system;
    ndeth_mac_from_system(local_system, 0, l->local_mac);
    l->local_link_id = local_link_id;
    l->peer_system = peer_system;
    l->next_sequence = NDETH_INITIAL_SEQUENCE;
    l->peer_next_expected = NDETH_INITIAL_SEQUENCE;
    l->last_state = NDETH_STATE_NO_PEER;
    out->ops = &s_ndeth_ops;
    out->self = l;
    return XMSG_OK;
}

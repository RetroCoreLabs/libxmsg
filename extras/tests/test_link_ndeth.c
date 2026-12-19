/*
 * test_link_ndeth.c - the ND Ethernet link (link/xmsg_link_ndeth.c), against a real capture and
 * against the cases RetroIO's NdLinkLayer tests pin.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The capture (vectors/ndeth_read_d100_d102.h) is one COSMOS file read between two real machines,
 * D100 and D102. The link under test plays D102:
 *  - every frame D102 sent is rebuilt from its parts and must come out byte for byte;
 *  - every frame D100 sent is fed in, in capture order; each datagram must come up intact and in
 *    order, each data frame must be acknowledged with its sequence plus one and the two link ids
 *    of the capture, and no frame may count as a repeat;
 *  - every acknowledgement the real D102 sent must be among ours, in order. A real D102 sends
 *    FEWER (92 for 99 data frames here) - this link, like the C#, acknowledges each one, which
 *    D100 accepted live (RetroIO's runner, 2026-08).
 *  - the widest burst either machine sent before waiting fits NDETH_SEND_WINDOW.
 * The behaviour tests below are ports of RetroIO's NdLinkLayerTests and NdLinkReopenTests, with
 * the same frames.
 */
#include "libxmsg/link/xmsg_link_ndeth.h"

#include "libxmsg/xmsg_errors.h"
#include "test_util.h"
#include "vectors/ndeth_read_d100_d102.h"

#define N_VECTORS (sizeof k_ndeth_read_frames / sizeof k_ndeth_read_frames[0])
#define MAX_SENT  16

/* ---- a sink for what the link sends, and for what it hands up ------------------------------ */

typedef struct Sink
{
    uint8_t frames[MAX_SENT][NDETH_MAX_FRAME];
    size_t lens[MAX_SENT];
    unsigned count;
    uint8_t info[NDETH_MAX_DATAGRAM];
    size_t info_len;
    unsigned infos;
    int last_state;
    unsigned states;
    unsigned seen;
    unsigned done;
} Sink;

static int sink_send(void *ctx, const uint8_t *frame, size_t len)
{
    Sink *s = (Sink *)ctx;
    unsigned i = s->count % MAX_SENT;
    memcpy(s->frames[i], frame, len);
    s->lens[i] = len;
    s->count++;
    return 0;
}

static void up_seen(void *ctx, uint32_t now)
{
    (void)now;
    ((Sink *)ctx)->seen++;
}

static void up_info(void *ctx, const uint8_t *info, size_t len)
{
    Sink *s = (Sink *)ctx;
    memcpy(s->info, info, len);
    s->info_len = len;
    s->infos++;
}

static void up_state(void *ctx, int state, bool up, const char *reason)
{
    Sink *s = (Sink *)ctx;
    (void)up;
    (void)reason;
    s->last_state = state;
    s->states++;
}

static void up_done(void *ctx, uint32_t now)
{
    (void)now;
    ((Sink *)ctx)->done++;
}

static XmsgLinkNdEth s_link; /* about 96 KiB: static, not on the stack */
static Sink s_sink;
static XmsgLink s_ops;

static void make_link(uint16_t local_system, uint16_t local_link_id, uint16_t peer_system)
{
    NdEthTransport t = {&s_sink, sink_send};
    XmsgLinkUp up = {&s_sink, up_seen, up_info, up_state, up_done};
    memset(&s_sink, 0, sizeof s_sink);
    CHECK_EQ(
        xmsg_link_ndeth_init(&s_link, local_system, local_link_id, peer_system, &t, &up, &s_ops),
        XMSG_OK);
}

/* The header of the n-th frame sent (0 = first), or of the last when n < 0. */
static NdEthHeader sent_header(int n)
{
    NdEthHeader h = {0, 0, 0, 0, 0};
    const uint8_t *d, *s, *p;
    size_t pl;
    unsigned i = (n < 0) ? (s_sink.count - 1u) : (unsigned)n;
    CHECK(s_sink.count > 0u);
    CHECK(
        ndeth_frame_parse(s_sink.frames[i % MAX_SENT], s_sink.lens[i % MAX_SENT], &d, &s, &p, &pl));
    CHECK(ndeth_header_parse(p, pl, &h));
    return h;
}

/* A frame from `peer` to `local` carrying one header and an optional datagram. */
static size_t peer_frame(uint16_t peer, uint16_t local, uint8_t kind, uint8_t seq, uint16_t first,
                         uint16_t second, uint16_t trailing, const uint8_t *dg, size_t dg_len,
                         uint8_t *out, size_t cap)
{
    uint8_t dst[NDETH_MAC_LEN], src[NDETH_MAC_LEN], payload[NDETH_HDR_LEN + 64];
    NdEthHeader h = {kind, seq, first, second, trailing};
    ndeth_mac_from_system(local, 0, dst);
    ndeth_mac_from_system(peer, 0, src);
    ndeth_header_write(&h, payload);
    if (dg_len > 0u)
    {
        memcpy(payload + NDETH_HDR_LEN, dg, dg_len);
    }
    return ndeth_frame_build(dst, src, payload, NDETH_HDR_LEN + dg_len, out, cap);
}

/* ---- addresses and frames (RetroIO EthernetFramingTests) ----------------------------------- */

static void mac_is_the_system_number_low_byte_first(void)
{
    uint8_t mac[NDETH_MAC_LEN];
    uint16_t sys = 0;
    ndeth_mac_from_system(9999, 0, mac);
    CHECK_BYTES(mac, sizeof mac, "08 00 26 0F 27 00");
    CHECK(ndeth_mac_system(mac, &sys));
    CHECK_EQ(sys, 9999);
    ndeth_mac_from_system(100, 0, mac);
    CHECK_BYTES(mac, sizeof mac, "08 00 26 64 00 00");
    mac[0] = 0x00;
    CHECK(!ndeth_mac_system(mac, &sys));
}

static void sequence_wraps_in_seven_bits(void)
{
    CHECK_EQ(ndeth_next_sequence(0x7E), 0x7F);
    CHECK_EQ(ndeth_next_sequence(0x7F), 0x00);
}

static void dix_foreign_sap_and_short_frames_are_not_ours(void)
{
    uint8_t f[64];
    const uint8_t *d, *s, *p;
    size_t pl;
    size_t n = peer_frame(100, 102, NDETH_KIND_ACKNOWLEDGE, 1, 1, 2, 0, NULL, 0, f, sizeof f);
    CHECK_EQ(n, NDETH_MIN_FRAME);
    CHECK(ndeth_frame_parse(f, n, &d, &s, &p, &pl));
    CHECK_EQ(pl, NDETH_HDR_LEN); /* the declared length, not the padded one */
    f[12] = 0x08;                /* EtherType 0x0800: DIX */
    f[13] = 0x00;
    CHECK(!ndeth_frame_parse(f, n, &d, &s, &p, &pl));
    n = peer_frame(100, 102, NDETH_KIND_ACKNOWLEDGE, 1, 1, 2, 0, NULL, 0, f, sizeof f);
    f[14] = 0xAA; /* SNAP, not ND */
    CHECK(!ndeth_frame_parse(f, n, &d, &s, &p, &pl));
    n = peer_frame(100, 102, NDETH_KIND_ACKNOWLEDGE, 1, 1, 2, 0, NULL, 0, f, sizeof f);
    CHECK(!ndeth_frame_parse(f, 20, &d, &s, &p, &pl)); /* declared length past the end */
}

/* ---- the capture ---------------------------------------------------------------------------- */

static size_t vector(unsigned i, uint8_t *out, size_t cap)
{
    int n = test_hex_to_bytes(k_ndeth_read_frames[i].hex, out, cap);
    CHECK(n > 0);
    return (n > 0) ? (size_t)n : 0u;
}

static const uint8_t D102_MAC[NDETH_MAC_LEN] = {0x08, 0x00, 0x26, 0x66, 0x00, 0x00};

/* Every frame D102 sent comes out of ndeth_frame_build byte for byte, from its header fields and
 * its datagram, up to the declared length. */
static void captured_d102_frames_rebuild_exactly(void)
{
    static uint8_t f[NDETH_MAX_FRAME], out[NDETH_MAX_FRAME], payload[NDETH_MAX_FRAME];
    unsigned i, rebuilt = 0;
    for (i = 0; i < N_VECTORS; i++)
    {
        const uint8_t *d, *s, *p;
        size_t pl, n = vector(i, f, sizeof f), m;
        NdEthHeader h;
        if (memcmp(f + NDETH_MAC_LEN, D102_MAC, NDETH_MAC_LEN) != 0)
        {
            continue;
        }
        CHECK(ndeth_frame_parse(f, n, &d, &s, &p, &pl));
        CHECK(ndeth_header_parse(p, pl, &h));
        ndeth_header_write(&h, payload);
        memcpy(payload + NDETH_HDR_LEN, p + NDETH_HDR_LEN, pl - NDETH_HDR_LEN);
        m = ndeth_frame_build(d, s, payload, pl, out, sizeof out);
        CHECK(m >= n);
        CHECK(memcmp(out, f, n) == 0);
        if (h.kind == NDETH_KIND_DATA)
        {
            CHECK_EQ(h.trailing, pl - NDETH_HDR_LEN); /* data: trailing = the datagram length */
        }
        rebuilt++;
    }
    CHECK_EQ(rebuilt, 92 + 118);
}

/* The link plays D102 and takes every frame D100 sent. */
static void the_link_takes_d100s_side_of_the_read(void)
{
    static uint8_t f[NDETH_MAX_FRAME];
    uint8_t our_acks[256];
    unsigned n_our = 0, n_data = 0, i, j;
    uint16_t d102_id = 0, d100_id = 0;
    NdEthHeader h;
    const uint8_t *d, *s, *p;
    size_t pl;

    /* The two link ids, from the first frame each way. */
    for (i = 0; i < N_VECTORS && (d102_id == 0u || d100_id == 0u); i++)
    {
        size_t n = vector(i, f, sizeof f);
        CHECK(ndeth_frame_parse(f, n, &d, &s, &p, &pl));
        CHECK(ndeth_header_parse(p, pl, &h));
        if (memcmp(s, D102_MAC, NDETH_MAC_LEN) == 0)
        {
            d102_id = h.own_link_id;
        }
        else
        {
            d100_id = h.own_link_id;
        }
    }
    CHECK_EQ(d102_id, 0x2143);
    CHECK_EQ(d100_id, 0x2D18);

    make_link(102, d102_id, 0);
    for (i = 0; i < N_VECTORS; i++)
    {
        size_t n = vector(i, f, sizeof f);
        unsigned sent_before = s_sink.count, infos_before = s_sink.infos;
        if (memcmp(f + NDETH_MAC_LEN, D102_MAC, NDETH_MAC_LEN) == 0)
        {
            continue;
        }
        CHECK(ndeth_frame_parse(f, n, &d, &s, &p, &pl));
        CHECK(ndeth_header_parse(p, pl, &h));
        CHECK_EQ(s_ops.ops->rx_frame(s_ops.self, f, n, 0), XMSG_OK);
        if (h.kind != NDETH_KIND_DATA)
        {
            CHECK_EQ(s_sink.count, sent_before); /* an acknowledgement is not acknowledged */
            continue;
        }
        n_data++;
        /* One acknowledgement: sequence + 1, D100's id first, ours second, trailing 0. */
        CHECK_EQ(s_sink.count, sent_before + 1u);
        {
            NdEthHeader a = sent_header(-1);
            CHECK_EQ(a.kind, NDETH_KIND_ACKNOWLEDGE);
            CHECK_EQ(a.sequence, ndeth_next_sequence(h.sequence));
            CHECK_EQ(a.dest_link_id, d100_id);
            CHECK_EQ(a.own_link_id, d102_id);
            CHECK_EQ(a.trailing, 0);
            if (n_our < sizeof our_acks)
            {
                our_acks[n_our++] = a.sequence;
            }
        }
        /* The datagram, intact. */
        CHECK_EQ(s_sink.infos, infos_before + 1u);
        CHECK_EQ(s_sink.info_len, h.trailing);
        CHECK(memcmp(s_sink.info, p + NDETH_HDR_LEN, h.trailing) == 0);
    }
    CHECK_EQ(n_data, 99);
    CHECK_EQ(s_link.stats.duplicate_data_frames_received, 0);
    CHECK_EQ(s_link.stats.unknown_kinds_received, 0);
    CHECK_EQ(s_sink.seen, s_sink.done);
    CHECK_EQ(s_ops.ops->peer_node(s_ops.self), 100);

    /* Every acknowledgement the real D102 sent is among ours, in order. */
    j = 0;
    for (i = 0; i < N_VECTORS; i++)
    {
        size_t n = vector(i, f, sizeof f);
        if (memcmp(f + NDETH_MAC_LEN, D102_MAC, NDETH_MAC_LEN) != 0)
        {
            continue;
        }
        CHECK(ndeth_frame_parse(f, n, &d, &s, &p, &pl));
        CHECK(ndeth_header_parse(p, pl, &h));
        if (h.kind != NDETH_KIND_ACKNOWLEDGE)
        {
            continue;
        }
        while (j < n_our && our_acks[j] != h.sequence)
        {
            j++;
        }
        CHECK(j < n_our);
        j++;
    }
}

/* Neither machine ever had more frames out than NDETH_SEND_WINDOW (RetroIO
 * NdLinkCaptureConformanceTests, on this part of the capture). */
static void neither_machine_goes_wider_than_the_window(void)
{
    static uint8_t f[NDETH_MAX_FRAME];
    int sent[2] = {-1, -1}, acked[2] = {-1, -1};
    unsigned i, worst = 0;
    for (i = 0; i < N_VECTORS; i++)
    {
        const uint8_t *d, *s, *p;
        size_t pl, n = vector(i, f, sizeof f);
        NdEthHeader h;
        int me;
        CHECK(ndeth_frame_parse(f, n, &d, &s, &p, &pl));
        CHECK(ndeth_header_parse(p, pl, &h));
        me = (memcmp(s, D102_MAC, NDETH_MAC_LEN) == 0) ? 1 : 0;
        if (h.kind == NDETH_KIND_DATA)
        {
            sent[me] = h.sequence;
        }
        else if (h.kind == NDETH_KIND_ACKNOWLEDGE)
        {
            acked[1 - me] = h.sequence; /* an acknowledgement is about the other side */
        }
        for (me = 0; me < 2; me++)
        {
            if (sent[me] >= 0 && acked[me] >= 0)
            {
                unsigned backlog = (unsigned)((sent[me] + 1 - acked[me] + (int)NDETH_SEQ_MODULUS) %
                                              (int)NDETH_SEQ_MODULUS);
                CHECK(backlog <= NDETH_SEND_WINDOW);
                worst = (backlog > worst) ? backlog : worst;
            }
        }
    }
    CHECK(worst >= 1u);
}

/* ---- behaviour (RetroIO NdLinkLayerTests, NdLinkReopenTests) ------------------------------- */

static const uint8_t DG[] = {0x21, 0x13, 0x00, 0x19};

static void learn_from_ack(uint16_t local_id, uint16_t peer_id, uint8_t seq)
{
    uint8_t f[64];
    size_t n = peer_frame(100, 102, NDETH_KIND_ACKNOWLEDGE, seq, local_id, peer_id, 0, NULL, 0, f,
                          sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
}

static void send_is_refused_until_the_peer_is_known(void)
{
    make_link(102, 0x036B, 0);
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_ESTATE);
    CHECK_EQ(s_sink.count, 0);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_NO_PEER);
}

/* The first acknowledgement places us: a peer expecting 0x31 gets our one frame again there. */
static void the_peers_first_acknowledgement_teaches_our_sequence(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x036B, 0);
    n = peer_frame(100, 102, NDETH_KIND_DATA, 0x10, 0x036B, 0x016B, sizeof DG, DG, sizeof DG, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_sink.last_state, NDETH_STATE_UP);
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_OK);
    CHECK_EQ(sent_header(-1).sequence, 0);
    /* Window of one until placed: the second waits. */
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_EAGAIN);
    learn_from_ack(0x036B, 0x016B, 0x31);
    /* Resent at 0x31, then the queued one at 0x32 (window now 6). */
    CHECK_EQ(sent_header((int)s_sink.count - 2).sequence, 0x31);
    CHECK_EQ(sent_header(-1).sequence, 0x32);
    CHECK_EQ(xmsg_link_ndeth_window(&s_link), NDETH_SEND_WINDOW);
}

static void sending_stops_at_the_window_and_resumes_on_acknowledgement(void)
{
    unsigned i;
    make_link(102, 0x036B, 0);
    learn_from_ack(0x036B, 0x016B, 0x00); /* placed, in step */
    for (i = 0; i < NDETH_SEND_WINDOW; i++)
    {
        CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_OK);
    }
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_EAGAIN);
    CHECK_EQ(xmsg_link_ndeth_outstanding(&s_link), NDETH_SEND_WINDOW);
    learn_from_ack(0x036B, 0x016B, 0x01);
    CHECK_EQ(sent_header(-1).sequence, NDETH_SEND_WINDOW);
    /* A repeated, older acknowledgement does not reopen the window, and is counted as stale. */
    learn_from_ack(0x036B, 0x016B, 0x00);
    CHECK_EQ(s_link.stats.stale_acknowledgements, 1);
    CHECK_EQ(xmsg_link_ndeth_outstanding(&s_link), NDETH_SEND_WINDOW);
}

static void a_repeated_frame_is_counted_acknowledged_and_still_delivered(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x036B, 0);
    n = peer_frame(100, 102, NDETH_KIND_DATA, 0x05, 0x036B, 0x016B, sizeof DG, DG, sizeof DG, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_link.stats.duplicate_data_frames_received, 1);
    CHECK_EQ(s_sink.count, 2);
    CHECK_EQ(s_sink.infos, 2);
    CHECK_EQ(sent_header(-1).sequence, 0x06);
}

static void own_frames_and_frames_for_others_are_ignored(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x036B, 0);
    n = peer_frame(102, 102, NDETH_KIND_DATA, 1, 1, 2, sizeof DG, DG, sizeof DG, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_EPROTO); /* looped back */
    n = peer_frame(100, 103, NDETH_KIND_DATA, 1, 1, 2, sizeof DG, DG, sizeof DG, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_EPROTO); /* for system 103 */
    CHECK_EQ(s_sink.count, 0);
    CHECK_EQ(s_sink.infos, 0);
}

static void an_unknown_kind_is_counted(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x036B, 0);
    n = peer_frame(100, 102, 0x4F, 1, 0x036B, 0x016B, 0, NULL, 0, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_link.stats.unknown_kinds_received, 1);
    CHECK_EQ(s_sink.count, 0);
}

/* A connection request is confirmed with 1F: its sequence, the requester's id first, ours second,
 * our system number (D100 accepted exactly this on 2026-08-27). */
static void a_connection_request_is_confirmed(void)
{
    uint8_t f[64];
    size_t n;
    NdEthHeader cc;
    make_link(19999, 0x048C, 0);
    n = peer_frame(100, 19999, NDETH_KIND_CONNECTION_REQUEST, 0x79, 0x0000, 0x048D, 100, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    cc = sent_header(-1);
    CHECK_EQ(cc.kind, NDETH_KIND_CONNECTION_CONFIRM);
    CHECK_EQ(cc.sequence, 0x79);
    CHECK_EQ(cc.dest_link_id, 0x048D);
    CHECK_EQ(cc.own_link_id, 0x048C);
    CHECK_EQ(cc.trailing, 19999);
    CHECK_EQ(s_link.stats.connection_confirms_sent, 1);
}

/* The whole reopen of 2026-11-21: 60 / 7F / 0F / 1F, data held until the confirm. */
static void reopen_sends_the_captured_sequence(void)
{
    uint8_t f[64];
    size_t n;
    NdEthHeader h;
    uint16_t new_id;
    make_link(102, 0x036B, 0);
    learn_from_ack(0x036B, 0x016B, 0x07);
    CHECK_EQ(s_link.peer_link_id, 0x016B);

    xmsg_link_ndeth_reopen(&s_link, 100);
    h = sent_header(-1);
    CHECK_EQ(h.kind, NDETH_KIND_DISCONNECT_REQUEST_60);
    CHECK_EQ(h.sequence, NDETH_REOPEN_DISCONNECT_SEQUENCE);
    CHECK_EQ(h.dest_link_id, 0x016B);
    CHECK_EQ(h.own_link_id, 0x036B);
    CHECK_EQ(h.trailing, NDETH_REOPEN_DISCONNECT_TRAILING);
    CHECK_EQ(s_sink.last_state, NDETH_STATE_REOPENING);

    /* Nothing goes out while the connection is replaced. */
    {
        unsigned before = s_sink.count;
        CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_EAGAIN);
        CHECK_EQ(s_sink.count, before);
    }

    n = peer_frame(100, 102, NDETH_KIND_DISCONNECT_CONFIRM_7F, 0x03, 0x036B, 0x016B, 0, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    h = sent_header(-1);
    CHECK_EQ(h.kind, NDETH_KIND_CONNECTION_REQUEST);
    CHECK_EQ(h.sequence, 0);
    CHECK_EQ(h.dest_link_id, 0);
    CHECK(h.own_link_id != 0x036B);
    CHECK_EQ(h.trailing, 102);
    new_id = h.own_link_id;

    n = peer_frame(100, 102, NDETH_KIND_CONNECTION_CONFIRM, 0x04, new_id, 0x016C, 100, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_sink.last_state, NDETH_STATE_UP);
    CHECK_EQ(s_link.peer_link_id, 0x016C);
    h = sent_header(-1);
    CHECK_EQ(h.kind, NDETH_KIND_DATA);
    CHECK_EQ(h.sequence, 0);
    CHECK_EQ(h.dest_link_id, 0x016C);
    CHECK_EQ(h.own_link_id, new_id);
}

static void disconnect_request_60_is_confirmed_with_7f(void)
{
    uint8_t f[64];
    size_t n;
    NdEthHeader h;
    make_link(102, 0x036B, 0);
    learn_from_ack(0x036B, 0x016B, 0x07);
    n = peer_frame(100, 102, NDETH_KIND_DISCONNECT_REQUEST_60, 0x03, 0x036B, 0x016B, 0x0001, NULL,
                   0, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    h = sent_header(-1);
    CHECK_EQ(h.kind, NDETH_KIND_DISCONNECT_CONFIRM_7F);
    CHECK_EQ(h.sequence, 0x03);
    CHECK_EQ(h.dest_link_id, 0x016B);
    CHECK_EQ(h.own_link_id, 0x036B);
    CHECK_EQ(h.trailing, 0);
    CHECK_EQ(s_link.stats.disconnect_confirms_sent, 1);
}

/* Refused with 6F: confirmed and asked once more, then given up so the queue is not held. */
static void a_refused_connection_request_is_tried_once_more(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x036B, 0);
    xmsg_link_ndeth_reopen(&s_link, 100);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_REQUEST);
    n = peer_frame(100, 102, NDETH_KIND_DISCONNECT_REQUEST_NS, 0x26, 0x0001, 0x0000, 0x0105, NULL,
                   0, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_REQUEST);
    CHECK_EQ(sent_header((int)s_sink.count - 2).kind, NDETH_KIND_DISCONNECT_CONFIRM_7F);
    CHECK_EQ(s_link.reopen != 0, 1);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_link.reopen, 0);
}

/* Our request reached nobody; the peer's own request, confirmed, is the connection. */
static void the_peers_request_opens_the_connection_during_our_reopen(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x036B, 100);
    CHECK_EQ(s_ops.ops->start(s_ops.self, 0), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_REQUEST);
    n = peer_frame(100, 102, NDETH_KIND_CONNECTION_REQUEST, 0x00, 0x0000, 0x016C, 100, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_CONFIRM);
    CHECK_EQ(s_sink.last_state, NDETH_STATE_UP);
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_DATA);
    CHECK_EQ(sent_header(-1).dest_link_id, 0x016C);
}

/* MEASURED 2026-12-19 on a private nd100x (SINTRAN K, COSMOS on Ethernet, system 100): each of
 * our connection requests was answered with a disconnect request 60 (second id 0x01D4, trailing
 * 1). No connection exists then, so the link must not say UP: REOPENING while it asks again,
 * NO_PEER once it has given up. It said UP after the first 60. */
static void a_refused_connection_request_is_not_up(void)
{
    uint8_t f[64];
    size_t n;
    uint16_t id;
    make_link(102, 0x2143, 100);
    CHECK_EQ(s_ops.ops->start(s_ops.self, 0), XMSG_OK);
    id = sent_header(-1).own_link_id;
    n = peer_frame(100, 102, NDETH_KIND_DISCONNECT_REQUEST_60, 0x00, id, 0x01D4, 0x0001, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_REQUEST);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_REOPENING);
    id = sent_header(-1).own_link_id;
    n = peer_frame(100, 102, NDETH_KIND_DISCONNECT_REQUEST_60, 0x00, id, 0x01D5, 0x0001, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_NO_PEER);
    CHECK(s_sink.last_state != NDETH_STATE_UP);
    /* A 60 on a connection that stood ends it: not UP either. */
    make_link(102, 0x036B, 0);
    learn_from_ack(0x036B, 0x016B, 0x00);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_UP);
    n = peer_frame(100, 102, NDETH_KIND_DISCONNECT_REQUEST_60, 0x03, 0x036B, 0x016B, 0x0001, NULL,
                   0, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_NO_PEER);
    /* The peer's own request, confirmed, is a connection: UP. */
    n = peer_frame(100, 102, NDETH_KIND_CONNECTION_REQUEST, 0x00, 0x0000, 0x0212, 100, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_UP);
}

/* A new connection counts from 0 on both sides: MEASURED in the 2026-11-21 capture (RetroIO
 * DOC/captures/2026-11-21-xmsg-restart-d102-over-ethernet-hub.pcap, frames 122-126: after
 * 0F/1F the first data frames each way carry sequence 0), and on 2026-12-19 the private nd100x's
 * first data frame on the connection it opened carried 0. Our first frame on that connection
 * went out with 1, because one frame had been spent before, and was never acknowledged. */
static void the_peers_request_starts_our_count_at_zero(void)
{
    uint8_t f[64];
    size_t n;
    make_link(102, 0x2145, 0);
    learn_from_ack(0x2145, 0x0211, 0x00);
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_OK);
    CHECK_EQ(sent_header(-1).sequence, 0);
    n = peer_frame(100, 102, NDETH_KIND_CONNECTION_REQUEST, 0x00, 0x0000, 0x0212, 100, NULL, 0, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_CONFIRM);
    /* The peer's first data frame, sequence 0, is new, not a repeat. */
    n = peer_frame(100, 102, NDETH_KIND_DATA, 0x00, 0x2145, 0x0212, sizeof DG, DG, sizeof DG, f,
                   sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, 0), XMSG_OK);
    CHECK_EQ(s_link.stats.duplicate_data_frames_received, 0);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_ACKNOWLEDGE);
    CHECK_EQ(sent_header(-1).sequence, 0x01);
    CHECK_EQ(xmsg_link_ndeth_send(&s_link, DG, sizeof DG), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_DATA);
    CHECK_EQ(sent_header(-1).sequence, 0);
    CHECK_EQ(sent_header(-1).dest_link_id, 0x0212);
}

/* The link table: reserve / commit go out as a data frame; bytes are refused. */
static void the_link_table_carries_a_datagram(void)
{
    uint8_t *buf = NULL;
    size_t cap = 0;
    make_link(102, 0x036B, 0);
    CHECK_EQ(s_ops.ops->free_slots(s_ops.self), 0);
    learn_from_ack(0x036B, 0x016B, 0x00);
    CHECK_EQ(s_ops.ops->free_slots(s_ops.self), (int)NDETH_MAX_QUEUED);
    CHECK_EQ(s_ops.ops->reserve(s_ops.self, &buf, &cap), XMSG_OK);
    CHECK(cap >= sizeof DG);
    memcpy(buf, DG, sizeof DG);
    CHECK_EQ(s_ops.ops->commit(s_ops.self, sizeof DG, 0), XMSG_OK);
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_DATA);
    CHECK_EQ(sent_header(-1).trailing, sizeof DG);
    CHECK_EQ(s_ops.ops->rx_bytes(s_ops.self, DG, sizeof DG, 0), XMSG_ESTATE);
    CHECK_EQ(s_ops.ops->push(s_ops.self, 0), 0);
}

/* MEASURED 2026-12-19, private hub, SINTRAN K (system 100) asking for a system that was not there
 * yet (two boots; the second recorded in full, frames 1-66): every request goes out eleven times,
 * the same link id each time, 141-362 ms apart; the bursts start 15, 30, 60, 120 and 240 s after
 * each other, each with the link id one up. Here: eleven sends 200 ms apart (inside the measured
 * spread; SINTRAN's own timer is NOT known) and a burst every 15 s, doubling to 240 s. A confirm
 * ends it. Counts are taken from the sink's total, the frames from its last ones. */
static unsigned requests_in_sink(uint16_t id)
{
    unsigned n = 0;
    for (unsigned i = (s_sink.count > MAX_SENT) ? s_sink.count - MAX_SENT : 0u; i < s_sink.count;
         i++)
    {
        NdEthHeader h = sent_header((int)i);
        if (h.kind == NDETH_KIND_CONNECTION_REQUEST && h.own_link_id == id)
        {
            n++;
        }
    }
    return n;
}

static void tick_to(uint32_t *t, uint32_t end)
{
    while (*t < end)
    {
        *t += 50u;
        (void)s_ops.ops->tick(s_ops.self, *t);
    }
}

static void our_request_is_repeated_like_sintrans(void)
{
    uint8_t f[64];
    size_t n;
    uint32_t t = 0;
    uint16_t id;
    unsigned before;
    make_link(102, 0x2143, 100);
    CHECK_EQ(s_ops.ops->start(s_ops.self, 0), XMSG_OK);
    id = sent_header(-1).own_link_id;
    CHECK_EQ(s_sink.count, 1u);
    tick_to(&t, 1000u);
    CHECK_EQ(s_sink.count, 6u); /* 0, 200, 400, 600, 800, 1000 ms */
    tick_to(&t, 14900u);
    CHECK_EQ(s_sink.count, 11u); /* the burst ends at eleven */
    CHECK_EQ(requests_in_sink(id), 11u);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_REOPENING);
    tick_to(&t, 15100u);
    CHECK_EQ(s_sink.count, 12u); /* the next burst, the next link id */
    CHECK_EQ(sent_header(-1).own_link_id, (uint16_t)(id + 1u));
    CHECK_EQ(sent_header(-1).kind, NDETH_KIND_CONNECTION_REQUEST);
    tick_to(&t, 44900u);
    CHECK_EQ(s_sink.count, 22u);
    tick_to(&t, 45100u); /* 30 s after the second burst */
    CHECK_EQ(s_sink.count, 23u);
    CHECK_EQ(sent_header(-1).own_link_id, (uint16_t)(id + 2u));
    /* The peer confirms the request now out: no more requests. */
    n = peer_frame(100, 102, NDETH_KIND_CONNECTION_CONFIRM, 0x00, (uint16_t)(id + 2u), 0x03EA, 100,
                   NULL, 0, f, sizeof f);
    CHECK_EQ(xmsg_link_ndeth_rx(&s_link, f, n, t), XMSG_OK);
    CHECK_EQ(s_ops.ops->state(s_ops.self), NDETH_STATE_UP);
    before = s_sink.count;
    tick_to(&t, 400000u);
    CHECK_EQ(s_sink.count, before);
}

int main(void)
{
    mac_is_the_system_number_low_byte_first();
    sequence_wraps_in_seven_bits();
    dix_foreign_sap_and_short_frames_are_not_ours();
    captured_d102_frames_rebuild_exactly();
    the_link_takes_d100s_side_of_the_read();
    neither_machine_goes_wider_than_the_window();
    send_is_refused_until_the_peer_is_known();
    the_peers_first_acknowledgement_teaches_our_sequence();
    sending_stops_at_the_window_and_resumes_on_acknowledgement();
    a_repeated_frame_is_counted_acknowledged_and_still_delivered();
    own_frames_and_frames_for_others_are_ignored();
    an_unknown_kind_is_counted();
    a_connection_request_is_confirmed();
    reopen_sends_the_captured_sequence();
    disconnect_request_60_is_confirmed_with_7f();
    a_refused_connection_request_is_tried_once_more();
    the_peers_request_opens_the_connection_during_our_reopen();
    a_refused_connection_request_is_not_up();
    our_request_is_repeated_like_sintrans();
    the_peers_request_starts_our_count_at_zero();
    the_link_table_carries_a_datagram();
    TEST_DONE();
}

/*
 * test_reth.c - RETH (whole Ethernet frames over TCP) and a node on the ND Ethernet link.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * 1. The reader: the hello, the length prefix, frames cut at every byte, and the two ways a stream
 *    is refused (wrong magic, a length of 0 or over 2048), as RetroIO's TcpEthernetBackend.cs does.
 * 2. Every frame of a captured D100/D102 COSMOS file read (vectors/ndeth_read_d100_d102.h) goes
 *    through a real TCP connection and must come out byte for byte, in order.
 * 3. Two nodes on the ND Ethernet link over RETH: node 100 opens a connection to 102 (the reopen
 *    a restarted SINTRAN sends), both settle, a port-0 letter arrives and is acknowledged.
 */
#include "libxmsg/xmsg/xmsg_node.h"
#include "libxmsg_tcp/xmsg_reth.h"
#include "vectors/ndeth_read_d100_d102.h"

#include "test_util.h"

#ifdef _WIN32
#include <windows.h>
static void sleep_ms(unsigned ms)
{
    Sleep(ms);
}
#else
#include <unistd.h>
static void sleep_ms(unsigned ms)
{
    usleep(ms * 1000u);
}
#endif

#define FRAME_COUNT (sizeof k_ndeth_read_frames / sizeof k_ndeth_read_frames[0])

/* ---- frames a reader hands back ---------------------------------------------------------- */

typedef struct Got
{
    unsigned count;
    size_t total;
    size_t last_len;
    uint8_t last[XMSG_RETH_MAX_FRAME];
    unsigned mismatches; /**< frames that differ from the capture at the same place */
    bool compare;        /**< compare each frame with k_ndeth_read_frames[count] */
} Got;

static void on_got(void *ctx, const uint8_t *frame, size_t len)
{
    Got *g = (Got *)ctx;
    if (g->compare)
    {
        uint8_t want[XMSG_RETH_MAX_FRAME];
        int n = (g->count < FRAME_COUNT)
                    ? test_hex_to_bytes(k_ndeth_read_frames[g->count].hex, want, sizeof want)
                    : -1;
        if (n < 0 || (size_t)n != len || memcmp(want, frame, len) != 0)
        {
            g->mismatches++;
        }
    }
    g->count++;
    g->total += len;
    g->last_len = len;
    memcpy(g->last, frame, len);
}

static Got s_got;

static void reader_takes_hello_then_frames(void)
{
    XmsgRethReader r;
    /* "RETH" 01, then a 3-byte frame, then a 1-byte frame, fed one byte at a time. */
    static const uint8_t stream[] = {0x52, 0x45, 0x54, 0x48, 0x01, 0x00, 0x03,
                                     0xAA, 0xBB, 0xCC, 0x00, 0x01, 0x7E};
    memset(&s_got, 0, sizeof s_got);
    xmsg_reth_reader_init(&r);
    CHECK(!xmsg_reth_reader_greeted(&r));
    for (size_t i = 0; i < sizeof stream; i++)
    {
        CHECK_EQ(xmsg_reth_reader_feed(&r, stream + i, 1, on_got, &s_got), XMSG_OK);
        if (i == 4)
        {
            CHECK(xmsg_reth_reader_greeted(&r));
            CHECK_EQ(s_got.count, 0);
        }
        if (i == 9)
        {
            CHECK_EQ(s_got.count, 1);
            CHECK_BYTES(s_got.last, s_got.last_len, "AA BB CC");
        }
    }
    CHECK_EQ(s_got.count, 2);
    CHECK_BYTES(s_got.last, s_got.last_len, "7E");

    /* The same stream in one piece gives the same two frames. */
    memset(&s_got, 0, sizeof s_got);
    xmsg_reth_reader_init(&r);
    CHECK_EQ(xmsg_reth_reader_feed(&r, stream, sizeof stream, on_got, &s_got), XMSG_OK);
    CHECK_EQ(s_got.count, 2);

    /* A version byte other than 1 is let through: RetroIO checks only the magic. */
    static const uint8_t v2[] = {0x52, 0x45, 0x54, 0x48, 0x02};
    xmsg_reth_reader_init(&r);
    CHECK_EQ(xmsg_reth_reader_feed(&r, v2, sizeof v2, on_got, &s_got), XMSG_OK);
    CHECK(xmsg_reth_reader_greeted(&r));
}

static void reader_refuses_what_is_not_reth(void)
{
    XmsgRethReader r;
    static const uint8_t wrong_magic[] = {0x52, 0x45, 0x54, 0x58, 0x01};
    static const uint8_t zero_len[] = {0x52, 0x45, 0x54, 0x48, 0x01, 0x00, 0x00};
    static const uint8_t long_len[] = {0x52, 0x45, 0x54, 0x48, 0x01, 0x08, 0x01}; /* 2049 */
    static const uint8_t max_len[] = {0x52, 0x45, 0x54, 0x48, 0x01, 0x08, 0x00};  /* 2048 */
    uint8_t byte = 0;

    memset(&s_got, 0, sizeof s_got);
    xmsg_reth_reader_init(&r);
    CHECK_EQ(xmsg_reth_reader_feed(&r, wrong_magic, sizeof wrong_magic, on_got, &s_got),
             XMSG_EPROTO);
    CHECK(!xmsg_reth_reader_greeted(&r));
    /* Once refused, always refused. */
    CHECK_EQ(xmsg_reth_reader_feed(&r, &byte, 1, on_got, &s_got), XMSG_EPROTO);

    xmsg_reth_reader_init(&r);
    CHECK_EQ(xmsg_reth_reader_feed(&r, zero_len, sizeof zero_len, on_got, &s_got), XMSG_EPROTO);
    xmsg_reth_reader_init(&r);
    CHECK_EQ(xmsg_reth_reader_feed(&r, long_len, sizeof long_len, on_got, &s_got), XMSG_EPROTO);
    xmsg_reth_reader_init(&r);
    CHECK_EQ(xmsg_reth_reader_feed(&r, max_len, sizeof max_len, on_got, &s_got), XMSG_OK);
    CHECK_EQ(s_got.count, 0);

    CHECK_EQ(xmsg_reth_reader_feed(NULL, &byte, 1, on_got, &s_got), XMSG_EINVAL);
    CHECK_EQ(xmsg_reth_reader_feed(&r, &byte, 1, NULL, &s_got), XMSG_EINVAL);
}

/* ---- two ends of one TCP connection ----------------------------------------------------- */

static XmsgTcp s_listen_side;
static XmsgTcp s_dial_side;
static XmsgReth s_reth_a;
static XmsgReth s_reth_b;

static bool connect_pair(void)
{
    xmsg_tcp_init(&s_listen_side);
    xmsg_tcp_init(&s_dial_side);
    CHECK_EQ(xmsg_tcp_listen(&s_listen_side, NULL, 0), XMSG_OK);
    uint16_t port = xmsg_tcp_listen_port(&s_listen_side);
    CHECK(port != 0);
    CHECK_EQ(xmsg_tcp_connect(&s_dial_side, "127.0.0.1", port), XMSG_OK);
    int got = 0;
    for (int i = 0; i < 1000 && got == 0; i++)
    {
        got = xmsg_tcp_accept(&s_listen_side);
        sleep_ms(1);
    }
    CHECK_EQ(got, 1);
    CHECK_EQ(xmsg_reth_start(&s_reth_a, &s_listen_side), XMSG_OK);
    CHECK_EQ(xmsg_reth_start(&s_reth_b, &s_dial_side), XMSG_OK);
    return got == 1;
}

static void close_pair(void)
{
    xmsg_tcp_close(&s_dial_side);
    xmsg_tcp_close(&s_listen_side);
}

static void captured_frames_cross_tcp_unchanged(void)
{
    uint8_t frame[XMSG_RETH_MAX_FRAME];
    size_t sent = 0;
    Got ignore;

    if (!connect_pair())
    {
        return;
    }
    memset(&s_got, 0, sizeof s_got);
    s_got.compare = true;
    memset(&ignore, 0, sizeof ignore);
    for (size_t i = 0; i < FRAME_COUNT; i++)
    {
        int n = test_hex_to_bytes(k_ndeth_read_frames[i].hex, frame, sizeof frame);
        CHECK(n > 0);
        CHECK_EQ(xmsg_reth_send(&s_reth_a, frame, (size_t)n), n);
        sent += (size_t)n;
        /* Let the other side read now and then, so the send buffer never fills. */
        if (i % 16u == 15u)
        {
            CHECK_EQ(xmsg_reth_poll(&s_reth_b, on_got, &s_got), XMSG_OK);
            CHECK_EQ(xmsg_reth_poll(&s_reth_a, on_got, &ignore), XMSG_OK);
        }
    }
    for (int pass = 0; pass < 2000 && s_got.count < FRAME_COUNT; pass++)
    {
        CHECK_EQ(xmsg_reth_poll(&s_reth_a, on_got, &ignore), XMSG_OK);
        CHECK_EQ(xmsg_reth_poll(&s_reth_b, on_got, &s_got), XMSG_OK);
        sleep_ms(1);
    }
    CHECK_EQ(s_got.count, FRAME_COUNT);
    CHECK_EQ(s_got.total, sent);
    CHECK_EQ(s_got.mismatches, 0);
    CHECK(xmsg_reth_reader_greeted(&s_reth_b.reader));
    CHECK(xmsg_reth_reader_greeted(&s_reth_a.reader));
    CHECK_EQ(ignore.count, 0);

    /* Lengths RETH can not carry are refused before anything is sent. */
    CHECK_EQ(xmsg_reth_send(&s_reth_a, frame, 0), XMSG_EINVAL);
    CHECK_EQ(xmsg_reth_send(&s_reth_a, frame, XMSG_RETH_MAX_FRAME + 1u), XMSG_EINVAL);

    /* The far end closes: the next poll says so. */
    xmsg_tcp_disconnect(&s_dial_side);
    int rc = XMSG_OK;
    for (int pass = 0; pass < 1000 && rc == XMSG_OK; pass++)
    {
        rc = xmsg_reth_poll(&s_reth_a, on_got, &ignore);
        sleep_ms(1);
    }
    CHECK_EQ(rc, XMSG_EIO);
    CHECK_EQ(xmsg_reth_send(&s_reth_a, frame, 10), XMSG_ESTATE);
    close_pair();
}

/* ---- two nodes on the Ethernet link ------------------------------------------------------ */

typedef struct End
{
    XmsgReth *reth;
    XmsgNode node;
    XmsgLinkNdEth eth;
    unsigned letters;
    size_t letter_len;
    uint8_t letter[16];
} End;

static End s_a;
static End s_b;
static uint32_t s_now = 1000;

static void on_letter(void *ctx, const XmsgDatagram *dg, uint32_t now_ms)
{
    End *e = (End *)ctx;
    (void)now_ms;
    e->letters++;
    e->letter_len = dg->body_len;
    if (dg->body_len <= sizeof e->letter)
    {
        memcpy(e->letter, dg->body, dg->body_len);
    }
}

static void on_frame(void *ctx, const uint8_t *frame, size_t len)
{
    End *e = (End *)ctx;
    (void)xmsg_node_feed_frame(&e->node, frame, len, s_now);
}

static void node_start(End *e, XmsgReth *reth, uint16_t system, uint16_t link_id, uint16_t peer)
{
    XmsgNodeConfig cfg;
    XmsgPorts ports;
    XmsgNodeCallbacks cb;
    NdEthTransport t = xmsg_reth_transport(reth);
    e->reth = reth;
    xmsg_node_config_default(&cfg, system);
    /* The HDLC settle time must not hold an Ethernet node back: a real machine that confirmed a
     * connection drops it unless data follows at once (MEASURED 2026-12-19 on a private nd100x:
     * ten 1F repeats ~230 ms apart, each restarting our 500 ms settle, then a 60; in RetroIO's
     * 2026-11-21 capture D102's first data frame came 4 ms after D100's 1F). */
    cfg.settle_ms = 3600000u;
    memset(&ports, 0, sizeof ports);
    memset(&cb, 0, sizeof cb);
    cb.ctx = e;
    cb.on_letter = on_letter;
    CHECK_EQ(xmsg_node_init_ndeth(&e->node, &cfg, &ports, &cb, &e->eth, link_id, peer, &t),
             XMSG_OK);
}

static void pump_one(End *e)
{
    CHECK_EQ(xmsg_reth_poll(e->reth, on_frame, e), XMSG_OK);
    (void)xmsg_node_tick(&e->node, s_now);
}

static bool pump_until(bool (*done)(void))
{
    for (int pass = 0; pass < 2000; pass++)
    {
        pump_one(&s_a);
        pump_one(&s_b);
        if (done())
        {
            return true;
        }
        s_now += 10;
        sleep_ms(1);
    }
    return false;
}

static bool both_ready(void)
{
    return xmsg_node_is_ready(&s_a.node) && xmsg_node_is_ready(&s_b.node);
}

static bool letter_arrived_and_acked(void)
{
    return s_b.letters > 0 && s_a.node.stats.acks_received > 0;
}

static void two_nodes_on_ethernet_over_reth(void)
{
    XmsgNodeConfig cfg;
    XmsgPorts ports;
    NdEthTransport t = xmsg_reth_transport(&s_reth_a);
    xmsg_node_config_default(&cfg, 100);
    memset(&ports, 0, sizeof ports);
    CHECK_EQ(xmsg_node_init_ndeth(&s_a.node, &cfg, &ports, NULL, NULL, 1, 102, &t), XMSG_EINVAL);
    CHECK_EQ(xmsg_node_init_ndeth(&s_a.node, &cfg, &ports, NULL, &s_a.eth, 0, 102, &t),
             XMSG_EINVAL);

    if (!connect_pair())
    {
        return;
    }
    /* Link ids as captured (D100 0x2D18, D102 0x2143); 100 opens, 102 waits. */
    node_start(&s_a, &s_reth_a, 100, 0x2D18, 102);
    node_start(&s_b, &s_reth_b, 102, 0x2143, 0);
    CHECK_EQ(xmsg_node_link_start(&s_b.node, s_now), XMSG_OK);
    CHECK_EQ(xmsg_node_link_start(&s_a.node, s_now), XMSG_OK);
    bool up = pump_until(both_ready);
    CHECK(up);
    if (!up)
    {
        close_pair(); /* nothing below can run without a link */
        return;
    }
    CHECK_EQ(s_a.eth.last_state, NDETH_STATE_UP);
    CHECK_EQ(s_b.eth.last_state, NDETH_STATE_UP);

    uint8_t *body;
    size_t cap;
    CHECK_EQ(xmsg_node_send_begin(&s_a.node, &body, &cap), XMSG_OK);
    memcpy(body, "HELLO!", 6);
    XmsgSubhdr sub = {XMSG_FF_SETUP, XMSG_ROLE_FORWARDED_LETTER, 102, 0, 0, 0x0081, 6};
    CHECK_EQ(xmsg_node_send_commit(&s_a.node, 102, &sub, 6, s_now, NULL), XMSG_OK);
    CHECK(pump_until(letter_arrived_and_acked));
    CHECK_EQ(s_b.letter_len, 6);
    CHECK(memcmp(s_b.letter, "HELLO!", 6) == 0);
    close_pair();
}

int main(void)
{
    printf("[reth]\n");
    reader_takes_hello_then_frames();
    reader_refuses_what_is_not_reth();
    captured_frames_cross_tcp_unchanged();
    two_nodes_on_ethernet_over_reth();
    TEST_DONE();
}

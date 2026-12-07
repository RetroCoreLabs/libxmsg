/*
 * test_tcp.c - two nodes talk over the library's own TCP transport (xmsg_tcp).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Node 100 listens, node 102 dials, both on 127.0.0.1 with a port the system picks. The link must
 * come up and settle, a port-0 letter must arrive and be acknowledged, and a closed connection
 * must be reported to the other side.
 */
#include "libxmsg/xmsg/xmsg_node.h"
#include "libxmsg_tcp/xmsg_tcp.h"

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

typedef struct End
{
    XmsgTcp tcp;
    XmsgNode node;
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

static void node_start(End *e, uint16_t number)
{
    XmsgNodeConfig cfg;
    XmsgPorts ports;
    XmsgNodeCallbacks cb;
    xmsg_node_config_default(&cfg, number);
    memset(&ports, 0, sizeof ports);
    ports.transport = xmsg_tcp_port(&e->tcp);
    memset(&cb, 0, sizeof cb);
    cb.ctx = e;
    cb.on_letter = on_letter;
    CHECK_EQ(xmsg_node_init(&e->node, &cfg, &ports, &cb), XMSG_OK);
}

static void pump_one(End *e)
{
    uint8_t buffer[512];
    int n;
    while ((n = xmsg_tcp_recv(&e->tcp, buffer, sizeof buffer)) > 0)
    {
        CHECK_EQ(xmsg_node_feed(&e->node, buffer, (size_t)n, s_now), XMSG_OK);
    }
    (void)xmsg_node_tick(&e->node, s_now);
}

/* Run both ends until `done` says so; the node's clock moves 10 ms a pass. */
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
    return s_a.letters > 0 && s_b.node.stats.acks_received > 0;
}

static void wrong_calls_are_refused(void)
{
    XmsgTcp t;
    uint8_t byte;
    xmsg_tcp_init(&t);
    CHECK(!xmsg_tcp_connected(&t));
    CHECK_EQ(xmsg_tcp_listen_port(&t), 0);
    CHECK_EQ(xmsg_tcp_accept(&t), XMSG_ESTATE);
    CHECK_EQ(xmsg_tcp_recv(&t, &byte, 1), XMSG_ESTATE);
    CHECK_EQ(xmsg_tcp_connect(&t, NULL, 1), XMSG_EINVAL);
    CHECK_EQ(xmsg_tcp_connect(&t, "127.0.0.1", 0), XMSG_EINVAL);
    CHECK_EQ(xmsg_tcp_listen(&t, "not an address", 0), XMSG_EINVAL);
    XmsgTransportPort port = xmsg_tcp_port(&t);
    CHECK(port.write(port.ctx, &byte, 1) < 0);
    CHECK(port.line_speed == NULL);
    xmsg_tcp_close(&t);
}

static void two_nodes_over_tcp(void)
{
    xmsg_tcp_init(&s_a.tcp);
    xmsg_tcp_init(&s_b.tcp);
    CHECK_EQ(xmsg_tcp_listen(&s_a.tcp, NULL, 0), XMSG_OK);
    uint16_t port = xmsg_tcp_listen_port(&s_a.tcp);
    CHECK(port != 0);
    CHECK_EQ(xmsg_tcp_accept(&s_a.tcp), 0); /* nobody yet */
    CHECK_EQ(xmsg_tcp_connect(&s_b.tcp, "127.0.0.1", port), XMSG_OK);
    CHECK_EQ(xmsg_tcp_connect(&s_b.tcp, "127.0.0.1", port), XMSG_ESTATE);
    int got = 0;
    for (int i = 0; i < 1000 && got == 0; i++)
    {
        got = xmsg_tcp_accept(&s_a.tcp);
        sleep_ms(1);
    }
    CHECK_EQ(got, 1);

    node_start(&s_a, 100);
    node_start(&s_b, 102);
    CHECK_EQ(xmsg_node_link_start(&s_a.node, s_now), XMSG_OK);
    CHECK_EQ(xmsg_node_link_start(&s_b.node, s_now), XMSG_OK);
    CHECK(pump_until(both_ready));

    uint8_t *body;
    size_t cap;
    CHECK_EQ(xmsg_node_send_begin(&s_b.node, &body, &cap), XMSG_OK);
    memcpy(body, "HELLO!", 6);
    XmsgSubhdr sub = {XMSG_FF_SETUP, XMSG_ROLE_FORWARDED_LETTER, 100, 0, 0, 0x0081, 6};
    CHECK_EQ(xmsg_node_send_commit(&s_b.node, 100, &sub, 6, s_now, NULL), XMSG_OK);
    CHECK(pump_until(letter_arrived_and_acked));
    CHECK_EQ(s_a.letter_len, 6);
    CHECK(memcmp(s_a.letter, "HELLO!", 6) == 0);

    /* B goes away: A's next read says so, and A keeps listening. */
    xmsg_tcp_close(&s_b.tcp);
    uint8_t buffer[64];
    int n = 0;
    for (int i = 0; i < 1000 && n >= 0; i++)
    {
        n = xmsg_tcp_recv(&s_a.tcp, buffer, sizeof buffer);
        sleep_ms(1);
    }
    CHECK_EQ(n, XMSG_EIO);
    CHECK(!xmsg_tcp_connected(&s_a.tcp));
    CHECK_EQ(xmsg_tcp_listen_port(&s_a.tcp), port);
    xmsg_node_transport_lost(&s_a.node);
    CHECK(!xmsg_node_is_up(&s_a.node));
    xmsg_tcp_close(&s_a.tcp);

    /* Nothing listens on the port now. */
    xmsg_tcp_init(&s_b.tcp);
    CHECK_EQ(xmsg_tcp_connect(&s_b.tcp, "127.0.0.1", port), XMSG_EIO);
    xmsg_tcp_close(&s_b.tcp);
}

int main(void)
{
    printf("[tcp]\n");
    wrong_calls_are_refused();
    two_nodes_over_tcp();
    TEST_DONE();
}

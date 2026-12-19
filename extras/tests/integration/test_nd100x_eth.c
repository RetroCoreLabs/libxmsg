/*
 * test_nd100x_eth.c - a node on the ND Ethernet link, over RETH, against a running nd100x.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Needs an nd100x whose Ethernet II card listens for one RETH peer (controller.eth.0 net =
 * listen:PORT, or --eth0 listen:PORT) and a SINTRAN with COSMOS on that card. Environment:
 *   ND100X_ETH_HOST   host:port of the card (unset: SKIPPED, exit code 2)
 *   ND100X_PEER_NODE  the machine's system number (default 100)
 *   ND100X_OUR_NODE   our system number (default 102)
 *   ND100X_LINK_ID    our link id (default 0x2143, the id captured from D102)
 *   ND100X_WAIT_MS    how long to wait for each step (default 60000)
 *   ND100X_PEER_OPENS set: send no connection request, wait for the machine to open one
 *
 * What is checked: the RETH hello comes back; our connection request is answered and the link
 * reaches UP; the link settles; after a reachability request (xmsg_node_resync) to the machine,
 * a datagram comes from it and one of ours is acknowledged by it. Every frame is printed, so a failing run can be decoded
 * frame by frame.
 */
#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg/xmsg_node.h"
#include "libxmsg_tcp/xmsg_reth.h"

#include "test_util.h"

#include <stdlib.h>
#include <time.h>

static XmsgTcp s_tcp;
static XmsgReth s_reth;
static XmsgNode s_node;
static XmsgLinkNdEth s_eth;
static NdEthTransport s_inner;
static uint32_t s_t0;

static uint32_t now_ms(void)
{
    struct timespec ts;
    (void)clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
}

static void print_frame(const char *dir, const uint8_t *frame, size_t len)
{
    printf("  %s %6u", dir, (unsigned)(now_ms() - s_t0));
    for (size_t i = 0; i < len && i < 64; i++)
    {
        printf("%s%02X", (i == 0) ? " " : "", frame[i]);
    }
    printf("%s (%u)\n", len > 64 ? "..." : "", (unsigned)len);
}

static void log_sink(void *ctx, XmsgLogCategory category, XmsgLogLevel level, const char *line)
{
    (void)ctx;
    printf("  [%d/%d] %s\n", (int)category, (int)level, line);
}

/* Our frames, printed on the way out. */
static int traced_send(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    print_frame("TX", frame, len);
    return s_inner.send_frame(s_inner.ctx, frame, len);
}

static void on_frame(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    print_frame("RX", frame, len);
    (void)xmsg_node_feed_frame(&s_node, frame, len, now_ms());
}

static void on_link(void *ctx, LapbState state, bool up, bool ready, const char *reason)
{
    (void)ctx;
    printf("  link state %d up=%d ready=%d (%s)\n", (int)state, up ? 1 : 0, ready ? 1 : 0, reason);
}

static bool parse_host(const char *spec, char *host, size_t host_cap, uint16_t *port)
{
    const char *colon = strrchr(spec, ':');
    if (colon == NULL || (size_t)(colon - spec) >= host_cap)
    {
        return false;
    }
    memcpy(host, spec, (size_t)(colon - spec));
    host[colon - spec] = '\0';
    char *end = NULL;
    long p = strtol(colon + 1, &end, 10);
    if (end == colon + 1 || *end != '\0' || p < 1 || p > 65535)
    {
        return false;
    }
    *port = (uint16_t)p;
    return true;
}

static uint16_t env_number(const char *name, uint16_t dflt)
{
    const char *v = getenv(name);
    return (v != NULL && *v != '\0') ? (uint16_t)strtoul(v, NULL, 0) : dflt;
}

/* Run the line until `done` or `limit_ms` passes. */
static bool run_until(bool (*done)(void), uint32_t limit_ms)
{
    uint32_t start = now_ms();
    while (now_ms() - start < limit_ms)
    {
        if (xmsg_reth_poll(&s_reth, on_frame, NULL) != XMSG_OK)
        {
            printf("  the connection closed\n");
            return false;
        }
        (void)xmsg_node_tick(&s_node, now_ms());
        if (done())
        {
            return true;
        }
        struct timespec ts = {0, 5 * 1000000L};
        (void)nanosleep(&ts, NULL);
    }
    return false;
}

static bool greeted(void)
{
    return xmsg_reth_reader_greeted(&s_reth.reader);
}

static bool ready(void)
{
    return xmsg_node_is_ready(&s_node);
}

/* A datagram has come from the machine AND one of ours has been acknowledged by it. */
static bool answered(void)
{
    return s_node.stats.datagrams_in > 0 && s_eth.stats.acknowledgements_received > 0;
}

int main(void)
{
    const char *spec = getenv("ND100X_ETH_HOST");
    char host[128];
    uint16_t port = 0;
    printf("[nd100x_eth]\n");
    if (spec == NULL || !parse_host(spec, host, sizeof host, &port))
    {
        printf("SKIPPED: set ND100X_ETH_HOST=host:port\n");
        return 2;
    }
    uint16_t peer = env_number("ND100X_PEER_NODE", 100);
    uint16_t own = env_number("ND100X_OUR_NODE", 102);
    uint16_t link_id = env_number("ND100X_LINK_ID", 0x2143);
    uint32_t wait = env_number("ND100X_WAIT_MS", 60000);
    const bool peer_opens = getenv("ND100X_PEER_OPENS") != NULL;
    s_t0 = now_ms();

    xmsg_tcp_init(&s_tcp);
    CHECK_EQ(xmsg_tcp_connect(&s_tcp, host, port), XMSG_OK);
    CHECK_EQ(xmsg_reth_start(&s_reth, &s_tcp), XMSG_OK);

    XmsgNodeConfig cfg;
    XmsgPorts ports;
    XmsgNodeCallbacks cb;
    xmsg_node_config_default(&cfg, own);
    memset(&ports, 0, sizeof ports);
    ports.log.write = log_sink;
    memset(&cb, 0, sizeof cb);
    cb.link_state = on_link;
    s_inner = xmsg_reth_transport(&s_reth);
    NdEthTransport traced = {NULL, traced_send};
    CHECK_EQ(xmsg_node_init_ndeth(&s_node, &cfg, &ports, &cb, &s_eth, link_id,
                                  peer_opens ? 0u : peer, &traced),
             XMSG_OK);
    xmsg_log_set_level(XMSG_LOG_NODE, XMSG_LOG_DEBUG);

    CHECK(run_until(greeted, wait));
    printf("  RETH hello received\n");
    CHECK_EQ(xmsg_node_link_start(&s_node, now_ms()), XMSG_OK);
    CHECK(run_until(ready, wait));
    CHECK_EQ(s_eth.last_state, NDETH_STATE_UP);
    CHECK_EQ(xmsg_node_resync(&s_node, peer, now_ms()), XMSG_OK);
    CHECK(run_until(answered, wait));
    printf("  datagrams in %u out %u, acks in %u out %u, data frames in %u\n",
           (unsigned)s_node.stats.datagrams_in, (unsigned)s_node.stats.datagrams_out,
           (unsigned)s_node.stats.acks_received, (unsigned)s_node.stats.acks_sent,
           (unsigned)s_eth.stats.data_frames_received);
    xmsg_tcp_close(&s_tcp);
    TEST_DONE();
}

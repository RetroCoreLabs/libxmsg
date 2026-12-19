/*
 * test_nd100x_fa.c - read one file from a running SINTRAN machine with the libcosmos FA client.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Needs a machine on the line with XMSG and the COSMOS file server (*FA-SERVER) running, and a
 * link defined there for our node. Environment (the line, node and count file as in
 * test_nd100x_tad.c, see nd100x_line.h):
 *   ND100X_HDLC_HOST   host:port of the line (unset: SKIPPED, exit code 2)
 *   ND100X_ETH_HOST    instead of the HDLC line: host:port of an Ethernet segment that speaks
 *                      RETH (an nd100x card set to listen, or a RetroServer hub); the node then
 *                      runs on the ND Ethernet link (xmsg_node_init_ndeth) and opens a connection
 *                      to ND100X_PEER_SYSTEM. Our node number is then our system number.
 *   ND100X_LINK_ID     Ethernet only: our link id (default 0x2143)
 *   ND100X_OUR_NODE    our node number (default 19999)
 *   ND100X_PEER_NODE   the machine's node number (default 100)
 *   ND100X_PEER_SYSTEM its system number (default: the node number)
 *   ND100X_USER        the user whose directory is read (default SYSTEM)
 *   ND100X_PASSWORD    its password (default empty)
 *   ND100X_FA_FILE     the file to read, "NAME:TYPE" or "(USER)NAME:TYPE"
 *   ND100X_FA_LIST     instead of reading: list the files matching this name ("" = all; a
 *                      name = FILE-STATISTICS of that file). One of the two must be set, or the
 *                      test is SKIPPED.
 *   ND100X_FA_OUT      write what was read to this file (optional), to compare with ndtool
 *   ND100X_FLAGS1_FILE the shared count file (default nd100x_tad.flags1)
 *   ND100X_REACH_FIRST set: send our own reachability request first and start one second later
 *
 * A listing prints one line per file and checks it ends with result 0 (the end of the
 * directory is the normal end).
 * What is checked: the read reaches DONE with result 0 within two minutes, the open reply gave a
 * length, exactly that many bytes arrived in order, and the server answered our session
 * finished with its close (that is what frees its seat).
 */
#include "libcosmos/fa/fa_client.h"
#include "libcosmos/fa/fa_replies.h"
#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg/xmsg_node.h"
#include "libxmsg_pcap/xmsg_pcap.h"
#include "libxmsg_tcp/xmsg_reth.h"

#include "integration/nd100x_line.h"

#include <stdlib.h>
#include <time.h>

/* The Ethernet line (ND100X_ETH_HOST). */
static XmsgTcp s_eth_tcp;
static XmsgReth s_reth;
static XmsgLinkNdEth s_eth_link;

/* ND100X_PCAP_FILE: a capture of this node's own link through the frame tap (xmsg::pcap). */
static XmsgPcap s_pcap;
static int pcap_file_write(void *ctx, const uint8_t *bytes, size_t len)
{
    return (fwrite(bytes, 1, len, (FILE *)ctx) == len) ? (int)len : -1;
}
static uint64_t pcap_clock_us(void *ctx)
{
    struct timespec ts;
    (void)ctx;
    (void)clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void on_eth_frame(void *ctx, const uint8_t *frame, size_t len)
{
    (void)xmsg_node_feed_frame((XmsgNode *)ctx, frame, len, test_now_ms());
}

static void eth_wait(void)
{
    struct timespec ts = {0, 5 * 1000000L};
    (void)nanosleep(&ts, NULL);
}
#include "pair/test_pair.h"
#include "test_util.h"

static void log_sink(void *ctx, XmsgLogCategory category, XmsgLogLevel level, const char *line)
{
    (void)ctx;
    printf("  [%d/%d] %s\n", (int)category, (int)level, line);
}

typedef struct Got
{
    FILE *out;
    uint32_t length;
    uint32_t bytes;
    bool out_of_order;
    bool done;
    int result;
    uint16_t sintran_error;
} Got;

static void on_opened(void *ctx, uint32_t length)
{
    ((Got *)ctx)->length = length;
    printf("  the file is %u bytes\n", (unsigned)length);
}

static void on_data(void *ctx, uint32_t offset, const uint8_t *bytes, size_t n)
{
    Got *g = (Got *)ctx;
    if (offset != g->bytes)
    {
        g->out_of_order = true;
        return;
    }
    if (g->out != NULL && fwrite(bytes, 1, n, g->out) != n)
    {
        printf("  writing the output file failed\n");
    }
    g->bytes += (uint32_t)n;
}

static unsigned s_entries;

static void on_directory(void *ctx, const char *directory, const char *user)
{
    (void)ctx;
    printf("  directory %s, user %s\n", directory, user);
}

static void on_entry(void *ctx, const FaFileEntry *e)
{
    FaNdDate d;
    (void)ctx;
    s_entries++;
    printf("  %-16s %-4s %6u pages %8u bytes  opened %u times", e->name, e->type,
           (unsigned)e->pages, (unsigned)e->bytes, (unsigned)e->open_total);
    if (fa_nd_date_split(e->created, &d))
    {
        printf("  created %04u-%02u-%02u %02u:%02u", (unsigned)d.year, (unsigned)d.month,
               (unsigned)d.day, (unsigned)d.hour, (unsigned)d.minute);
    }
    /* The raw words of the 64-byte entry, to compare with another server's (design doc 5.5). */
    printf("\n    header %04X access %04X attributes %04X device %04X pointer %08X next %u prev %u"
           " owner %u slot %u",
           (unsigned)e->header, (unsigned)e->access, (unsigned)e->attributes, (unsigned)e->device,
           (unsigned)e->file_pointer, (unsigned)e->next_version, (unsigned)e->prev_version,
           (unsigned)e->owner_index, (unsigned)e->slot);
    printf("\n");
}

static void on_done(void *ctx, int result, uint16_t sintran_error)
{
    Got *g = (Got *)ctx;
    g->done = true;
    g->result = result;
    g->sintran_error = sintran_error;
    printf("  done: result %d, SINTRAN error %u %s\n", result, (unsigned)sintran_error,
           fa_error_name(sintran_error));
}

int main(void)
{
    const char *spec = getenv("ND100X_HDLC_HOST");
    const char *eth_spec = getenv("ND100X_ETH_HOST");
    const bool eth = (spec == NULL && eth_spec != NULL);
    if (eth)
    {
        spec = eth_spec;
    }
    const char *file = getenv("ND100X_FA_FILE");
    const char *out_path = getenv("ND100X_FA_OUT");
    const char *list = getenv("ND100X_FA_LIST");
    char host[128];
    uint16_t port;
    if (spec == NULL || !parse_host(spec, host, sizeof host, &port) ||
        (file == NULL && list == NULL))
    {
        printf("SKIPPED: set ND100X_HDLC_HOST (or ND100X_ETH_HOST)=host:port and ND100X_FA_FILE or "
               "ND100X_FA_LIST\n");
        return 2;
    }
    uint16_t own = env_u16("ND100X_OUR_NODE", 19999);
    uint16_t peer = env_u16("ND100X_PEER_NODE", 100);
    uint16_t peer_system = env_u16("ND100X_PEER_SYSTEM", peer);
    const char *user = env_str("ND100X_USER", "SYSTEM");
    const char *password = env_str("ND100X_PASSWORD", "");

    XmsgLogPort sink = {NULL, log_sink};
    xmsg_log_set_sink(&sink);
    xmsg_log_set_all_levels(XMSG_LOG_INFO);
    printf("[nd100x_fa] %s:%u as node %u: %s \"%s\" on node %u (system %u) as %s\n", host,
           (unsigned)port, (unsigned)own, (list != NULL) ? "list" : "read",
           (list != NULL) ? list : file, (unsigned)peer, (unsigned)peer_system, user);

    CHECK_EQ(test_tcp_startup(), 0);
    if (eth)
    {
        xmsg_tcp_init(&s_eth_tcp);
        if (xmsg_tcp_connect(&s_eth_tcp, host, port) != XMSG_OK ||
            xmsg_reth_start(&s_reth, &s_eth_tcp) != XMSG_OK)
        {
            printf("cannot connect to %s:%u\n", host, (unsigned)port);
            CHECK(false);
            TEST_DONE();
        }
    }
    else
    {
        s_sock = test_tcp_connect_host(host, port);
    }
    if (!eth && s_sock == -1)
    {
        printf("cannot connect to %s:%u\n", host, (unsigned)port);
        CHECK(false);
        TEST_DONE();
    }

    static XmsgNode node;
    XmsgNodeConfig cfg;
    XmsgPorts ports;
    XmsgNodeCallbacks cb;
    xmsg_node_config_default(&cfg, own);
    memset(&ports, 0, sizeof ports);
    ports.transport.write = line_write;
    static FileStore store;
    store.path = env_str("ND100X_FLAGS1_FILE", "nd100x_tad.flags1");
    store.own = own;
    store_read(&store);
    ports.flags1.ctx = &store;
    ports.flags1.load = store_load;
    ports.flags1.save = store_save;
    ports.flags1.load_port_seed = store_load_seed;
    ports.flags1.save_port_seed = store_save_seed;
    ports.log = sink;
    memset(&cb, 0, sizeof cb);
    if (eth)
    {
        NdEthTransport t = xmsg_reth_transport(&s_reth);
        CHECK_EQ(xmsg_node_init_ndeth(&node, &cfg, &ports, &cb, &s_eth_link,
                                      env_u16("ND100X_LINK_ID", 0x2143), peer_system, &t),
                 XMSG_OK);
    }
    else
    {
        CHECK_EQ(xmsg_node_init(&node, &cfg, &ports, &cb), XMSG_OK);
    }

    static Got got;
    if (out_path != NULL)
    {
        got.out = fopen(out_path, "wb");
        CHECK(got.out != NULL);
    }
    static FaClient client;
    FaClientCallbacks fcb = {&got, on_opened, on_data, on_done, on_directory, on_entry, NULL};
    CHECK_EQ(fa_client_init(&client, NULL, &fcb), XMSG_OK);

    uint32_t start = test_now_ms();
    uint32_t now = start;
    bool started = false;
    const bool reach_first = getenv("ND100X_REACH_FIRST") != NULL;
    bool reach_sent = false;
    uint32_t reach_at = 0;
    uint8_t chunk[2048];
    const char *pcap_path = getenv("ND100X_PCAP_FILE");
    FILE *pcap_file = NULL;
    if (pcap_path != NULL)
    {
        pcap_file = fopen(pcap_path, "wb");
        CHECK(pcap_file != NULL);
        if (pcap_file != NULL)
        {
            XmsgPcapOutput po = {pcap_file, pcap_file_write, pcap_clock_us};
            CHECK_EQ(xmsg_pcap_start(
                         &s_pcap,
                         eth ? XMSG_PCAP_LINKTYPE_ETHERNET : XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR, &po),
                     XMSG_OK);
            XmsgFrameTap tap = xmsg_pcap_tap(&s_pcap);
            xmsg_node_set_frame_tap(&node, &tap);
        }
    }
    xmsg_node_link_start(&node, now);

    while (now - start < 120000u && !got.done)
    {
        now = test_now_ms();
        if (eth)
        {
            if (xmsg_reth_poll(&s_reth, on_eth_frame, &node) != XMSG_OK)
            {
                printf("  the line closed\n");
                break;
            }
        }
        int r = eth ? 0 : test_tcp_read(s_sock, chunk, sizeof chunk);
        if (r < 0)
        {
            printf("  the line closed\n");
            break;
        }
        if (r > 0)
        {
            line_trace("RX", chunk, (size_t)r);
            xmsg_node_feed(&node, chunk, (size_t)r, now);
        }
        xmsg_node_tick(&node, now);
        /* ND100X_REACH_FIRST=1: send our own reachability request when the link is ready and
         * start the job one second later (a measurement switch, as in test_nd100x_tad.c). */
        if (reach_first && !reach_sent && xmsg_node_is_ready(&node))
        {
            CHECK_EQ(xmsg_node_send_reach(&node, peer, now), XMSG_OK);
            reach_sent = true;
            reach_at = now;
        }
        if (!started && xmsg_node_is_ready(&node) && (!reach_first || now - reach_at >= 1000u))
        {
            if (list != NULL)
            {
                CHECK_EQ(fa_client_list(&client, &node, peer, peer_system, user, user, password,
                                        list, now),
                         XMSG_OK);
            }
            else
            {
                CHECK_EQ(fa_client_read(&client, &node, peer, peer_system, user, user, password,
                                        file, now),
                         XMSG_OK);
            }
            started = true;
        }
        if (eth)
        {
            eth_wait();
        }
        else
        {
            test_tcp_wait_readable(s_sock, 10);
        }
    }
    /* Let our last acknowledgements go out. */
    for (uint32_t until = now + 500u; now < until; now = test_now_ms())
    {
        if (eth)
        {
            (void)xmsg_reth_poll(&s_reth, on_eth_frame, &node);
            xmsg_node_tick(&node, now);
            eth_wait();
            continue;
        }
        int r = test_tcp_read(s_sock, chunk, sizeof chunk);
        if (r > 0)
        {
            line_trace("RX", chunk, (size_t)r);
            xmsg_node_feed(&node, chunk, (size_t)r, now);
        }
        xmsg_node_tick(&node, now);
        test_tcp_wait_readable(s_sock, 10);
    }

    if (got.out != NULL)
    {
        CHECK_EQ(fclose(got.out), 0);
    }
    CHECK(started);
    CHECK(got.done);
    CHECK_EQ(got.result, 0);
    CHECK_EQ(fa_client_state(&client), FA_CLIENT_DONE);
    CHECK(!got.out_of_order);
    CHECK_EQ(got.bytes, got.length);
    if (list != NULL)
    {
        printf("  %u files\n", s_entries);
    }
    CHECK_EQ(node.stats.bad_headers, 0);
    printf("  %u bytes in %u blocks, %u frames out, %u messages in, %u XENSE resends, %u ms\n",
           (unsigned)got.bytes, (unsigned)client.blocks, (unsigned)client.stats.frames_out,
           (unsigned)client.stats.messages_in, (unsigned)client.stats.xense_resends,
           (unsigned)(now - start));
    xmsg_node_link_stop(&node, now);
    if (eth)
    {
        (void)xmsg_reth_poll(&s_reth, on_eth_frame, &node);
        xmsg_tcp_close(&s_eth_tcp);
    }
    else
    {
        test_tcp_close(s_sock);
    }
    if (pcap_file != NULL)
    {
        xmsg_node_set_frame_tap(&node, NULL);
        CHECK_EQ(s_pcap.error, 0);
        printf("  pcap: %u frames to %s\n", (unsigned)s_pcap.frames, pcap_path);
        CHECK_EQ(fclose(pcap_file), 0);
    }
    TEST_DONE();
}

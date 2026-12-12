/*
 * test_cosmos_loop.c - our COSMOS file client against our COSMOS file server.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Step 3 of extras/docs/cosmos/file-server-design.md (section 5). Two real libxmsg nodes back to
 * back: node 100 carries FA clients (fa_client.h), node 102 the file server on its node
 * (fa_server_xmsg.h) with a small file store in memory. The store is the test's own; it stands
 * for the program's storage, which the server never sees inside.
 *
 * Both sides were proven separately against the captured real machines (test_cosmos_fa.c for the
 * client, test_cosmos_server.c for the server). This test proves they carry whole files to each
 * other: a read, a write read back, a listing, several conversations at once, a seat used again
 * straight after a close, a slow store (every job answered later), and lost frames on the line.
 * It runs once over the in-memory pair and once over a loopback TCP connection.
 */
#include "libcosmos/fa/fa_client.h"
#include "libcosmos/fa/fa_server_xmsg.h"
#include "libxmsg/xmsg/xmsg_node.h"

#include "pair/test_pair.h"
#include "test_util.h"

#include <stdio.h>
#include <string.h>

#define SERVER_NODE 102u
#define CLIENT_NODE 100u

#define MAX_FILES     6u
#define MAX_FILE_SIZE 12288u
#define MAX_SEATS     3u
#define MAX_PORTS     4u
#define MAX_CLIENTS   2u

#include "fa_test_store.h"

/* ------------------------------------------------------------------------------------------- */
/* The two nodes and the line between them                                                      */
/* ------------------------------------------------------------------------------------------- */

typedef struct Sink
{
    uint8_t file[MAX_FILE_SIZE];
    uint32_t got;
    bool out_of_order;
    uint32_t opened_length;
    int done_calls;
    int result;
    uint16_t sintran_error;
    char names[MAX_FILES][24];
    size_t entries;
    char directory[17];
    char user[17];
    const uint8_t *source;
    uint32_t source_len;
} Sink;

static XmsgNode s_a; /* the clients, node 100 */
static XmsgNode s_b; /* the server, node 102 */
static bool s_tcp;
static bool s_faulty; /* the pair loses and doubles frames in this run */
static TestPair s_pair;
static TestPairPort s_pport[2];
static TestTcpPair s_tcpp;
static TestTcpPort s_tport[2];
/* Bytes each side has written to its socket and bytes the other side has read: the socket
 * variant waits until they are equal before the clock moves on (see step()). */
static unsigned long s_tcp_sent[2];
static unsigned long s_tcp_got[2];

static FaServerXmsg s_srv;
static FaServerSeat s_seats[MAX_SEATS];
static FaServerXmsgPort s_ports[MAX_PORTS];
static FaClient s_client[MAX_CLIENTS];
static Sink s_sink[MAX_CLIENTS];
static uint32_t s_now;

/* Ports still sending their close when the last letter came (see the gap test). */
static unsigned s_closing_at_letter;

static void on_letter(void *ctx, const XmsgDatagram *dg, uint32_t now_ms)
{
    unsigned i;

    (void)ctx;
    s_closing_at_letter = 0;
    for (i = 0; i < MAX_PORTS; i++)
    {
        s_closing_at_letter += (s_ports[i].base.attached && s_ports[i].closing) ? 1u : 0u;
    }
    CHECK_EQ(fa_server_xmsg_offer(&s_srv, dg, now_ms), 1);
}

/* What goes over the socket, counted. */
static int tcp_counted_write(void *ctx, const uint8_t *bytes, size_t len)
{
    TestTcpPort *tp = (TestTcpPort *)ctx;
    int side = (tp == &s_tport[0]) ? 0 : 1;
    int r = test_tcp_write(tp->sock, bytes, len);
    if (r > 0)
    {
        s_tcp_sent[side] += (unsigned long)r;
    }
    return r;
}

static void feed(XmsgNode *n, int side);

/* The in-memory pair hands every byte over at once; real sockets do not, and on a slow machine
 * (macOS CI) the other side's bytes can still be on their way when the simulated clock, 1 ms a
 * step, has run on far enough for the link timers (T1 50 ms, N2) to give the link up. So before
 * each step wait (real time, at most 2 s) until everything written has been read: the same
 * "delivered before the next step" rule as the pair. */
static void tcp_deliver_all(void)
{
    int side;
    for (side = 0; side < 2; side++)
    {
        unsigned waits = 0;
        while (s_tcp_got[side] < s_tcp_sent[1 - side] && waits < 2000u)
        {
            (void)test_tcp_wait_readable(s_tcpp.sock[side], 1);
            feed(side == 0 ? &s_a : &s_b, side);
            waits++;
        }
    }
}

static void feed(XmsgNode *n, int side)
{
    uint8_t chunk[512];
    size_t got;

    if (s_tcp)
    {
        int r;
        while ((r = test_tcp_read(s_tcpp.sock[side], chunk, sizeof chunk)) > 0)
        {
            s_tcp_got[side] += (unsigned long)r;
            (void)xmsg_node_feed(n, chunk, (size_t)r, s_now);
        }
        return;
    }
    while ((got = test_pair_read(&s_pair, side, chunk, sizeof chunk)) > 0)
    {
        (void)xmsg_node_feed(n, chunk, got, s_now);
    }
}

/* The slow store answers every held job 30 ms after the last step. */
static void release_held(void)
{
    unsigned i;
    if ((s_now % 30u) != 0u)
    {
        return;
    }
    for (i = 0; i < MAX_SEATS; i++)
    {
        FaServerJob *job = s_store.held[i];
        if (job != NULL)
        {
            s_store.held[i] = NULL;
            store_answer(job);
            fa_server_xmsg_job_done(&s_srv, job);
        }
    }
}

static void step(void)
{
    if (s_tcp)
    {
        tcp_deliver_all();
    }
    s_now++;
    if (s_tcp)
    {
    }
    xmsg_node_tick(&s_a, s_now);
    xmsg_node_tick(&s_b, s_now);
    feed(&s_a, 0);
    feed(&s_b, 1);
    release_held();
}

static void bring_up(bool tcp, const TestFaults *faults)
{
    XmsgTransportPort ta;
    XmsgTransportPort tb;
    XmsgNodeConfig cfg;
    XmsgPorts ports;
    XmsgNodeCallbacks cb;
    FaServerXmsgConfig sc;
    unsigned i;

    memset(&s_store, 0, sizeof s_store);
    for (i = 0; i < MAX_SEATS; i++)
    {
        s_store.open_file[i] = -1;
    }
    memset(s_sink, 0, sizeof s_sink);
    s_now = 0;
    s_tcp = tcp;
    if (tcp)
    {
        CHECK_EQ(test_tcp_pair_open(&s_tcpp), 0);
        test_tcp_transport(s_tcpp.sock[0], &s_tport[0], &ta);
        test_tcp_transport(s_tcpp.sock[1], &s_tport[1], &tb);
        ta.write = tcp_counted_write;
        tb.write = tcp_counted_write;
        memset(s_tcp_sent, 0, sizeof s_tcp_sent);
        memset(s_tcp_got, 0, sizeof s_tcp_got);
    }
    else
    {
        test_pair_init(&s_pair);
        test_pair_transport(&s_pair, 0, &s_pport[0], &ta);
        test_pair_transport(&s_pair, 1, &s_pport[1], &tb);
    }

    xmsg_node_config_default(&cfg, CLIENT_NODE);
    cfg.lapb.t1_ms = 50;
    cfg.settle_ms = 20;
    memset(&ports, 0, sizeof ports);
    ports.transport = ta;
    memset(&cb, 0, sizeof cb);
    CHECK_EQ(xmsg_node_init(&s_a, &cfg, &ports, &cb), XMSG_OK);

    xmsg_node_config_default(&cfg, SERVER_NODE);
    cfg.lapb.t1_ms = 50;
    cfg.settle_ms = 20;
    memset(&ports, 0, sizeof ports);
    ports.transport = tb;
    memset(&cb, 0, sizeof cb);
    cb.on_letter = on_letter;
    CHECK_EQ(xmsg_node_init(&s_b, &cfg, &ports, &cb), XMSG_OK);

    memset(&sc, 0, sizeof sc);
    sc.server.seats = s_seats;
    sc.server.seat_count = MAX_SEATS;
    sc.server.storage.run = store_run;
    sc.server.first_conversation = 0x0042u;
    sc.server.token = 0x90BBu;
    sc.ports = s_ports;
    sc.port_count = MAX_PORTS;
    CHECK_EQ(fa_server_xmsg_init(&s_srv, &s_b, &sc), XMSG_OK);

    xmsg_node_link_start(&s_a, s_now);
    xmsg_node_link_start(&s_b, s_now);
    while (!(xmsg_node_is_ready(&s_a) && xmsg_node_is_ready(&s_b)) && s_now < 5000u)
    {
        step();
    }
    CHECK(xmsg_node_is_ready(&s_a) && xmsg_node_is_ready(&s_b));
    /* Faults only after the link is up: the bring-up is tested elsewhere. */
    s_faulty = (!tcp && faults != NULL);
    if (s_faulty)
    {
        test_pair_set_faults(&s_pair, 0, faults);
        test_pair_set_faults(&s_pair, 1, faults);
    }
}

static void take_down(void)
{
    /* A run with faults must really have lost and doubled frames, both ways. */
    if (!s_tcp && s_pair.channel[0].writes != 0u && s_faulty)
    {
        CHECK(s_pair.channel[0].dropped > 0u && s_pair.channel[1].dropped > 0u);
        CHECK(s_pair.channel[0].dupped > 0u && s_pair.channel[1].dupped > 0u);
    }
    if (s_tcp)
    {
        test_tcp_pair_close(&s_tcpp);
    }
}

/* ------------------------------------------------------------------------------------------- */
/* Client callbacks                                                                             */
/* ------------------------------------------------------------------------------------------- */

static void sink_opened(void *ctx, uint32_t length)
{
    ((Sink *)ctx)->opened_length = length;
}

static void sink_data(void *ctx, uint32_t offset, const uint8_t *bytes, size_t n)
{
    Sink *k = (Sink *)ctx;
    if (offset != k->got || offset + n > sizeof k->file)
    {
        k->out_of_order = true;
        return;
    }
    memcpy(k->file + offset, bytes, n);
    k->got += (uint32_t)n;
}

static void sink_done(void *ctx, int result, uint16_t sintran_error)
{
    Sink *k = (Sink *)ctx;
    k->done_calls++;
    k->result = result;
    k->sintran_error = sintran_error;
}

static void sink_directory(void *ctx, const char *directory, const char *user)
{
    Sink *k = (Sink *)ctx;
    snprintf(k->directory, sizeof k->directory, "%s", directory);
    snprintf(k->user, sizeof k->user, "%s", user);
}

static void sink_entry(void *ctx, const FaFileEntry *e)
{
    Sink *k = (Sink *)ctx;
    if (k->entries < MAX_FILES)
    {
        snprintf(k->names[k->entries], sizeof k->names[0], "%s:%s", e->name, e->type);
    }
    k->entries++;
}

static size_t sink_source(void *ctx, uint32_t offset, uint8_t *out, size_t n)
{
    Sink *k = (Sink *)ctx;
    if ((size_t)offset + n > k->source_len)
    {
        return 0;
    }
    memcpy(out, k->source + offset, n);
    return n;
}

static void client_init(unsigned i, uint16_t word)
{
    FaClientConfig cfg;
    FaClientCallbacks cb = {&s_sink[i],     sink_opened, sink_data,  sink_done,
                            sink_directory, sink_entry,  sink_source};
    fa_client_config_default(&cfg);
    cfg.word = word;
    CHECK_EQ(fa_client_init(&s_client[i], &cfg, &cb), XMSG_OK);
    memset(&s_sink[i], 0, sizeof s_sink[i]);
}

/* Run until every started client has its `done`, at most `limit` ms. */
static void run_until_done(unsigned clients, uint32_t limit)
{
    uint32_t end = s_now + limit;
    unsigned i;
    bool all;

    do
    {
        step();
        all = true;
        for (i = 0; i < clients; i++)
        {
            all = all && s_sink[i].done_calls != 0;
        }
    } while (!all && s_now < end);
    if (!all)
    {
        /* BUGS.md T1: say where the run stopped, so a timeout on a CI runner leaves a trace. */
        printf("  STALL after %u ms (%s): clients ready %d, server ready %d; datagrams in %u "
               "(clients), "
               "%u (server); acks in %u, %u; server frames out %u, letters %u, resends %u\n",
               (unsigned)s_now, s_tcp ? "tcp" : "memory", (int)xmsg_node_is_ready(&s_a),
               (int)xmsg_node_is_ready(&s_b), (unsigned)s_a.stats.datagrams_in,
               (unsigned)s_b.stats.datagrams_in, (unsigned)s_a.stats.acks_received,
               (unsigned)s_b.stats.acks_received, (unsigned)s_srv.stats.frames_out,
               (unsigned)s_srv.server.stats.letters, (unsigned)s_srv.stats.resends);
    }
    for (i = 0; i < clients; i++)
    {
        if (s_sink[i].done_calls != 0 && s_sink[i].result == XMSG_ETIMEDOUT)
        {
            /* BUGS.md T1: a client gave up with "no answer". Say what each link did, so a failure
             * on a CI runner shows whether the link lost frames or the file server did. */
            printf("  CLIENT %u TIMED OUT at %u ms (%s); client link %s: in %u out %u retrans %u "
                   "t1 %u rej %u/%u dup %u; server link %s: in %u out %u retrans %u t1 %u rej "
                   "%u/%u dup %u%s",
                   i, (unsigned)s_now, s_tcp ? "tcp" : "memory", lapb_state_name(s_a.lapb.state),
                   (unsigned)s_a.lapb.stats.frames_in, (unsigned)s_a.lapb.stats.frames_out,
                   (unsigned)s_a.lapb.stats.retransmissions, (unsigned)s_a.lapb.stats.t1_timeouts,
                   (unsigned)s_a.lapb.stats.rej_sent, (unsigned)s_a.lapb.stats.rej_received,
                   (unsigned)s_a.lapb.stats.duplicates, lapb_state_name(s_b.lapb.state),
                   (unsigned)s_b.lapb.stats.frames_in, (unsigned)s_b.lapb.stats.frames_out,
                   (unsigned)s_b.lapb.stats.retransmissions, (unsigned)s_b.lapb.stats.t1_timeouts,
                   (unsigned)s_b.lapb.stats.rej_sent, (unsigned)s_b.lapb.stats.rej_received,
                   (unsigned)s_b.lapb.stats.duplicates, "\n");
        }
    }
    /* A little longer: the server's close is acknowledged and its port detached. */
    for (i = 0; i < 300u; i++)
    {
        step();
    }
}

static unsigned ports_attached(void)
{
    unsigned i;
    unsigned n = 0;
    for (i = 0; i < MAX_PORTS; i++)
    {
        n += s_ports[i].base.attached ? 1u : 0u;
    }
    return n;
}

/* Everything given back: no seat, no port, no file open. */
static void check_all_free(void)
{
    unsigned i;
    CHECK_EQ(fa_server_seats_used(&s_srv.server), 0u);
    CHECK_EQ(ports_attached(), 0u);
    for (i = 0; i < MAX_SEATS; i++)
    {
        CHECK_EQ(s_store.open_file[i], -1);
    }
    CHECK_EQ(s_srv.server.stats.unsupported, 0u);
    CHECK_EQ(s_srv.server.stats.malformed, 0u);
    CHECK_EQ(s_srv.stats.queue_full, 0u);
    CHECK_EQ(s_srv.stats.given_up, 0u);
}

static void pattern(uint8_t *out, uint32_t n, uint32_t seed)
{
    uint32_t i;
    for (i = 0; i < n; i++)
    {
        seed = seed * 1103515245u + 12345u;
        out[i] = (uint8_t)(seed >> 16u);
    }
}

static uint8_t s_content[MAX_FILE_SIZE];

/* ------------------------------------------------------------------------------------------- */
/* The cases                                                                                    */
/* ------------------------------------------------------------------------------------------- */

static void read_one(unsigned i, const char *name)
{
    CHECK_EQ(fa_client_read(&s_client[i], &s_a, SERVER_NODE, SERVER_NODE, "SYSTEM", "SYSTEM", "",
                            name, s_now),
             XMSG_OK);
}

/* A file of three blocks, the last one short. */
static void a_file_is_read_whole(bool tcp, const TestFaults *faults)
{
    bring_up(tcp, faults);
    pattern(s_content, 5000u, 7u);
    CHECK(store_add("ALPHA:DATA", s_content, 5000u) >= 0);
    client_init(0, 2);
    read_one(0, "ALPHA:DATA");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].opened_length, 5000u);
    CHECK_EQ(s_sink[0].got, 5000u);
    CHECK(!s_sink[0].out_of_order);
    CHECK(memcmp(s_sink[0].file, s_content, 5000u) == 0);
    CHECK_EQ(s_store.session_ends, 1u);
    check_all_free();
    take_down();
}

/* The client's node asks for a count reset (a reachability request, xmsg_node_resync) while the
 * server still has frames of the read to send. The server's node then sees the peer restart
 * and the connector sends again what was in flight (BUGS.md S4: this path had never run). The
 * file must still come whole, and the resend counter must show the path was taken. */
static void a_peer_restart_mid_transfer_is_survived(void)
{
    bring_up(false, NULL);
    pattern(s_content, 9000u, 21u);
    CHECK(store_add("RESTART:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "RESTART:DATA");
    /* Run until the server has sent a few frames of the read, then reset the client's count. */
    while (s_srv.stats.frames_out < 6u && s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        step();
    }
    CHECK(s_sink[0].done_calls == 0);
    CHECK_EQ(xmsg_node_resync(&s_a, SERVER_NODE, s_now), XMSG_OK);
    run_until_done(1, 60000u);
    /* The connector sent again what was in flight when the count was reset. The node saw a
     * restart, not a XENSE refusal: that path (port_on_error) is still untested (BUGS.md S4). */
    CHECK(s_srv.stats.resends >= 1u);
    CHECK_EQ(s_b.stats.xense_in, 0u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 9000u);
    CHECK(!s_sink[0].out_of_order);
    CHECK(memcmp(s_sink[0].file, s_content, 9000u) == 0);
    check_all_free();
    take_down();
}

/* The client's count is reset after only two frames of the read, so the numbers the server uses
 * again are numbers its node has just seen acknowledged. The acknowledgement of a repeated number
 * must still reach the connector: otherwise it waits out its 5 s acknowledgement timeout for
 * every frame (measured: a 9000-byte read took 20.3 s with 3 resends instead of well under a
 * second). Without the fix in xmsg_node.c the read ended with a timeout and no bytes. */
static void a_count_reset_early_does_not_hold_back_acknowledgements(void)
{
    uint32_t t_reset;

    bring_up(false, NULL);
    pattern(s_content, 9000u, 27u);
    CHECK(store_add("EARLY:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "EARLY:DATA");
    while (s_srv.stats.frames_out < 2u && s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        step();
    }
    CHECK(s_sink[0].done_calls == 0);
    t_reset = s_now;
    CHECK_EQ(xmsg_node_resync(&s_a, SERVER_NODE, s_now), XMSG_OK);
    run_until_done(1, 60000u);
    CHECK(s_now - t_reset < 1000u);
    CHECK_EQ(s_srv.stats.resends, 1u); /* the frame in flight at the reset, and nothing else */
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 9000u);
    CHECK(memcmp(s_sink[0].file, s_content, 9000u) == 0);
    check_all_free();
    take_down();
}

/* The SERVER's node asks for the count reset (the other direction from the two tests above),
 * after `at_frame` frames of the read. Its reachability request is out, and until the reply
 * comes the server must not send new datagrams: they would carry numbers of the old count and
 * reach the client after its reset, where the next datagram with the same number is taken for a
 * repeat and dropped. Measured before the fix: a restart after two frames left the read hanging
 * for 30 s with no bytes; restarts at later frames happened to work. */
static void a_restart_asked_by_the_server_is_survived(unsigned at_frame)
{
    uint32_t t_start;

    bring_up(false, NULL);
    pattern(s_content, 9000u, 28u);
    CHECK(store_add("SRVRESET:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "SRVRESET:DATA");
    while (s_srv.stats.frames_out < at_frame && s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        step();
    }
    CHECK(s_sink[0].done_calls == 0);
    t_start = s_now;
    CHECK_EQ(xmsg_node_resync(&s_b, CLIENT_NODE, s_now), XMSG_OK);
    run_until_done(1, 60000u);
    CHECK(s_now - t_start < 1000u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 9000u);
    CHECK(memcmp(s_sink[0].file, s_content, 9000u) == 0);
    check_all_free();
    take_down();
}

/* Everything the client node writes back is held for longer than the server's acknowledgement
 * timeout, in the middle of a read. The server's connector has no acknowledgement for the frame
 * it has out, so it sends the frame again (BUGS.md S4: this path had never run). The file must
 * still come whole, and the resend counter must show it was the timeout, not a restart or XENSE. */
static void a_late_acknowledgement_makes_the_server_send_again(void)
{
    const TestFaults hold = {0u, 0u, 0u, 0u, true};
    unsigned i;

    bring_up(false, NULL);
    s_srv.ack_timeout_ms = 40u; /* shorter than the 5000 ms of a real line, so the test is short */
    pattern(s_content, 9000u, 22u);
    CHECK(store_add("LATE:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "LATE:DATA");
    while (s_srv.stats.frames_out < 4u && s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        step();
    }
    CHECK(s_sink[0].done_calls == 0);
    CHECK_EQ(s_srv.stats.resends, 0u);
    test_pair_set_faults(&s_pair, 0, &hold); /* what node 100 writes now waits */
    for (i = 0; i < 120u; i++)
    {
        step();
    }
    CHECK(s_srv.stats.resends >= 1u); /* the timeout fired while nothing came back */
    test_pair_set_faults(&s_pair, 0, NULL);
    test_pair_release(&s_pair, 0, 0u);
    run_until_done(1, 60000u);
    CHECK_EQ(s_b.stats.xense_in, 0u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 9000u);
    CHECK(!s_sink[0].out_of_order);
    CHECK(memcmp(s_sink[0].file, s_content, 9000u) == 0);
    check_all_free();
    take_down();
}

/* The port that has a frame out that is not yet acknowledged, or NULL. */
static FaServerXmsgPort *port_with_a_frame_out(void)
{
    unsigned i;

    for (i = 0; i < MAX_PORTS; i++)
    {
        if (s_ports[i].base.attached && s_ports[i].inflight)
        {
            return &s_ports[i];
        }
    }
    return NULL;
}

/* The peer's node refuses a frame of the read with XENSE, as a real ND does when the count of
 * the frame is ahead of what it expects (BUGS.md S4: the connector's XENSE path had never run).
 * Our own node never sends XENSE, so the refusal is handed to the port as the node hands it on
 * (the way test_tad_asker.c does it for the asker). The frame must go again and the file must
 * still come whole. */
static void a_refused_frame_is_sent_again(void)
{
    FaServerXmsgPort *p = NULL;
    uint16_t refused;
    uint32_t before;

    bring_up(false, NULL);
    pattern(s_content, 9000u, 23u);
    CHECK(store_add("XENSE:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "XENSE:DATA");
    while ((s_srv.stats.frames_out < 4u || (p = port_with_a_frame_out()) == NULL) &&
           s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        p = NULL;
        step();
    }
    CHECK(p != NULL);
    CHECK(s_sink[0].done_calls == 0);
    if (p == NULL)
    {
        take_down();
        return;
    }
    refused = p->inflight_flags1;
    before = s_srv.stats.resends;
    p->base.ops->on_error(&p->base, XMSG_XE_XENSE, refused);
    CHECK_EQ(s_srv.stats.resends, before + 1u);
    CHECK_EQ(p->xense_tries, 1u);
    CHECK(!p->inflight); /* the frame waits to go out again */
    run_until_done(1, 60000u);
    CHECK_EQ(s_srv.stats.given_up, 0u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 9000u);
    CHECK(!s_sink[0].out_of_order);
    CHECK(memcmp(s_sink[0].file, s_content, 9000u) == 0);
    check_all_free();
    take_down();
}

/* One step like step(), but the frame the server's node has just sent is refused with XENSE
 * before the other node's acknowledgement is read. The pair delivers at once, so a step that
 * goes on as usual would acknowledge the frame in the same step. Returns true when a frame
 * was refused. */
static bool step_and_refuse_the_frame_just_sent(void)
{
    FaServerXmsgPort *p;
    bool refused = false;

    s_now++;
    xmsg_node_tick(&s_a, s_now);
    xmsg_node_tick(&s_b, s_now);
    p = port_with_a_frame_out();
    if (p != NULL)
    {
        p->base.ops->on_error(&p->base, XMSG_XE_XENSE, p->inflight_flags1);
        refused = true;
    }
    feed(&s_a, 0);
    feed(&s_b, 1);
    release_held();
    return refused;
}

/* A XENSE datagram that really arrives: the client's node puts the 14-byte error frame (subtype
 * 0x07, Flags2 XENSE, the refused number in Flags1) on its link, and the server's node reads it
 * itself, counts it, steps its count and tells the port. This covers what the tests above skip
 * by calling the port directly: the node's own handling of the datagram (BUGS.md S4, "a real
 * XENSE datagram arriving through the node").
 * The read is NOT run to the end: our client's node never falls behind, so the refusal is a lie
 * about its state. It has really taken the frame, and the stepped-back count makes it see
 * the frames that follow as repeats. What a real peer does after the step is not tested here. */
static void a_real_xense_datagram_is_taken_by_the_node_and_the_port(void)
{
    FaServerXmsgPort *p = NULL;
    uint8_t frame[SINTRAN_HDR_SIZE];
    uint8_t *slot;
    size_t cap;
    uint16_t refused;
    uint32_t resends_before;
    uint32_t xense_before;
    uint32_t errors_before;

    bring_up(false, NULL);
    pattern(s_content, 9000u, 26u);
    CHECK(store_add("REALXENSE:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "REALXENSE:DATA");
    while ((s_srv.stats.frames_out < 4u || (p = port_with_a_frame_out()) == NULL) &&
           s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        p = NULL;
        step();
    }
    CHECK(p != NULL);
    CHECK(s_sink[0].done_calls == 0);
    if (p == NULL)
    {
        take_down();
        return;
    }
    refused = p->inflight_flags1;
    resends_before = s_srv.stats.resends;
    xense_before = s_b.stats.xense_in;
    errors_before = s_b.stats.errors_in;

    CHECK_EQ(xmsg_dg_write_short(frame, SINTRAN_SUBTYPE_ERROR, SERVER_NODE, CLIENT_NODE, refused,
                                 (uint16_t)XMSG_XE_XENSE),
             (size_t)SINTRAN_HDR_SIZE);
    CHECK_EQ(lapb_tx_reserve(&s_a.lapb, &slot, &cap), XMSG_OK);
    CHECK(cap >= sizeof frame);
    memcpy(slot, frame, sizeof frame);
    CHECK_EQ(lapb_tx_commit(&s_a.lapb, sizeof frame, s_now), XMSG_OK);

    /* Within a few steps: the node counts the XENSE and the connector sends the frame again. */
    for (unsigned i = 0; i < 50u; i++)
    {
        step();
    }
    CHECK_EQ(s_b.stats.errors_in - errors_before, 1u);
    CHECK_EQ(s_b.stats.xense_in - xense_before, 1u);
    CHECK_EQ(s_srv.stats.resends - resends_before, 1u);
    CHECK_EQ(s_srv.stats.given_up, 0u);
    take_down();
}

/* The frame is refused with XENSE again and again. The connector sends it again
 * FA_SERVER_XMSG_XENSE_TRIES times and then gives it up and counts it, so a peer that never
 * accepts a count cannot hold the port for ever (BUGS.md S4). What the client does afterwards
 * is not asserted here: the data message is gone, so the read cannot finish by itself. */
static void a_frame_refused_again_and_again_is_given_up(void)
{
    unsigned refusals = 0;
    unsigned guard = 0;

    bring_up(false, NULL);
    pattern(s_content, 9000u, 25u);
    CHECK(store_add("GIVEUP:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "GIVEUP:DATA");
    while (s_srv.stats.frames_out < 4u && s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        step();
    }
    while (refusals <= FA_SERVER_XMSG_XENSE_TRIES && guard++ < 2000u)
    {
        CHECK_EQ(s_srv.stats.given_up, 0u); /* not before the last refusal */
        if (step_and_refuse_the_frame_just_sent())
        {
            refusals++;
        }
    }
    CHECK_EQ(refusals, FA_SERVER_XMSG_XENSE_TRIES + 1u);
    CHECK_EQ(s_srv.stats.resends, FA_SERVER_XMSG_XENSE_TRIES);
    CHECK_EQ(s_srv.stats.given_up, 1u);
    take_down();
}

/* An idle port: attached, nothing out and nothing queued. */
static FaServerXmsgPort *port_that_is_idle(void)
{
    unsigned i;

    for (i = 0; i < MAX_PORTS; i++)
    {
        if (s_ports[i].base.attached && !s_ports[i].inflight && s_ports[i].q_count == 0u &&
            s_srv.server.cfg.seats[s_ports[i].seat].used)
        {
            return &s_ports[i];
        }
    }
    return NULL;
}

/* A data message that belongs to a request the seat has moved past is dropped, not sent: its
 * bytes come from the seat's block, which now holds other bytes (BUGS.md S4: this path had never
 * run). The natural cause is an answer repeated for a repeated request, which the loop here does
 * not produce, so the stale message is put in the port's queue by the test and the port is
 * asked to send. Nothing may go out, the drop must be counted, and the read must go on. */
static void a_stale_data_message_is_dropped_not_sent(void)
{
    FaServerXmsgPort *p = NULL;
    FaServerXmsgItem *it;
    const FaServerSeat *st;
    uint32_t frames_before;
    uint32_t stale_before;

    bring_up(false, NULL);
    pattern(s_content, 9000u, 24u);
    CHECK(store_add("STALE:DATA", s_content, 9000u) >= 0);
    client_init(0, 2);
    read_one(0, "STALE:DATA");
    while ((s_srv.stats.frames_out < 4u || (p = port_that_is_idle()) == NULL) &&
           s_sink[0].done_calls == 0 && s_now < 20000u)
    {
        p = NULL;
        step();
    }
    CHECK(p != NULL);
    CHECK(s_sink[0].done_calls == 0);
    if (p == NULL)
    {
        take_down();
        return;
    }
    st = &s_srv.server.cfg.seats[p->seat];
    it = &p->queue[(p->q_head + p->q_count) % FA_SERVER_XMSG_QUEUE];
    memset(it, 0, sizeof *it);
    it->len = 8u;
    it->half = 1u;
    it->for_op = st->op;
    it->for_seq = st->seq;
    it->for_counter = (uint8_t)(st->req_counter + 1u); /* a request the seat is not on */
    p->q_count++;
    frames_before = s_srv.stats.frames_out;
    stale_before = s_srv.stats.stale_dropped;
    CHECK_EQ(p->base.ops->poll_tx(&p->base, s_now), 0);
    CHECK_EQ(s_srv.stats.stale_dropped, stale_before + 1u);
    CHECK_EQ(s_srv.stats.frames_out, frames_before); /* nothing went out */
    CHECK_EQ(p->q_count, 0u);
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 9000u);
    CHECK(memcmp(s_sink[0].file, s_content, 9000u) == 0);
    check_all_free();
    take_down();
}

/* Written with create, then read back: the same bytes and the length set at the end. */
static void a_file_written_reads_back(bool tcp, const TestFaults *faults)
{
    static uint8_t src[7000];

    bring_up(tcp, faults);
    pattern(src, sizeof src, 99u);
    client_init(0, 2);
    s_sink[0].source = src;
    s_sink[0].source_len = sizeof src;
    CHECK_EQ(fa_client_write(&s_client[0], &s_a, SERVER_NODE, SERVER_NODE, "SYSTEM", "SYSTEM", "",
                             "BETA:TXT", sizeof src, FA_WRITE_CREATE, s_now),
             XMSG_OK);
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK(store_find("BETA:TXT") >= 0);
    if (store_find("BETA:TXT") >= 0)
    {
        const StoreFile *f = &s_store.files[store_find("BETA:TXT")];
        CHECK_EQ(f->length, (uint32_t)sizeof src);
        CHECK(memcmp(f->data, src, sizeof src) == 0);
    }

    /* A second create of the same name is refused with 62, and the file is left as it was. */
    client_init(0, 4);
    s_sink[0].source = src;
    s_sink[0].source_len = 100u;
    CHECK_EQ(fa_client_write(&s_client[0], &s_a, SERVER_NODE, SERVER_NODE, "SYSTEM", "SYSTEM", "",
                             "BETA:TXT", 100u, FA_WRITE_CREATE, s_now),
             XMSG_OK);
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, FA_CLIENT_EREFUSED);
    CHECK_EQ(s_sink[0].sintran_error, FA_ERR_FILE_EXISTS);

    client_init(0, 6);
    read_one(0, "BETA:TXT");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, (uint32_t)sizeof src);
    CHECK(memcmp(s_sink[0].file, src, sizeof src) == 0);
    check_all_free();
    take_down();
}

/* A command that names the user sends "(USER)NAME:TYPE" in the open (seen live from D100's
 * COPY-FILE, 9 December 2026): the store gets the user and the bare name. */
static void a_name_with_a_user_in_front_is_split(void)
{
    bring_up(false, NULL);
    pattern(s_content, 3000u, 31u);
    CHECK(store_add("PREFIX:DATA", s_content, 3000u) >= 0);
    client_init(0, 2);
    read_one(0, "(SYSTEM)PREFIX:DATA");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 3000u);
    CHECK(memcmp(s_sink[0].file, s_content, 3000u) == 0);
    CHECK(strcmp(s_store.last_open_user, "SYSTEM") == 0);
    check_all_free();

    /* Junk after the first apostrophe (a real D100 sent "(SYSTEM)'STEM).(SYSTEM)'M" after the
     * name on a listing): the name ends at the first apostrophe. */
    client_init(0, 3);
    read_one(0, "(SYSTEM)PREFIX:DATA'STEM).(SYSTEM)'M");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 3000u);
    check_all_free();

    /* And a name with none leaves the user empty. */
    client_init(0, 4);
    read_one(0, "PREFIX:DATA");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK(strcmp(s_store.last_open_user, "") == 0);
    check_all_free();
}

/* D100's COPY-FILE to our server opened a new file as (SYSTEM)"NAME:TYPE" - the quotes after the
 * user (9 December 2026). That means create, like quotes round the whole name. The client's
 * overwrite form sends the spec bare, so this spec puts the quotes where SINTRAN did. */
static void quotes_after_the_user_mean_create(void)
{
    static uint8_t src[2500];

    bring_up(false, NULL);
    pattern(src, sizeof src, 41u);
    client_init(0, 2);
    s_sink[0].source = src;
    s_sink[0].source_len = sizeof src;
    CHECK_EQ(fa_client_write(&s_client[0], &s_a, SERVER_NODE, SERVER_NODE, "SYSTEM", "SYSTEM", "",
                             "(SYSTEM)\"INNER:TXT\"", sizeof src, FA_WRITE_OVERWRITE, s_now),
             XMSG_OK);
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK(strcmp(s_store.last_open_user, "SYSTEM") == 0);
    CHECK(store_find("INNER:TXT") >= 0);
    if (store_find("INNER:TXT") >= 0)
    {
        const StoreFile *f = &s_store.files[store_find("INNER:TXT")];
        CHECK_EQ(f->length, (uint32_t)sizeof src);
        CHECK(memcmp(f->data, src, sizeof src) == 0);
    }
    check_all_free();
}

static void a_missing_file_is_refused(void)
{
    bring_up(false, NULL);
    client_init(0, 2);
    read_one(0, "NOTHERE:DATA");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].done_calls, 1);
    CHECK_EQ(s_sink[0].result, FA_CLIENT_EREFUSED);
    CHECK_EQ(s_sink[0].sintran_error, FA_ERR_NO_SUCH_FILE);
    check_all_free();
}

static void a_listing_names_every_file(bool tcp)
{
    bring_up(tcp, NULL);
    CHECK(store_add("ONE:DATA", s_content, 10u) >= 0);
    CHECK(store_add("TWO:SYMB", s_content, 3000u) >= 0);
    CHECK(store_add("THREE:TXT", s_content, 1u) >= 0);
    client_init(0, 2);
    CHECK_EQ(fa_client_list(&s_client[0], &s_a, SERVER_NODE, SERVER_NODE, "SYSTEM", "SYSTEM", "",
                            "", s_now),
             XMSG_OK);
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].entries, 3u);
    CHECK(strcmp(s_sink[0].names[0], "ONE:DATA") == 0);
    CHECK(strcmp(s_sink[0].names[1], "TWO:SYMB") == 0);
    CHECK(strcmp(s_sink[0].names[2], "THREE:TXT") == 0);
    CHECK(strcmp(s_sink[0].directory, "PACK-ONE") == 0);
    CHECK(strcmp(s_sink[0].user, "SYSTEM") == 0);
    check_all_free();
    take_down();
}

/* Two clients on one machine, each with its own conversation and seat, at the same time. */
static void two_conversations_run_at_once(void)
{
    static uint8_t other[9000];

    bring_up(false, NULL);
    pattern(s_content, 4100u, 3u);
    pattern(other, sizeof other, 5u);
    CHECK(store_add("FIRST:DATA", s_content, 4100u) >= 0);
    CHECK(store_add("SECOND:DATA", other, sizeof other) >= 0);
    client_init(0, 2);
    client_init(1, 4);
    read_one(0, "FIRST:DATA");
    read_one(1, "SECOND:DATA");
    run_until_done(2, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[1].result, 0);
    CHECK_EQ(s_sink[0].got, 4100u);
    CHECK_EQ(s_sink[1].got, (uint32_t)sizeof other);
    CHECK(memcmp(s_sink[0].file, s_content, 4100u) == 0);
    CHECK(memcmp(s_sink[1].file, other, sizeof other) == 0);
    CHECK_EQ(s_srv.server.stats.letters, 2u);
    check_all_free();
}

/* Reads one after another, each started the moment the last one is done: the seat comes back
 * while the last close may still be on its way, and the next conversation takes another port. */
static void a_seat_is_used_again_at_once(void)
{
    unsigned n;

    bring_up(false, NULL);
    pattern(s_content, 2048u, 11u);
    CHECK(store_add("AGAIN:DATA", s_content, 2048u) >= 0);
    for (n = 0; n < 5u; n++)
    {
        uint32_t end = s_now + 60000u;
        client_init(0, (uint16_t)(2u + 2u * n));
        read_one(0, "AGAIN:DATA");
        while (s_sink[0].done_calls == 0 && s_now < end)
        {
            step();
        }
        CHECK_EQ(s_sink[0].result, 0);
        CHECK_EQ(s_sink[0].got, 2048u);
    }
    run_until_done(0, 0);
    CHECK_EQ(s_srv.server.stats.letters, 5u);
    CHECK_EQ(s_srv.stats.no_session, 0u);
    check_all_free();
}

/* The server frees a seat when session finished comes in, before its close is acknowledged.
 * Another client's letter that arrives in that gap takes the same seat, and must get a port of
 * its own: the close still in flight belongs to the old conversation. Started the moment the
 * seat is free, the second letter reaches the server ahead of the first client's acknowledgement
 * of the close (both in the same step, the letter first); the test measures that it did. */
static void a_letter_while_a_close_is_in_flight_gets_its_own_port(void)
{
    uint32_t end;

    bring_up(false, NULL);
    pattern(s_content, 3000u, 23u);
    CHECK(store_add("GAP:DATA", s_content, 3000u) >= 0);
    client_init(0, 2);
    client_init(1, 4);
    read_one(0, "GAP:DATA");
    end = s_now + 60000u;
    while (fa_server_seats_used(&s_srv.server) == 0u && s_now < end)
    {
        step();
    }
    while (fa_server_seats_used(&s_srv.server) != 0u && s_now < end)
    {
        step(); /* until session finished has come in */
    }
    read_one(1, "GAP:DATA");
    while (s_srv.server.stats.letters < 2u && s_now < end)
    {
        step();
    }
    /* The case really happened: when the letter came, the old port was still closing, and the
     * same seat (0, the lowest free) went to the new letter. */
    CHECK_EQ(s_closing_at_letter, 1u);
    CHECK_EQ(s_seats[0].used, true);
    run_until_done(2, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[1].result, 0);
    CHECK_EQ(s_sink[1].got, 3000u);
    CHECK(memcmp(s_sink[1].file, s_content, 3000u) == 0);
    check_all_free();
}

/* Every storage job answered 30 ms later. */
static void a_slow_store_is_waited_for(void)
{
    bring_up(false, NULL);
    s_store.slow = true;
    pattern(s_content, 6144u, 17u);
    CHECK(store_add("SLOW:DATA", s_content, 6144u) >= 0);
    client_init(0, 2);
    read_one(0, "SLOW:DATA");
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, 0);
    CHECK_EQ(s_sink[0].got, 6144u);
    CHECK(memcmp(s_sink[0].file, s_content, 6144u) == 0);
    CHECK(s_store.jobs_held >= 8u); /* reserve, open, info, 3 reads, close, release */
    check_all_free();
}

static void a_wrong_user_is_refused(void)
{
    bring_up(false, NULL);
    client_init(0, 2);
    CHECK_EQ(fa_client_read(&s_client[0], &s_a, SERVER_NODE, SERVER_NODE, "SYSTEM", "NOBODY", "",
                            "ALPHA:DATA", s_now),
             XMSG_OK);
    run_until_done(1, 60000u);
    CHECK_EQ(s_sink[0].result, FA_CLIENT_EREFUSED);
    CHECK_EQ(s_sink[0].sintran_error, FA_ERR_WRONG_PASSWORD);
    check_all_free();
}

int main(void)
{
    /* Every 7th write lost, every 11th sent twice, both ways: LAPB below sends them again. */
    const TestFaults lossy = {7u, 11u, 0u, 0u, false};

    a_file_is_read_whole(false, NULL);
    a_file_written_reads_back(false, NULL);
    a_name_with_a_user_in_front_is_split();
    quotes_after_the_user_mean_create();
    a_missing_file_is_refused();
    a_wrong_user_is_refused();
    a_listing_names_every_file(false);
    two_conversations_run_at_once();
    a_seat_is_used_again_at_once();
    a_letter_while_a_close_is_in_flight_gets_its_own_port();
    a_slow_store_is_waited_for();
    a_peer_restart_mid_transfer_is_survived();
    for (unsigned f = 2; f <= 9; f++)
    {
        a_restart_asked_by_the_server_is_survived(f);
    }
    a_count_reset_early_does_not_hold_back_acknowledgements();
    a_late_acknowledgement_makes_the_server_send_again();
    a_refused_frame_is_sent_again();
    a_real_xense_datagram_is_taken_by_the_node_and_the_port();
    a_stale_data_message_is_dropped_not_sent();
    a_frame_refused_again_and_again_is_given_up();
    a_file_is_read_whole(false, &lossy);
    a_file_written_reads_back(false, &lossy);

    CHECK_EQ(test_tcp_startup(), 0);
    a_file_is_read_whole(true, NULL);
    a_file_written_reads_back(true, NULL);
    a_listing_names_every_file(true);

    TEST_DONE();
}

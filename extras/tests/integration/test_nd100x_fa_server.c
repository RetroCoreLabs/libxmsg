/*
 * test_nd100x_fa_server.c - our COSMOS file server on a running SINTRAN machine's line: SINTRAN is
 * the client (design step 4, extras/docs/cosmos/file-server-design.md, section 5).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Our node joins the line as a system the machine knows (default node 19999, which D100 calls
 * D19999), and serves files from memory with the file server on its node (fa_server_xmsg.h). A
 * person, or a session at the machine's console, then types SINTRAN commands that name our
 * system, for example:
 *   LIST-FILES D19999(SYSTEM).
 *   COPY-FILE D19999(SYSTEM)."NEW:TXT",(SYSTEM)<a small file>        (SINTRAN writes to us)
 * and a COPY-FILE the other way round to read from us. Every storage job is printed with its
 * answer, and so is the XMSG log, so the run is the record of what a real SINTRAN asked.
 *
 * Environment (the line, node and count file as in test_nd100x_tad.c, see nd100x_line.h):
 *   ND100X_HDLC_HOST    host:port of the line (unset: SKIPPED, exit code 2)
 *   ND100X_FA_SERVE     set (to anything) to run this test; unset: SKIPPED. Kept apart from the
 *                       line so the other live tests never start a server by accident.
 *   ND100X_OUR_NODE     our node number (default 19999)
 *   ND100X_PEER_NODE    the machine's node number (default 100); asked at link-up to start the
 *                       frame counts again at 0
 *   ND100X_FA_SERVE_MS  how long to serve, in milliseconds (default 600000, ten minutes)
 *   ND100X_FA_SERVE_N   stop once this many conversations have ended (default 0: serve for the
 *                       whole time)
 *   ND100X_FA_OUT_DIR   write every file SINTRAN wrote to us into this folder (optional)
 *   ND100X_FLAGS1_FILE  the shared count file (default nd100x_tad.flags1)
 *
 * The files served: RCLIVE:TXT, 100 lines of text (3,000 bytes, two blocks), and RCLIVE2:DATA,
 * 5,000 bytes of a known pattern (three blocks).
 *
 * What is checked: at least one conversation came, none was left with a seat or port, the server
 * saw nothing it could not read, and the node saw no bad header. Whether SINTRAN was content is
 * read from its own screen; this test only prints our side.
 */
#define MAX_FILES     8u
#define MAX_FILE_SIZE 65536u
#define MAX_SEATS     4u
#define MAX_PORTS     6u

#include "libcosmos/fa/fa_server_xmsg.h"
#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg/xmsg_node.h"

#include "fa_test_store.h"
#include "integration/nd100x_line.h"
#include "pair/test_pair.h"
#include "test_util.h"

static void log_sink(void *ctx, XmsgLogCategory category, XmsgLogLevel level, const char *line)
{
    (void)ctx;
    printf("  [%d/%d] %s\n", (int)category, (int)level, line);
}

static FaServerXmsg s_srv;
static FaServerSeat s_seats[MAX_SEATS];
static FaServerXmsgPort s_ports[MAX_PORTS];

static void on_letter(void *ctx, const XmsgDatagram *dg, uint32_t now_ms)
{
    (void)ctx;
    printf("  letter from node %u system %u port 0x%04X, %u bytes\n", (unsigned)dg->hdr.src_node,
           (unsigned)dg->sub.src_system, (unsigned)dg->sub.src_port, (unsigned)dg->body_len);
    if (fa_server_xmsg_offer(&s_srv, dg, now_ms) == 0)
    {
        printf("  (not a letter for *FA-SERVER: not answered)\n");
    }
}

static void on_unhandled(void *ctx, const XmsgDatagram *dg)
{
    (void)ctx;
    printf("  unclaimed datagram from node %u system %u port 0x%04X to port 0x%04X, %u bytes\n",
           (unsigned)dg->hdr.src_node, (unsigned)dg->sub.src_system, (unsigned)dg->sub.src_port,
           (unsigned)dg->sub.dst_port, (unsigned)dg->body_len);
}

static void make_files(void)
{
    static uint8_t text[3000];
    static uint8_t data[5000];
    size_t at = 0;
    unsigned line = 1;
    uint32_t seed = 12345u;
    unsigned i;

    /* 30 bytes a line: "LIBXMSG LINE nnn OF RCLIVE    " ending CR LF. */
    while (at + 30u <= sizeof text)
    {
        char buf[31];
        snprintf(buf, sizeof buf, "LIBXMSG LINE %03u OF RCLIVE   ", line++);
        memcpy(text + at, buf, 28);
        text[at + 28] = '\r';
        text[at + 29] = '\n';
        at += 30u;
    }
    for (i = 0; i < sizeof data; i++)
    {
        seed = seed * 1103515245u + 12345u;
        data[i] = (uint8_t)(seed >> 16u);
    }
    CHECK(store_add("RCLIVE:TXT", text, (uint32_t)sizeof text) >= 0);
    CHECK(store_add("RCLIVE2:DATA", data, (uint32_t)sizeof data) >= 0);
}

/* Files SINTRAN wrote to us: the ones not made by make_files. */
static void save_written(const char *dir)
{
    unsigned i;
    for (i = 2; i < MAX_FILES; i++)
    {
        const StoreFile *f = &s_store.files[i];
        char path[512];
        char name[FA_SERVER_NAME_MAX];
        size_t k;
        FILE *out;
        if (!f->used)
        {
            continue;
        }
        printf("  written to us: %s, %u bytes\n", f->name, (unsigned)f->length);
        if (dir == NULL)
        {
            continue;
        }
        snprintf(name, sizeof name, "%s", f->name);
        for (k = 0; name[k] != '\0'; k++)
        {
            if (name[k] == ':')
            {
                name[k] = '.';
            }
        }
        snprintf(path, sizeof path, "%s/%s", dir, name);
        out = fopen(path, "wb");
        CHECK(out != NULL);
        if (out != NULL)
        {
            CHECK_EQ(fwrite(f->data, 1, f->length, out), (size_t)f->length);
            CHECK_EQ(fclose(out), 0);
        }
    }
}

int main(void)
{
    const char *spec = getenv("ND100X_HDLC_HOST");
    char host[128];
    uint16_t port;
    /* No buffering (Windows treats line buffering as full): the run is watched while it lasts (a file gets no output otherwise
     * until the end). */
    setvbuf(stdout, NULL, _IONBF, 0);
    if (spec == NULL || getenv("ND100X_FA_SERVE") == NULL ||
        !parse_host(spec, host, sizeof host, &port))
    {
        printf("SKIPPED: set ND100X_HDLC_HOST=host:port and ND100X_FA_SERVE=1\n");
        return 2;
    }
    uint16_t own = env_u16("ND100X_OUR_NODE", 19999);
    uint16_t peer = env_u16("ND100X_PEER_NODE", 100);
    uint32_t serve_ms = (uint32_t)strtoul(env_str("ND100X_FA_SERVE_MS", "600000"), NULL, 10);
    unsigned stop_after = (unsigned)strtoul(env_str("ND100X_FA_SERVE_N", "0"), NULL, 10);
    const char *out_dir = getenv("ND100X_FA_OUT_DIR");

    XmsgLogPort sink = {NULL, log_sink};
    xmsg_log_set_sink(&sink);
    xmsg_log_set_all_levels(XMSG_LOG_INFO);
    printf("[nd100x_fa_server] %s:%u as node %u, serving for %u ms\n", host, (unsigned)port,
           (unsigned)own, (unsigned)serve_ms);

    memset(&s_store, 0, sizeof s_store);
    for (unsigned i = 0; i < MAX_SEATS; i++)
    {
        s_store.open_file[i] = -1;
    }
    s_store.trace = true;
    make_files();

    CHECK_EQ(test_tcp_startup(), 0);
    s_sock = test_tcp_connect_host(host, port);
    if (s_sock == -1)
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
    cb.on_letter = on_letter;
    cb.unhandled = on_unhandled;
    CHECK_EQ(xmsg_node_init(&node, &cfg, &ports, &cb), XMSG_OK);

    FaServerXmsgConfig sc;
    memset(&sc, 0, sizeof sc);
    sc.server.seats = s_seats;
    sc.server.seat_count = MAX_SEATS;
    sc.server.storage.run = store_run;
    /* The token and the first conversation number are the program's choice (fa_server.h):
     * D102's token, and a small number as real servers use. */
    sc.server.first_conversation = 0x0004u;
    sc.server.token = 0x90BBu;
    sc.ports = s_ports;
    sc.port_count = MAX_PORTS;
    CHECK_EQ(fa_server_xmsg_init(&s_srv, &node, &sc), XMSG_OK);

    uint32_t start = test_now_ms();
    uint32_t now = start;
    bool was_ready = false;
    uint8_t chunk[2048];
    xmsg_node_link_start(&node, now);

    while (now - start < serve_ms)
    {
        now = test_now_ms();
        int r = test_tcp_read(s_sock, chunk, sizeof chunk);
        if (r < 0)
        {
            printf("  the line closed\n");
            break;
        }
        if (r > 0)
        {
            xmsg_node_feed(&node, chunk, (size_t)r, now);
        }
        xmsg_node_tick(&node, now);
        if (!was_ready && xmsg_node_is_ready(&node))
        {
            was_ready = true;
            printf("  link ready after %u ms: waiting for SINTRAN\n", (unsigned)(now - start));
            /* Start both counts again at 0 (a reachability request). The machine's count of
             * our frames is not known here: D100 showed "257" in LIST-SYSTEM while our count
             * file said 670 (8 December 2026), and a frame behind its count is dropped in
             * silence (xmsg_node.h). */
            CHECK_EQ(xmsg_node_resync(&node, peer, now), XMSG_OK);
        }
        if (stop_after != 0u && s_store.session_ends >= stop_after &&
            fa_server_seats_used(&s_srv.server) == 0u)
        {
            /* A little longer, so the last close is acknowledged. */
            uint32_t until = now + 2000u;
            while (now < until)
            {
                now = test_now_ms();
                r = test_tcp_read(s_sock, chunk, sizeof chunk);
                if (r > 0)
                {
                    xmsg_node_feed(&node, chunk, (size_t)r, now);
                }
                xmsg_node_tick(&node, now);
                test_tcp_wait_readable(s_sock, 10);
            }
            break;
        }
        test_tcp_wait_readable(s_sock, 10);
    }

    save_written(out_dir);
    unsigned attached = 0;
    for (unsigned i = 0; i < MAX_PORTS; i++)
    {
        attached += s_ports[i].base.attached ? 1u : 0u;
    }
    printf("  letters %u (again %u, refused full %u), requests %u, repeats %u, unsupported %u,"
           " malformed %u, unknown conversation %u\n",
           (unsigned)s_srv.server.stats.letters, (unsigned)s_srv.server.stats.letters_again,
           (unsigned)s_srv.server.stats.refused_full, (unsigned)s_srv.server.stats.requests,
           (unsigned)s_srv.server.stats.repeats, (unsigned)s_srv.server.stats.unsupported,
           (unsigned)s_srv.server.stats.malformed,
           (unsigned)s_srv.server.stats.unknown_conversation);
    printf("  frames out %u, resends %u, given up %u, stale dropped %u, no session %u,"
           " seats in use %u, ports attached %u\n",
           (unsigned)s_srv.stats.frames_out, (unsigned)s_srv.stats.resends,
           (unsigned)s_srv.stats.given_up, (unsigned)s_srv.stats.stale_dropped,
           (unsigned)s_srv.stats.no_session, fa_server_seats_used(&s_srv.server), attached);

    CHECK(was_ready);
    CHECK(s_srv.server.stats.letters > 0u);
    CHECK_EQ(fa_server_seats_used(&s_srv.server), 0u);
    CHECK_EQ(attached, 0u);
    CHECK_EQ(s_srv.server.stats.malformed, 0u);
    CHECK_EQ(node.stats.bad_headers, 0);
    xmsg_node_link_stop(&node, now);
    test_tcp_close(s_sock);
    TEST_DONE();
}

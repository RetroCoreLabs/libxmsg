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

/* ------------------------------------------------------------------------------------------- */
/* The store: the program's side of the server                                                  */
/* ------------------------------------------------------------------------------------------- */

typedef struct StoreFile
{
    bool used;
    char name[FA_SERVER_NAME_MAX]; /* "NAME:TYPE" */
    uint8_t data[MAX_FILE_SIZE];
    uint32_t length;
} StoreFile;

typedef struct Store
{
    StoreFile files[MAX_FILES];
    int open_file[MAX_SEATS]; /* index into files, -1 none */
    bool slow;                /* answer every job later (FA_STORAGE_PENDING) */
    FaServerJob *held[MAX_SEATS];
    uint32_t jobs;
    uint32_t jobs_held;
    uint32_t session_ends;
} Store;

static Store s_store;

static int store_find(const char *name)
{
    unsigned i;
    for (i = 0; i < MAX_FILES; i++)
    {
        if (s_store.files[i].used && strcmp(s_store.files[i].name, name) == 0)
        {
            return (int)i;
        }
    }
    return -1;
}

static int store_add(const char *name, const uint8_t *data, uint32_t length)
{
    unsigned i;
    for (i = 0; i < MAX_FILES; i++)
    {
        StoreFile *f = &s_store.files[i];
        if (!f->used)
        {
            f->used = true;
            snprintf(f->name, sizeof f->name, "%s", name);
            if (data != NULL)
            {
                memcpy(f->data, data, length);
            }
            f->length = length;
            return (int)i;
        }
    }
    return -1;
}

static void put_be16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8u);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    put_be16(p, v >> 16u);
    put_be16(p + 2, v & 0xFFFFu);
}

/* A 64-byte object entry as fa_entry_parse reads it: name and type ended by an apostrophe,
 * pages at 52, the length minus one at 56. */
static void store_entry(const StoreFile *f, uint16_t object, uint8_t *out)
{
    const char *colon = strchr(f->name, ':');
    size_t nlen = (colon != NULL) ? (size_t)(colon - f->name) : strlen(f->name);
    size_t tlen = (colon != NULL) ? strlen(colon + 1) : 0u;

    memset(out, 0, FA_OBJECT_ENTRY_SIZE);
    put_be16(out, 0x8000u);
    memcpy(out + 2, f->name, nlen);
    out[2 + nlen] = '\'';
    if (colon != NULL)
    {
        memcpy(out + 18, colon + 1, tlen);
        if (tlen < 4u)
        {
            out[18 + tlen] = '\'';
        }
    }
    put_be16(out + 22, object);
    put_be16(out + 24, object);
    put_be32(out + 52, (f->length + FA_BLOCK_SIZE - 1u) / FA_BLOCK_SIZE);
    put_be32(out + 56, (f->length == 0u) ? 0xFFFFFFFFu : f->length - 1u);
}

static void store_answer(FaServerJob *job)
{
    int *open = &s_store.open_file[job->seat];
    StoreFile *f = (*open >= 0) ? &s_store.files[*open] : NULL;
    unsigned i;

    switch (job->kind)
    {
    case FA_JOB_CHECK_USER:
        if (strcmp(job->user, "SYSTEM") != 0)
        {
            job->error = FA_ERR_WRONG_PASSWORD;
        }
        break;
    case FA_JOB_OPEN:
    {
        int at = store_find(job->name);
        if (job->create)
        {
            if (at >= 0)
            {
                job->error = FA_ERR_FILE_EXISTS;
                break;
            }
            at = store_add(job->name, NULL, 0);
        }
        if (at < 0)
        {
            job->error = FA_ERR_NO_SUCH_FILE;
            break;
        }
        *open = at;
        job->file_number = (uint16_t)(at + 1);
        job->length = s_store.files[at].length;
        break;
    }
    case FA_JOB_FILE_INFO:
        store_entry(f, (uint16_t)*open, job->entry);
        break;
    case FA_JOB_READ:
    {
        uint32_t from = job->value * FA_BLOCK_SIZE;
        memset(job->block, 0, FA_BLOCK_SIZE);
        if (from >= f->length)
        {
            job->error = FA_ERR_PAGE_NOT_IN_FILE;
            break;
        }
        memcpy(job->block, f->data + from,
               (f->length - from < FA_BLOCK_SIZE) ? f->length - from : FA_BLOCK_SIZE);
        break;
    }
    case FA_JOB_WRITE:
    {
        uint32_t from = job->value * FA_BLOCK_SIZE;
        if (from + FA_BLOCK_SIZE > MAX_FILE_SIZE)
        {
            job->error = FA_ERR_PAGE_NOT_IN_FILE;
            break;
        }
        memcpy(f->data + from, job->block, FA_BLOCK_SIZE);
        if (from + FA_BLOCK_SIZE > f->length)
        {
            f->length = from + FA_BLOCK_SIZE; /* until set end of file says otherwise */
        }
        break;
    }
    case FA_JOB_SET_END:
        f->length = job->value;
        break;
    case FA_JOB_CLOSE:
        *open = -1;
        break;
    case FA_JOB_NEXT_ENTRY:
        for (i = job->value; i < MAX_FILES; i++)
        {
            StoreFile *g = &s_store.files[i];
            if (g->used && (job->name[0] == '\0' || strcmp(job->name, g->name) == 0))
            {
                job->user_index = 1;
                job->object_index = (uint16_t)i;
                store_entry(g, (uint16_t)i, job->entry);
                return;
            }
        }
        job->error = FA_ERR_END_OF_DIRECTORY;
        break;
    case FA_JOB_DIRECTORY:
        memset(job->entry, 0, sizeof job->entry);
        memcpy(job->entry + 10, "PACK-ONE'", 9);
        break;
    case FA_JOB_USER:
        snprintf(job->found_name, sizeof job->found_name, "%s", "SYSTEM");
        break;
    case FA_JOB_SESSION_END:
        s_store.session_ends++;
        *open = -1;
        break;
    case FA_JOB_RELEASE:
    case FA_JOB_NONE:
        break;
    }
}

static int store_run(void *ctx, FaServerJob *job)
{
    (void)ctx;
    s_store.jobs++;
    if (s_store.slow && job->kind != FA_JOB_SESSION_END)
    {
        s_store.held[job->seat] = job;
        s_store.jobs_held++;
        return FA_STORAGE_PENDING;
    }
    store_answer(job);
    return FA_STORAGE_DONE;
}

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

static void feed(XmsgNode *n, int side)
{
    uint8_t chunk[512];
    size_t got;

    if (s_tcp)
    {
        int r;
        while ((r = test_tcp_read(s_tcpp.sock[side], chunk, sizeof chunk)) > 0)
        {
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
    s_now++;
    if (s_tcp)
    {
        (void)test_tcp_wait_readable(s_tcpp.sock[1], 0);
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
    a_missing_file_is_refused();
    a_wrong_user_is_refused();
    a_listing_names_every_file(false);
    two_conversations_run_at_once();
    a_seat_is_used_again_at_once();
    a_letter_while_a_close_is_in_flight_gets_its_own_port();
    a_slow_store_is_waited_for();
    a_file_is_read_whole(false, &lossy);
    a_file_written_reads_back(false, &lossy);

    CHECK_EQ(test_tcp_startup(), 0);
    a_file_is_read_whole(true, NULL);
    a_file_written_reads_back(true, NULL);
    a_listing_names_every_file(true);

    TEST_DONE();
}

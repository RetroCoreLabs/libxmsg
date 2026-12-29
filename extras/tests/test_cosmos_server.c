/*
 * test_cosmos_server.c - the COSMOS file server (libcosmos fa_server) against the captures.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The server against the captures (extras/docs/libraries/libcosmos.md): every client message of
 * the five captures in vectors/fa_*.h is fed to our server, and what the server sends must be the real server's
 * messages, byte for byte and in order. The storage answers from the capture: the file's bytes,
 * its object entries and its directory entry are what the real server sent, so what is tested is
 * where the server puts them, its counters, tokens and replies.
 *
 * Two kinds of bytes are not compared, and each is proven to be what this says it is:
 *  - the pad byte that makes a message even, after F2 00FF. A real server leaves whatever was in
 *    its buffer there (A2, 8C, 00, 0A, 53 in these captures); ours is 0.
 *  - the bytes after the apostrophe in a user reply's 16-byte name slot. The test checks that the
 *    real server's bytes there EQUAL its previous reply's bytes at the same offsets, i.e. are
 *    left over in its buffer; ours are 0.
 *
 * This program links cosmos::server alone (with cosmos::common): it also proves the server
 * needs nothing from libxmsg.
 */
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "libcosmos/fa/fa_server.h"
#include "libcosmos/qform/qform.h"
#include "test_util.h"
#include "vectors/fa_list_d100_d102.h"
#include "vectors/fa_open_error_d100_d102.h"
#include "vectors/fa_read_d100_d102.h"
#include "vectors/fa_stat_d102_d100.h"
#include "vectors/fa_write_d100_d102.h"

#define N_OF(a)  (sizeof(a) / sizeof((a)[0]))
#define MAX_BODY 1100u
#define QUEUE    64u

/* ------------------------------------------------------------------------------------------- */
/* What the server sends: a queue the replay takes from.                                        */
/* ------------------------------------------------------------------------------------------- */

typedef struct Sent
{
    uint8_t b[MAX_BODY];
    size_t len;
    uint32_t carrier_ref;
} Sent;

static Sent s_sent[QUEUE];
static size_t s_sent_head;
static size_t s_sent_tail;
static bool s_sent_overflow;

static void on_send(void *ctx, uint32_t carrier_ref, unsigned seat, const uint8_t *body, size_t len)
{
    Sent *m;

    (void)ctx;
    (void)seat;
    if (s_sent_tail - s_sent_head >= QUEUE || len > MAX_BODY)
    {
        s_sent_overflow = true;
        return;
    }
    m = &s_sent[s_sent_tail % QUEUE];
    memcpy(m->b, body, len);
    m->len = len;
    m->carrier_ref = carrier_ref;
    s_sent_tail++;
}

static void sent_clear(void)
{
    s_sent_head = 0;
    s_sent_tail = 0;
    s_sent_overflow = false;
}

static size_t sent_count(void)
{
    return s_sent_tail - s_sent_head;
}

static const Sent *sent_take(void)
{
    if (s_sent_head == s_sent_tail)
    {
        return NULL;
    }
    return &s_sent[s_sent_head++ % QUEUE];
}

/* ------------------------------------------------------------------------------------------- */
/* The capture being replayed                                                                   */
/* ------------------------------------------------------------------------------------------- */

typedef struct Case
{
    const FaVectorEvent *ev;
    size_t n;
    uint16_t first_conversation; /* the conversation number in the captured confirm */
    uint16_t token;              /* the token on the captured replies */
    const char *user;            /* the reserve's user, as our server reads it */
    const char *open_name;       /* NULL when the capture opens nothing */
    char open_access;
    bool open_create;
    uint16_t open_option;
    uint16_t open_error;
    uint16_t file_number;
    uint32_t file_length;
    uint32_t end_of_file;  /* the length a set-end-of-file names, 0 when none */
    const char *walk_user; /* NULL when the capture walks no directory */
    const char *walk_name;
} Case;

static const Case *s_case;
static size_t s_pos;           /* the client event being fed */
static uint32_t s_next_block;  /* the block a read or write must ask for next */
static uint32_t s_next_cursor; /* the object index a walk must go on from */
static unsigned s_jobs;        /* storage calls */
static bool s_pending;         /* the storage answers later */
static FaServerJob *s_held;    /* the job held while pending */

static size_t ev_bytes(size_t i, uint8_t *out)
{
    int len = test_hex_to_bytes(s_case->ev[i].hex, out, MAX_BODY);
    return len < 0 ? 0u : (size_t)len;
}

static bool is_data(size_t len)
{
    return len == FA_DATA_MESSAGE_SIZE;
}

/* The next captured server reply (07F0, not a data message) after the current event: the reply
 * to the request being answered. */
static size_t reply_after(uint8_t *out)
{
    size_t j;

    for (j = s_pos + 1u; j < s_case->n; j++)
    {
        size_t len;
        if (s_case->ev[j].who != 'S')
        {
            continue;
        }
        len = ev_bytes(j, out);
        if (len >= 2u && out[0] == 0x07 && out[1] == 0xF0 && !is_data(len))
        {
            return len;
        }
    }
    return 0;
}

/* The k-th captured data message of `who` after (who 'S') or before (who 'C') the current event. */
static bool data_near(char who, unsigned k, uint8_t *out)
{
    size_t j;
    unsigned seen = 0;

    if (who == 'S')
    {
        for (j = s_pos + 1u; j < s_case->n; j++)
        {
            if (s_case->ev[j].who == 'S' && is_data(ev_bytes(j, out)) && seen++ == k)
            {
                return true;
            }
        }
        return false;
    }
    for (j = s_pos + 1u; j-- > 0u;)
    {
        if (s_case->ev[j].who == 'C' && is_data(ev_bytes(j, out)) && seen++ == k)
        {
            return true;
        }
    }
    return false;
}

/* The first byte string inside field 2's constructed value of a captured reply. */
static const uint8_t *field2_string(const uint8_t *body, size_t len, size_t want)
{
    FaReply r;
    QformItem it;
    QformReader rd;

    if (!fa_reply_parse(body, len, &r) || !qform_find_field(r.fields, r.fields_len, 2, &it))
    {
        return NULL;
    }
    qform_reader_init(&rd, it.value, it.len);
    while (qform_reader_next(&rd, &it))
    {
        if (it.cls == QFORM_CLASS_STRING && it.len == want)
        {
            return it.value;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------------- */
/* The storage                                                                                  */
/* ------------------------------------------------------------------------------------------- */

static void storage_answer(FaServerJob *job)
{
    uint8_t body[MAX_BODY];
    uint8_t c1[MAX_BODY];
    uint8_t c2[MAX_BODY];
    size_t len;
    FaReply r;
    const uint8_t *p;

    switch (job->kind)
    {
    case FA_JOB_CHECK_USER:
        CHECK(strcmp(job->user, s_case->user) == 0);
        CHECK_EQ(job->password, 0); /* every capture logs in with no password */
        break;
    case FA_JOB_OPEN:
        CHECK(s_case->open_name != NULL && strcmp(job->name, s_case->open_name) == 0);
        CHECK_EQ(job->access, s_case->open_access);
        CHECK_EQ(job->create, s_case->open_create);
        CHECK_EQ(job->open_option, s_case->open_option);
        job->error = s_case->open_error;
        job->file_number = s_case->file_number;
        job->length = s_case->file_length;
        break;
    case FA_JOB_FILE_INFO:
        len = reply_after(body);
        p = field2_string(body, len, FA_OBJECT_ENTRY_SIZE);
        CHECK(p != NULL);
        if (p != NULL)
        {
            memcpy(job->entry, p, FA_OBJECT_ENTRY_SIZE);
        }
        break;
    case FA_JOB_READ:
        CHECK_EQ(job->value, s_next_block);
        s_next_block++;
        CHECK(data_near('S', 0, c1) && data_near('S', 1, c2));
        memcpy(job->block, c1 + FA_ENVELOPE_SIZE, FA_DATA_BYTES);
        memcpy(job->block + FA_DATA_BYTES, c2 + FA_ENVELOPE_SIZE, FA_DATA_BYTES);
        break;
    case FA_JOB_WRITE:
        /* What we received must be the client's two data messages, in order. */
        CHECK_EQ(job->value, s_next_block);
        s_next_block++;
        CHECK(data_near('C', 1, c1) && data_near('C', 0, c2));
        CHECK(memcmp(job->block, c1 + FA_ENVELOPE_SIZE, FA_DATA_BYTES) == 0);
        CHECK(memcmp(job->block + FA_DATA_BYTES, c2 + FA_ENVELOPE_SIZE, FA_DATA_BYTES) == 0);
        break;
    case FA_JOB_SET_END:
        CHECK_EQ(job->value, s_case->end_of_file);
        break;
    case FA_JOB_NEXT_ENTRY:
        CHECK(s_case->walk_user != NULL && strcmp(job->user, s_case->walk_user) == 0);
        CHECK(s_case->walk_name != NULL && strcmp(job->name, s_case->walk_name) == 0);
        CHECK_EQ(job->value, s_next_cursor);
        len = reply_after(body);
        CHECK(fa_reply_parse(body, len, &r));
        if (r.refused)
        {
            job->error = r.error;
            break;
        }
        CHECK(fa_reply_walk_entry(&r, &job->user_index, &job->object_index, &p));
        memcpy(job->entry, p, FA_OBJECT_ENTRY_SIZE);
        s_next_cursor = job->object_index + 1u;
        break;
    case FA_JOB_DIRECTORY:
        CHECK_EQ(job->value, 0);
        len = reply_after(body);
        p = field2_string(body, len, 42u);
        CHECK(p != NULL);
        if (p != NULL)
        {
            memcpy(job->entry, p, 42u);
        }
        break;
    case FA_JOB_USER:
        CHECK_EQ(job->value, 0);
        strcpy(job->found_name, "SYSTEM");
        break;
    case FA_JOB_CLOSE:
    case FA_JOB_RELEASE:
    case FA_JOB_SESSION_END:
    case FA_JOB_NONE:
    default:
        break;
    }
}

static int storage_run(void *ctx, FaServerJob *job)
{
    (void)ctx;
    s_jobs++;
    storage_answer(job);
    if (s_pending)
    {
        s_held = job;
        return FA_STORAGE_PENDING;
    }
    return FA_STORAGE_DONE;
}

/* ------------------------------------------------------------------------------------------- */
/* Comparing one message                                                                        */
/* ------------------------------------------------------------------------------------------- */

/* The offset of a user reply's name slot: envelope 8, 92 op 92 seq 6, F2 0002 3, 8C 12 2,
 * B0 10 2. */
#define USER_SLOT_AT 21u

static bool is_user_reply(const uint8_t *b, size_t len)
{
    return len >= USER_SLOT_AT + 16u && b[9] == 0x00 && b[10] == 0x0C && b[17] == 0x8C &&
           b[18] == 0x12 && b[19] == 0xB0 && b[20] == 0x10;
}

static bool same_message(const uint8_t *ours, size_t ours_len, const uint8_t *real, size_t real_len,
                         const uint8_t *prev_real, size_t prev_len)
{
    bool mask[MAX_BODY];
    size_t i;

    if (ours_len != real_len)
    {
        return false;
    }
    memset(mask, 0, sizeof mask);
    /* The pad byte after F2 00FF. */
    if (real_len >= 5u && real[0] == 0x07 && real[1] == 0xF0 && !is_data(real_len) &&
        real[real_len - 4u] == 0xF2 && real[real_len - 3u] == 0x00 && real[real_len - 2u] == 0xFF)
    {
        if (ours[real_len - 1u] != 0u)
        {
            return false;
        }
        mask[real_len - 1u] = true;
    }
    /* The user slot after the apostrophe: proven left over from the previous reply. */
    if (is_user_reply(real, real_len))
    {
        const uint8_t *apos = memchr(real + USER_SLOT_AT, '\'', 16u);
        if (apos == NULL)
        {
            return false;
        }
        for (i = (size_t)(apos - real) + 1u; i < USER_SLOT_AT + 16u; i++)
        {
            if (prev_real == NULL || i >= prev_len || real[i] != prev_real[i] || ours[i] != 0u)
            {
                return false;
            }
            mask[i] = true;
        }
    }
    for (i = 0; i < real_len; i++)
    {
        if (!mask[i] && ours[i] != real[i])
        {
            return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------------------------------------- */
/* The replay                                                                                   */
/* ------------------------------------------------------------------------------------------- */

#define CARRIER_REF 0x5100u

static FaServerSeat s_seats[2];
static FaServer s_server;

static void server_start(const Case *c)
{
    FaServerConfig cfg;

    memset(&cfg, 0, sizeof cfg);
    cfg.seats = s_seats;
    cfg.seat_count = (unsigned)N_OF(s_seats);
    cfg.storage.run = storage_run;
    cfg.deliver = on_send;
    cfg.first_conversation = c->first_conversation;
    cfg.token = c->token;
    CHECK(fa_server_init(&s_server, &cfg));
    s_case = c;
    s_next_block = 0;
    s_next_cursor = 0;
    s_jobs = 0;
    s_held = NULL;
    sent_clear();
}

/* Feed every client message; check every server message. Returns true when all matched. */
static bool replay(const Case *c, bool pending)
{
    uint8_t body[MAX_BODY];
    uint8_t prev[MAX_BODY];
    size_t prev_len = 0;
    size_t i;
    bool ok = true;

    server_start(c);
    s_pending = pending;
    for (i = 0; i < c->n && ok; i++)
    {
        size_t len = ev_bytes(i, body);
        s_pos = i;
        if (c->ev[i].who == 'C')
        {
            if (i == 0u)
            {
                CHECK_EQ(fa_server_letter(&s_server, CARRIER_REF, body, len), 0);
            }
            else
            {
                fa_server_message(&s_server, body, len);
            }
            if (s_held != NULL)
            {
                /* Slow storage: nothing but the short ack may have gone out yet. */
                FaServerJob *job = s_held;
                s_held = NULL;
                fa_server_job_done(&s_server, job);
            }
            continue;
        }
        {
            const Sent *m = sent_take();
            if (m == NULL)
            {
                printf("  event %u: the server sent nothing, the capture has: %s\n", (unsigned)i,
                       c->ev[i].hex);
                ok = false;
                break;
            }
            CHECK_EQ(m->carrier_ref, CARRIER_REF);
            if (!same_message(m->b, m->len, body, len, prev_len != 0u ? prev : NULL, prev_len))
            {
                printf("  event %u differs\n    ours (%u): ", (unsigned)i, (unsigned)m->len);
                test_print_hex(m->b, m->len);
                printf("\n    real (%u): %s\n", (unsigned)len, c->ev[i].hex);
                ok = false;
            }
            if (len >= 2u && body[0] == 0x07 && body[1] == 0xF0 && !is_data(len))
            {
                memcpy(prev, body, len);
                prev_len = len;
            }
        }
    }
    if (ok && sent_count() != 0u)
    {
        printf("  the server sent %u message(s) more than the capture\n", (unsigned)sent_count());
        ok = false;
    }
    CHECK(!s_sent_overflow);
    CHECK_EQ(s_server.stats.unsupported, 0);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(fa_server_seats_used(&s_server), 0); /* session finished frees the seat */
    return ok;
}

static const Case k_read = {k_fa_read_events,
                            N_OF(k_fa_read_events),
                            0x0042,
                            0x90BB,
                            "SYSTEM",
                            "PATCH-FILE:OUT",
                            'T',
                            false,
                            0,
                            0,
                            0x0040,
                            0x45F1,
                            0,
                            NULL,
                            NULL};

static const Case k_write = {k_fa_write_events,
                             N_OF(k_fa_write_events),
                             0x0044,
                             0x90BB,
                             "SYSTEM",
                             "WRTEST1:OUT",
                             'W',
                             true,
                             1,
                             0,
                             0x0040,
                             0,
                             0x45F1,
                             NULL,
                             NULL};

static const Case k_open_error = {k_fa_open_error_events,
                                  N_OF(k_fa_open_error_events),
                                  0x0045,
                                  0x90BB,
                                  "SYSTEM",
                                  "NO-SUCH-FILE:OUT",
                                  'U',
                                  false,
                                  0,
                                  FA_ERR_NO_SUCH_FILE,
                                  0,
                                  0,
                                  0,
                                  NULL,
                                  NULL};

/* The listing's walk block is "(SYS)'" and bytes left in the client's buffer; its reserve names
 * the user "SYS'EM'" (also left over), read up to the apostrophe. */
static const Case k_list = {k_fa_list_events,
                            N_OF(k_fa_list_events),
                            0x0008,
                            0x90BB,
                            "SYS",
                            NULL,
                            0,
                            false,
                            0,
                            0,
                            0,
                            0,
                            0,
                            "SYS",
                            ""};

static const Case k_stat = {k_fa_stat_events,
                            N_OF(k_fa_stat_events),
                            0x0046,
                            0x9081,
                            "SYSTEM",
                            NULL,
                            0,
                            false,
                            0,
                            0,
                            0,
                            0,
                            0,
                            "SYSTEM",
                            "SINTRAN:DATA"};

static void read_matches_the_real_server(void)
{
    CHECK(replay(&k_read, false));
    CHECK_EQ(s_next_block, 9); /* PATCH-FILE:OUT, 17905 bytes: nine blocks */
}

static void write_matches_the_real_server(void)
{
    CHECK(replay(&k_write, false));
    CHECK_EQ(s_next_block, 9);
}

/* sintranx, 9 December 2026: a real D100 writes with the access character E (or 2) where the
 * capture has W. Field 3 of the open (0001) is what the capture's write carries besides the W, so
 * a write is told by that and the reply must not name a length even when the storage knows one
 * (an overwrite of a file that exists). The request is the captured one with W changed to E, and
 * the expected reply is the captured one. */
static void a_write_opened_with_e_gets_no_length(void)
{
    static FaVectorEvent ev[N_OF(k_fa_write_events)];
    static char hex[256];
    const char *want = "222757F20003";
    char *at;
    Case c = k_write;
    size_t i;

    for (i = 0; i < N_OF(k_fa_write_events); i++)
    {
        ev[i] = k_fa_write_events[i];
    }
    CHECK(strlen(ev[6].hex) < sizeof hex);
    strcpy(hex, ev[6].hex);
    at = strstr(hex, want);
    CHECK(at != NULL);
    if (at != NULL)
    {
        at[4] = '4'; /* 57 is W, 45 is E */
        at[5] = '5';
    }
    ev[6].hex = hex;
    c.ev = ev;
    c.open_access = 'E';
    c.file_length = 1234u;
    CHECK(replay(&c, false));
}

static void refused_open_matches_the_real_server(void)
{
    CHECK(replay(&k_open_error, false));
}

static void listing_matches_the_real_server(void)
{
    CHECK(replay(&k_list, false));
}

static void statistics_matches_the_real_server(void)
{
    CHECK(replay(&k_stat, false));
}

/* The same five, with storage that answers later (a slow card on a board). */
static void slow_storage_gives_the_same_messages(void)
{
    CHECK(replay(&k_read, true));
    CHECK(replay(&k_write, true));
    CHECK(replay(&k_open_error, true));
    CHECK(replay(&k_list, true));
    CHECK(replay(&k_stat, true));
    s_pending = false;
}

/* ------------------------------------------------------------------------------------------- */
/* Repeats, a full server, requests it does not know                                            */
/* ------------------------------------------------------------------------------------------- */

static void feed(size_t i)
{
    uint8_t body[MAX_BODY];
    size_t len = ev_bytes(i, body);

    s_pos = i;
    if (i == 0u)
    {
        (void)fa_server_letter(&s_server, CARRIER_REF, body, len);
    }
    else
    {
        fa_server_message(&s_server, body, len);
    }
}

static void a_repeated_letter_gets_the_same_confirm_and_no_new_seat(void)
{
    const Sent *a;
    const Sent *b;

    server_start(&k_read);
    s_pending = false;
    feed(0);
    feed(0);
    CHECK_EQ(sent_count(), 2);
    a = sent_take();
    b = sent_take();
    CHECK(a != NULL && b != NULL && a->len == 8u && b->len == 8u && memcmp(a->b, b->b, 8) == 0);
    CHECK_EQ(fa_server_seats_used(&s_server), 1);
    CHECK_EQ(s_server.stats.letters, 1);
    CHECK_EQ(s_server.stats.letters_again, 1);
}

static void a_repeated_request_gets_the_same_answer_and_no_storage_call(void)
{
    uint8_t first[4][MAX_BODY];
    size_t first_len[4];
    unsigned jobs;
    unsigned k;

    /* Up to the block read (event 18 of the read capture), then the read once more. */
    server_start(&k_read);
    s_pending = false;
    feed(0);
    feed(2);
    feed(6);
    feed(10);
    feed(14);
    sent_clear();
    feed(18);
    CHECK_EQ(sent_count(), 4); /* ack, reply, two data messages */
    for (k = 0; k < 4u && sent_count() != 0u; k++)
    {
        const Sent *m = sent_take();
        memcpy(first[k], m->b, m->len);
        first_len[k] = m->len;
    }
    jobs = s_jobs;
    feed(18);
    CHECK_EQ(s_jobs, jobs);
    CHECK_EQ(s_server.stats.repeats, 1);
    CHECK_EQ(sent_count(), 4);
    for (k = 0; k < 4u && sent_count() != 0u; k++)
    {
        const Sent *m = sent_take();
        CHECK(m->len == first_len[k] && memcmp(m->b, first[k], m->len) == 0);
    }
}

/* The write capture up to and with the write request (event 14): letter, reserve, open, set block
 * size, then the write of block 0. Events 15 and 17 are the block's two data messages. */
static void write_up_to_the_request(void)
{
    server_start(&k_write);
    s_pending = false;
    feed(0);
    feed(2);
    feed(6);
    feed(10);
    feed(14);
}

/* defect S4. A data message the client sends again (it did not see our ack) must not be taken
 * as the block's next half: the write would run on the first half twice. The ack is sent again
 * and nothing else changes. What a real server answers is NOT measured; the same ack again is
 * the choice that changes nothing, as for a repeated request. */
static void a_repeated_first_data_message_is_not_taken_as_the_second_half(void)
{
    unsigned jobs;

    write_up_to_the_request();
    feed(15);
    sent_clear();
    feed(15); /* again */
    CHECK_EQ(s_server.stats.repeats, 1);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(sent_count(), 1); /* the ack again */
    jobs = s_jobs;
    feed(17); /* the real second half */
    CHECK_EQ(s_jobs, jobs + 1u);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(s_next_block, 1u); /* storage_answer checked both halves against the capture */
}

/* The write request sent again while the server waits for the block's data: the byte count must
 * not restart and the data already taken must stay. */
static void a_repeated_write_request_while_waiting_for_data_changes_nothing(void)
{
    unsigned jobs;

    write_up_to_the_request();
    feed(15);
    sent_clear();
    jobs = s_jobs;
    feed(14); /* the write request again */
    CHECK_EQ(s_server.stats.repeats, 1);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(s_jobs, jobs);
    CHECK_EQ(sent_count(), 1); /* the ack again */
    feed(17);
    CHECK_EQ(s_jobs, jobs + 1u);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(s_next_block, 1u);
}

/* The second data message sent again after the write has started (the ack was lost): no second
 * write, the ack again. */
static void a_repeated_second_data_message_does_not_write_again(void)
{
    unsigned jobs;

    write_up_to_the_request();
    feed(15);
    feed(17);
    jobs = s_jobs;
    sent_clear();
    feed(17);
    CHECK_EQ(s_jobs, jobs);
    CHECK_EQ(s_server.stats.repeats, 1);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(sent_count(), 1);
}

/* A request sent again while its job is still out (a slow card): the ack again, no second job,
 * and the one answer still comes when the job is done. */
static void a_repeated_request_while_the_job_is_out_gets_the_ack_again(void)
{
    unsigned jobs;

    static const size_t up_to[] = {0, 2, 6, 10, 14};
    size_t k;

    server_start(&k_read);
    s_pending = true;
    for (k = 0; k < sizeof up_to / sizeof up_to[0]; k++)
    {
        feed(up_to[k]);
        if (s_held != NULL) /* every earlier request is answered before the next one */
        {
            FaServerJob *job = s_held;
            s_held = NULL;
            fa_server_job_done(&s_server, job);
        }
    }
    sent_clear();
    feed(18); /* the block read: the job is held */
    CHECK(s_held != NULL);
    CHECK_EQ(sent_count(), 1); /* the ack only */
    jobs = s_jobs;
    feed(18);
    CHECK_EQ(s_jobs, jobs);
    CHECK_EQ(s_server.stats.repeats, 1);
    CHECK_EQ(s_server.stats.malformed, 0);
    CHECK_EQ(sent_count(), 2); /* the ack again */
    {
        FaServerJob *job = s_held;
        s_held = NULL;
        fa_server_job_done(&s_server, job);
    }
    CHECK_EQ(sent_count(), 5); /* two acks, the reply and the two data messages */
    s_pending = false;
}

/* The real server's short-ack counter wraps at 0x7F: 7E 7F 00 01 (a raw trace of a D102-style
 * server on a private copy of D100, 226 acks read in order, 9 December 2026; the real D100's own
 * trace had bit 7 clear on every one). Ours counted as a whole byte (7F 80 81). The seat's count
 * is set near the top, then three requests are answered: the acks must read 7F 00 01. */
static void the_short_ack_counter_wraps_at_7f(void)
{
    const Sent *m;
    uint8_t seen[3];
    unsigned got = 0;

    server_start(&k_read);
    s_pending = false;
    feed(0);
    s_server.cfg.seats[0].ack_count = 0x7Eu; /* the next ack is 0x7F */
    sent_clear();
    feed(2);
    feed(6);
    feed(10);
    while ((m = sent_take()) != NULL && got < 3u)
    {
        if (m->len == 8u && m->b[0] == 0x07 && m->b[1] == 0xA2)
        {
            seen[got++] = m->b[4];
        }
    }
    CHECK_EQ(got, 3u);
    CHECK_EQ(seen[0], 0x7Fu);
    CHECK_EQ(seen[1], 0x00u);
    CHECK_EQ(seen[2], 0x01u);
}

static void a_full_server_takes_no_more_letters(void)
{
    uint8_t body[MAX_BODY];
    size_t len;

    server_start(&k_read);
    s_pending = false;
    len = ev_bytes(0, body);
    CHECK_EQ(fa_server_letter(&s_server, 1, body, len), 0);
    CHECK_EQ(fa_server_letter(&s_server, 2, body, len), 1);
    CHECK_EQ(fa_server_letter(&s_server, 3, body, len), -1);
    CHECK_EQ(s_server.stats.refused_full, 1);
    CHECK_EQ(sent_count(), 2);
}

static void an_unknown_request_is_acknowledged_counted_and_not_answered(void)
{
    uint8_t body[64];
    int len;

    server_start(&k_read);
    s_pending = false;
    feed(0);
    sent_clear();
    /* Operation 0x0004, which no capture shows, as the read capture's client would send it. */
    len = test_hex_to_bytes("07F000428000D761920004920001F200FF00", body, sizeof body);
    fa_server_message(&s_server, body, (size_t)len);
    CHECK_EQ(sent_count(), 1);
    CHECK_EQ(s_server.stats.unsupported, 1);
    CHECK_EQ(s_jobs, 0);
}

static void a_message_for_no_conversation_is_counted(void)
{
    uint8_t body[64];
    int len;

    server_start(&k_read);
    s_pending = false;
    len = test_hex_to_bytes("07F000998000D761920002920001F200FF00", body, sizeof body);
    fa_server_message(&s_server, body, (size_t)len);
    CHECK_EQ(sent_count(), 0);
    CHECK_EQ(s_server.stats.unknown_conversation, 1);
}

int main(void)
{
    read_matches_the_real_server();
    write_matches_the_real_server();
    a_write_opened_with_e_gets_no_length();
    refused_open_matches_the_real_server();
    listing_matches_the_real_server();
    statistics_matches_the_real_server();
    slow_storage_gives_the_same_messages();
    a_repeated_letter_gets_the_same_confirm_and_no_new_seat();
    a_repeated_request_gets_the_same_answer_and_no_storage_call();
    a_repeated_first_data_message_is_not_taken_as_the_second_half();
    a_repeated_write_request_while_waiting_for_data_changes_nothing();
    a_repeated_second_data_message_does_not_write_again();
    a_repeated_request_while_the_job_is_out_gets_the_ack_again();
    the_short_ack_counter_wraps_at_7f();
    a_full_server_takes_no_more_letters();
    an_unknown_request_is_acknowledged_counted_and_not_answered();
    a_message_for_no_conversation_is_counted();
    TEST_DONE();
}

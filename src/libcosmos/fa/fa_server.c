/*
 * fa_server.c - a COSMOS file-access server, without a carrier. See fa_server.h.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Every reply shape here is MEASURED in extras/tests/vectors/fa_*.h unless its comment says
 * otherwise; test_cosmos_fa.c replays those captures against this file.
 */
#include "libcosmos/fa/fa_server.h"

#include <string.h>

#include "libcosmos/qform/qform.h"

/* The connect letter: serial, XSLET (65), then the length of the two string parameters. */
#define LETTER_XSLET    0x41u
#define LETTER_SERVICE  "*FA-SERVER"
#define LETTER_EXTRA_ID 0x07E2u

/* The confirm's last word: 6400 in every real confirm, whoever talks (xmsg-decode skill:
 * "a CONSTANT of unknown meaning - not a system number"). */
#define CONFIRM_TRAILER 0x6400u

/* The third value of a walk reply and the value after a directory entry: 0001 in every
 * captured reply (listing D102, statistics D100). Meaning NOT known; sent as captured. */
#define WALK_REPLY_UNKNOWN      0x0001u
#define DIRECTORY_REPLY_UNKNOWN 0x0001u

/* Bytes of a directory entry and of a user name slot in their replies (captured: B0 2A, B0 10). */
#define DIRECTORY_ENTRY_SIZE 42u
#define USER_SLOT_SIZE       16u

/* The session-finished message: 0782 <conversation> <word> 8000 0000. */
#define SESSION_FINISHED_SIZE 10u

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)((unsigned)p[0] << 8u | p[1]);
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8u);
    p[1] = (uint8_t)(v & 0xFFu);
}

static unsigned seat_index(const FaServer *s, const FaServerSeat *seat)
{
    return (unsigned)(seat - s->cfg.seats);
}

static void send_body(FaServer *s, FaServerSeat *seat, const uint8_t *body, size_t len)
{
    s->cfg.deliver(s->cfg.deliver_ctx, seat->carrier_ref, seat_index(s, seat), body, len);
}

static FaServerSeat *find_seat(FaServer *s, uint16_t conversation)
{
    unsigned i;

    for (i = 0; i < s->cfg.seat_count; i++)
    {
        if (s->cfg.seats[i].used && s->cfg.seats[i].conversation == conversation)
        {
            return &s->cfg.seats[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------------- */
/* Building what we send                                                                        */
/* ------------------------------------------------------------------------------------------- */

/* A short ack for the message just received: 07A2 <client word> <count> 00 922A. The count
 * starts at 1 and goes up by one for every request and data message received (read capture:
 * 01 to 0F; write capture: one per request and one per data message). Past 127: BUGS.md S2. */
static void send_ack(FaServer *s, FaServerSeat *seat, uint8_t *keep)
{
    FaEnvelope e;
    uint8_t ack[FA_ENVELOPE_SIZE];

    /* 7E 7F 00 01: the real server's count wraps at 0x7F, bit 7 never set (raw trace of 226 acks,
     * 9 December 2026; BUGS.md S2). */
    seat->ack_count = (uint8_t)((seat->ack_count + 1u) & 0x7Fu);
    e.type = FA_TYPE_SHORT_ACK;
    e.conversation = seat->client_word;
    e.counter = seat->ack_count;
    e.token = FA_TOKEN_SERVER_ACK;
    fa_envelope_write(ack, &e);
    if (keep != NULL)
    {
        memcpy(keep, ack, sizeof ack);
    }
    send_body(s, seat, ack, sizeof ack);
}

/* Start a reply in s->out: envelope, 92 op, 92 seq (the request's, the alternate bit kept:
 * read capture 928006 is answered 928006). */
static void reply_begin(FaServer *s, FaServerSeat *seat, QformWriter *w)
{
    FaEnvelope e;
    uint8_t head[FA_ENVELOPE_SIZE];

    e.type = FA_TYPE_REQUEST;
    e.conversation = seat->client_word;
    e.counter = fa_counter_take(&seat->counter, false);
    e.token = s->cfg.token;
    fa_envelope_write(head, &e);
    qform_writer_init(w, s->out, FA_SERVER_REPLY_MAX);
    qform_put_raw(w, head, sizeof head);
    qform_put_tag16(w, QFORM_TAG_INT16, seat->op);
    qform_put_tag16(w, QFORM_TAG_INT16, seat->seq);
}

/* End the reply (F2 00FF, a zero to make it even), keep it for a repeat, and send it. The pad
 * byte of a real server is whatever was in its buffer (A2, 8C, 00, 0A, 53 in the captures). */
static void reply_send(FaServer *s, FaServerSeat *seat, QformWriter *w)
{
    qform_put_selector(w, QFORM_SELECTOR_END);
    if ((w->len & 1u) != 0u)
    {
        qform_put_u8(w, 0);
    }
    if (w->failed)
    {
        /* Cannot happen with the fixed shapes here; counted rather than sent half-built. */
        s->stats.malformed++;
        return;
    }
    memcpy(seat->last_reply, s->out, w->len);
    seat->last_reply_len = w->len;
    seat->answered = true;
    s->stats.requests++;
    send_body(s, seat, s->out, w->len);
}

static void reply_bare(FaServer *s, FaServerSeat *seat)
{
    QformWriter w;

    reply_begin(s, seat, &w);
    reply_send(s, seat, &w);
}

/* A refusal: F2 0001 A2 <SINTRAN error>. MEASURED on an open (error 46, refused-open capture)
 * and at the end of a walk (197). For the other requests the same shape is used: NOT measured. */
static void reply_refused(FaServer *s, FaServerSeat *seat, uint16_t error)
{
    QformWriter w;

    reply_begin(s, seat, &w);
    qform_put_selector(&w, 1);
    qform_put_tag16(&w, QFORM_TAG_TYPED16, error);
    reply_send(s, seat, &w);
}

/* One data message of a block being read: the envelope and 1024 bytes. The first carries the
 * counter with bit 7 clear and our token, the second bit 7 set and token 0001 (read capture). */
static void send_data(FaServer *s, FaServerSeat *seat, unsigned half)
{
    FaEnvelope e;

    e.type = FA_TYPE_REQUEST;
    e.conversation = seat->client_word;
    e.counter = seat->last_data_counter[half];
    e.token = (half == 0u) ? s->cfg.token : FA_TOKEN_SERVER_DATA_SECOND;
    fa_envelope_write(s->out, &e);
    memcpy(s->out + FA_ENVELOPE_SIZE, seat->block + (size_t)half * FA_DATA_BYTES, FA_DATA_BYTES);
    send_body(s, seat, s->out, FA_DATA_MESSAGE_SIZE);
}

/* ------------------------------------------------------------------------------------------- */
/* Jobs                                                                                         */
/* ------------------------------------------------------------------------------------------- */

static void complete_job(FaServer *s, FaServerSeat *seat);

static void start_job(FaServer *s, FaServerSeat *seat, FaJobKind kind)
{
    FaServerJob *job = &seat->job;

    job->kind = kind;
    job->seat = seat_index(s, seat);
    job->error = 0;
    seat->busy = true;
    if (s->cfg.storage.run(s->cfg.storage.ctx, job) == FA_STORAGE_DONE)
    {
        complete_job(s, seat);
    }
}

/* A fresh job with every input cleared. */
static FaServerJob *new_job(FaServerSeat *seat)
{
    memset(&seat->job, 0, sizeof seat->job);
    seat->job.block = seat->block;
    return &seat->job;
}

static void free_seat(FaServerSeat *seat)
{
    memset(seat, 0, sizeof *seat);
}

static void complete_job(FaServer *s, FaServerSeat *seat)
{
    FaServerJob *job = &seat->job;
    QformWriter w;
    size_t at;
    uint8_t slot[USER_SLOT_SIZE];
    size_t n;

    seat->busy = false;
    if (job->kind == FA_JOB_SESSION_END)
    {
        /* 07C0 <client word> <conversation> 0000 (every capture's last message). */
        uint8_t close_msg[FA_ENVELOPE_SIZE];

        put_be16(close_msg, FA_TYPE_CLOSE);
        put_be16(close_msg + 2, seat->client_word);
        put_be16(close_msg + 4, seat->conversation);
        put_be16(close_msg + 6, 0);
        send_body(s, seat, close_msg, sizeof close_msg);
        free_seat(seat);
        return;
    }
    if (job->error != 0u)
    {
        reply_refused(s, seat, job->error);
        return;
    }
    switch (job->kind)
    {
    case FA_JOB_CHECK_USER:
        seat->reserved = true;
        reply_bare(s, seat);
        break;
    case FA_JOB_OPEN:
        /* F2 0002 A2 <file number>, and for a read F2 0003 A4 <length> (read capture). An open
         * for writing gets the number only (write capture), and so does an empty file (D100,
         * fa_replies.h). */
        seat->file_open = true;
        reply_begin(s, seat, &w);
        qform_put_selector(&w, 2);
        qform_put_tag16(&w, QFORM_TAG_TYPED16, job->file_number);
        /* A write is told by the 0001 in field 3 of the open (the capture's write), by W, or by
         * the create quotes. NOT only by W: a real D100 writes with E and 2 (live, 9 December
         * 2026), and an overwrite of a file that exists has a length the reply must not name.
         * Whether a D100 write always carries field 3 is not measured (BUGS.md C1). */
        if (job->access != 'W' && job->open_option == 0u && !job->create && job->length != 0u)
        {
            qform_put_selector(&w, 3);
            qform_put_typed32(&w, job->length);
        }
        reply_send(s, seat, &w);
        break;
    case FA_JOB_FILE_INFO:
        /* F2 0002 8C 42 B0 40 <object entry> (read capture). */
        reply_begin(s, seat, &w);
        qform_put_selector(&w, 2);
        at = qform_begin_constructed(&w);
        qform_put_string(&w, job->entry, FA_OBJECT_ENTRY_SIZE);
        qform_end_constructed(&w, at);
        reply_send(s, seat, &w);
        break;
    case FA_JOB_READ:
        /* The reply, then the block in two data messages (read capture: 84, then 05 and 86). */
        reply_bare(s, seat);
        seat->last_data_counter[0] = fa_counter_take(&seat->counter, true);
        seat->last_data_counter[1] = fa_counter_take(&seat->counter, false);
        send_data(s, seat, 0);
        send_data(s, seat, 1);
        break;
    case FA_JOB_CLOSE:
        seat->file_open = false;
        reply_bare(s, seat);
        break;
    case FA_JOB_RELEASE:
        seat->reserved = false;
        reply_bare(s, seat);
        break;
    case FA_JOB_NEXT_ENTRY:
        /* F2 0002 8C 4B A2 <user> A2 <object> A2 0001 B0 40 <entry> (listing, statistics). */
        reply_begin(s, seat, &w);
        qform_put_selector(&w, 2);
        at = qform_begin_constructed(&w);
        qform_put_tag16(&w, QFORM_TAG_TYPED16, job->user_index);
        qform_put_tag16(&w, QFORM_TAG_TYPED16, job->object_index);
        qform_put_tag16(&w, QFORM_TAG_TYPED16, WALK_REPLY_UNKNOWN);
        qform_put_string(&w, job->entry, FA_OBJECT_ENTRY_SIZE);
        qform_end_constructed(&w, at);
        reply_send(s, seat, &w);
        break;
    case FA_JOB_DIRECTORY:
        /* F2 0002 8C 2F B0 2A <42 bytes> A2 0001 (listing, statistics). */
        reply_begin(s, seat, &w);
        qform_put_selector(&w, 2);
        at = qform_begin_constructed(&w);
        qform_put_string(&w, job->entry, DIRECTORY_ENTRY_SIZE);
        qform_put_tag16(&w, QFORM_TAG_TYPED16, DIRECTORY_REPLY_UNKNOWN);
        qform_end_constructed(&w, at);
        reply_send(s, seat, &w);
        break;
    case FA_JOB_USER:
        /* F2 0002 8C 12 B0 10 <name>'... (listing, statistics). The real server's bytes after
         * the apostrophe are left over from its previous reply (the test proves it); ours are
         * zeros. */
        memset(slot, 0, sizeof slot);
        n = 0;
        while (n < USER_SLOT_SIZE - 1u && job->found_name[n] != '\0')
        {
            n++;
        }
        memcpy(slot, job->found_name, n);
        slot[n] = (uint8_t)'\'';
        reply_begin(s, seat, &w);
        qform_put_selector(&w, 2);
        at = qform_begin_constructed(&w);
        qform_put_string(&w, slot, sizeof slot);
        qform_end_constructed(&w, at);
        reply_send(s, seat, &w);
        break;
    case FA_JOB_WRITE:
    case FA_JOB_SET_END:
    case FA_JOB_NONE:
    case FA_JOB_SESSION_END:
    default:
        reply_bare(s, seat);
        break;
    }
}

void fa_server_job_done(FaServer *s, FaServerJob *job)
{
    FaServerSeat *seat;

    if (s == NULL || job == NULL || job->seat >= s->cfg.seat_count)
    {
        return;
    }
    seat = &s->cfg.seats[job->seat];
    if (!seat->used || !seat->busy || &seat->job != job)
    {
        return;
    }
    complete_job(s, seat);
}

/* ------------------------------------------------------------------------------------------- */
/* Reading requests                                                                             */
/* ------------------------------------------------------------------------------------------- */

/* Copy at most cap-1 bytes and end with NUL. */
static void copy_text(char *out, size_t cap, const uint8_t *in, size_t n)
{
    if (n >= cap)
    {
        n = cap - 1u;
    }
    memcpy(out, in, n);
    out[n] = '\0';
}

/* A 92 or A2 value of a top-level field. */
static bool field_u16(const FaReply *r, uint16_t selector, uint16_t *out)
{
    QformItem it;
    uint32_t v;

    if (!qform_find_field(r->fields, r->fields_len, selector, &it) || !qform_item_uint(&it, &v))
    {
        return false;
    }
    *out = (uint16_t)v;
    return true;
}

/* Reserve: F2 0003 Bx "<process>  <user>", F2 0004 8C 38 B0 10 "<user>'" E1 80 B0 10
 * <password word> 00.. B0 10 00.. (every captured reserve). */
static bool read_reserve(const FaReply *r, FaServerJob *job)
{
    QformItem it;
    QformReader rd;
    unsigned strings = 0;

    if (qform_find_field(r->fields, r->fields_len, 3, &it) && it.cls == QFORM_CLASS_STRING)
    {
        copy_text(job->asker, sizeof job->asker, it.value, it.len);
    }
    if (!qform_find_field(r->fields, r->fields_len, 4, &it) || it.cls != QFORM_CLASS_CONSTRUCTED)
    {
        return false;
    }
    qform_reader_init(&rd, it.value, it.len);
    while (qform_reader_next(&rd, &it))
    {
        if (it.cls != QFORM_CLASS_STRING || it.depth != 0u)
        {
            continue;
        }
        if (strings == 0u)
        {
            const uint8_t *apos = memchr(it.value, '\'', it.len);
            copy_text(job->user, sizeof job->user, it.value,
                      apos != NULL ? (size_t)(apos - it.value) : it.len);
        }
        else if (strings == 1u && it.len >= 2u)
        {
            job->password = be16(it.value);
        }
        strings++;
    }
    return strings >= 2u;
}

/* Open: F2 0002 <string "<name>'<access>">, quotes around the name to create, and for a write
 * F2 0003 92 0001 (read, write and refused-open captures). */
static bool read_open(const FaReply *r, FaServerJob *job)
{
    QformItem it;
    size_t i;
    size_t apos = (size_t)-1;
    const uint8_t *name;
    size_t name_len;

    if (!qform_find_field(r->fields, r->fields_len, 2, &it) || it.cls != QFORM_CLASS_STRING)
    {
        return false;
    }
    for (i = 0; i < it.len; i++)
    {
        /* The FIRST apostrophe ends the name; what follows is the access character and, from a
         * real D100, more: "(SYSTEM)'STEM).(SYSTEM)'M" came after the apostrophe on a listing
         * (sintranx, 9 December 2026; it looks like buffer left over, NOT VALIDATED). The walk
         * reads names the same way. */
        if (it.value[i] == '\'')
        {
            apos = i;
            break;
        }
    }
    if (apos == (size_t)-1)
    {
        return false;
    }
    name = it.value;
    name_len = apos;
    if (name_len >= 2u && name[0] == '"' && name[name_len - 1u] == '"')
    {
        job->create = true;
        name++;
        name_len -= 2u;
    }
    /* A command that names the user ("(SYSTEM)RCLIVE:TXT") sends the name with that prefix:
     * MEASURED live, D100 COPY-FILE reading from our server, 9 December 2026. The captured
     * opens carry no prefix. The user goes to the storage beside the name, as in a walk. */
    if (name_len >= 2u && name[0] == '(')
    {
        const uint8_t *close = memchr(name, ')', name_len);
        if (close != NULL)
        {
            copy_text(job->user, sizeof job->user, name + 1, (size_t)(close - name - 1));
            name_len -= (size_t)(close - name) + 1u;
            name = close + 1;
        }
    }
    /* The quotes that ask for a new file may also sit after the user prefix:
     * (SYSTEM)"RCWRITE:TXT" (MEASURED live, D100 COPY-FILE to our server, 9 December 2026,
     * first open of a write; the captured writes put them round the whole name). */
    if (!job->create && name_len >= 2u && name[0] == '"' && name[name_len - 1u] == '"')
    {
        job->create = true;
        name++;
        name_len -= 2u;
    }
    copy_text(job->name, sizeof job->name, name, name_len);
    job->access = (apos + 1u < it.len) ? (char)it.value[apos + 1u] : '\0';
    (void)field_u16(r, 3, &job->open_option);
    return true;
}

/* The contents of field 2's constructed value (8C 80 nn ... in the client's form). */
static bool field2_contents(const FaReply *r, QformReader *rd)
{
    QformItem it;

    if (!qform_find_field(r->fields, r->fields_len, 2, &it) || it.cls != QFORM_CLASS_CONSTRUCTED)
    {
        return false;
    }
    qform_reader_init(rd, it.value, it.len);
    return true;
}

/* Walk: field 2 holds B0 3E <name block> A2 <user index> A2 <cursor>. The block is
 * "(<user>)<name>'..." and what follows the apostrophe is not read (the listing capture's
 * block carries leftover bytes there). The cursor is FFFF on the first request and then the
 * object index to go on from: 0001, 0002, ... in the listing capture. */
static bool read_walk(const FaReply *r, FaServerJob *job)
{
    QformReader rd;
    QformItem it;
    uint32_t v;
    unsigned ints = 0;
    bool have_block = false;

    if (!field2_contents(r, &rd))
    {
        return false;
    }
    while (qform_reader_next(&rd, &it))
    {
        if (it.depth != 0u)
        {
            continue;
        }
        if (it.cls == QFORM_CLASS_STRING && !have_block)
        {
            const uint8_t *p = it.value;
            const uint8_t *end = it.value + it.len;
            const uint8_t *close;
            const uint8_t *apos;

            have_block = true;
            if (p < end && *p == '(')
            {
                close = memchr(p, ')', (size_t)(end - p));
                if (close == NULL)
                {
                    return false;
                }
                copy_text(job->user, sizeof job->user, p + 1, (size_t)(close - p - 1));
                p = close + 1;
            }
            apos = memchr(p, '\'', (size_t)(end - p));
            if (apos == NULL)
            {
                return false;
            }
            copy_text(job->name, sizeof job->name, p, (size_t)(apos - p));
        }
        else if (qform_item_uint(&it, &v))
        {
            if (ints == 0u)
            {
                job->user_index = (uint16_t)v;
            }
            else if (ints == 1u)
            {
                job->value = (v == FA_WALK_FIRST_CURSOR) ? 0u : v;
            }
            ints++;
        }
    }
    return have_block && ints == 2u;
}

/* The single integer in field 2 (directory and user index A2, end of file A4). */
static bool read_field2_value(const FaReply *r, uint32_t *out)
{
    QformReader rd;
    QformItem it;

    if (!field2_contents(r, &rd))
    {
        return false;
    }
    while (qform_reader_next(&rd, &it))
    {
        if (it.depth == 0u && qform_item_uint(&it, out))
        {
            return true;
        }
    }
    return false;
}

/* A request we cannot answer. It was acknowledged; no reply goes out, so the client stops
 * and the count shows it. Not implemented on purpose rather than answered with a guess. */
static void unsupported(FaServer *s)
{
    s->stats.unsupported++;
}

static void handle_special(FaServer *s, FaServerSeat *seat, const FaReply *r)
{
    FaServerJob *job = new_job(seat);
    uint16_t sub;
    uint32_t v;

    if (!field_u16(r, 1, &sub))
    {
        s->stats.malformed++;
        return;
    }
    switch (sub)
    {
    case FA_SPECIAL_FILE_INFO:
        if (!seat->file_open)
        {
            unsupported(s);
            return;
        }
        start_job(s, seat, FA_JOB_FILE_INFO);
        break;
    case FA_SPECIAL_SET_END_OF_FILE:
        /* The value is the index of the last byte (fa_requests.h): the length minus one. */
        if (!seat->file_open || !read_field2_value(r, &v) || v == 0xFFFFFFFFu)
        {
            unsupported(s);
            return;
        }
        job->value = v + 1u;
        start_job(s, seat, FA_JOB_SET_END);
        break;
    case FA_SPECIAL_NEXT_ENTRY:
        if (!read_walk(r, job))
        {
            s->stats.malformed++;
            return;
        }
        start_job(s, seat, FA_JOB_NEXT_ENTRY);
        break;
    case FA_SPECIAL_DIRECTORY:
    case FA_SPECIAL_USER:
        if (!read_field2_value(r, &v))
        {
            s->stats.malformed++;
            return;
        }
        job->value = v;
        start_job(s, seat, sub == FA_SPECIAL_DIRECTORY ? FA_JOB_DIRECTORY : FA_JOB_USER);
        break;
    default:
        unsupported(s);
        break;
    }
}

static void handle_request(FaServer *s, FaServerSeat *seat, const uint8_t *body, size_t len)
{
    FaReply r;
    FaServerJob *job;
    uint16_t v16;
    QformItem it;
    uint32_t v;

    if (!fa_reply_parse(body, len, &r))
    {
        s->stats.malformed++;
        return;
    }
    /* A repeat of the request last answered: the same answer again, no storage call, no new
     * counter (xmsg-decode skill: real ND machines resend whatever they have not seen
     * acknowledged). Whether a real server re-sends its ack with the same count is NOT
     * measured; the same bytes are the choice that changes nothing. */
    if (seat->answered && r.op == seat->op && r.seq == seat->seq &&
        r.env.counter == seat->req_counter)
    {
        s->stats.repeats++;
        send_body(s, seat, seat->last_ack, sizeof seat->last_ack);
        send_body(s, seat, seat->last_reply, seat->last_reply_len);
        if (seat->last_data_counter[0] != 0u || seat->last_data_counter[1] != 0u)
        {
            send_data(s, seat, 0);
            send_data(s, seat, 1);
        }
        return;
    }
    if (seat->busy || seat->write_halves != 0u)
    {
        /* The request being worked on, sent again (the client did not see our ack, or is
         * impatient with a slow job): the ack again, nothing else. The job is not started a
         * second time, and a write waiting for its data keeps what it has taken. What a real
         * server does is NOT measured (BUGS.md S4); the same ack is the choice that changes
         * nothing. */
        if (!seat->answered && r.op == seat->op && r.seq == seat->seq &&
            r.env.counter == seat->req_counter)
        {
            s->stats.repeats++;
            send_body(s, seat, seat->last_ack, sizeof seat->last_ack);
            return;
        }
        /* A different request while the last one is being worked on. */
        s->stats.malformed++;
        return;
    }
    send_ack(s, seat, seat->last_ack);
    seat->op = r.op;
    seat->seq = r.seq;
    seat->req_counter = r.env.counter;
    seat->answered = false;
    seat->last_data_counter[0] = 0;
    seat->last_data_counter[1] = 0;
    seat->data_taken = 0;

    job = new_job(seat);
    switch (r.op)
    {
    case FA_OP_RESERVE:
        if (!read_reserve(&r, job))
        {
            s->stats.malformed++;
            return;
        }
        start_job(s, seat, FA_JOB_CHECK_USER);
        break;
    case FA_OP_RELEASE:
        start_job(s, seat, FA_JOB_RELEASE);
        break;
    case FA_OP_OPEN:
        if (!seat->reserved || seat->file_open || !read_open(&r, job))
        {
            unsupported(s);
            return;
        }
        start_job(s, seat, FA_JOB_OPEN);
        break;
    case FA_OP_CLOSE:
        if (!seat->file_open)
        {
            unsupported(s);
            return;
        }
        start_job(s, seat, FA_JOB_CLOSE);
        break;
    case FA_OP_SET_BLOCK_SIZE:
        /* Every captured client asks for 2048 (one SINTRAN page); the data messages are built
         * for that size only. Another size: not implemented (no capture shows one). */
        if (!field_u16(&r, 1, &v16) || v16 != FA_BLOCK_SIZE)
        {
            unsupported(s);
            return;
        }
        reply_bare(s, seat);
        break;
    case FA_OP_READ:
    case FA_OP_WRITE:
        /* F2 0001 A4 <block> (read and write captures). */
        if (!seat->file_open || !qform_find_field(r.fields, r.fields_len, 1, &it) ||
            !qform_item_uint(&it, &v))
        {
            unsupported(s);
            return;
        }
        job->value = v;
        if (r.op == FA_OP_READ)
        {
            start_job(s, seat, FA_JOB_READ);
        }
        else
        {
            /* The block's two data messages come next; the job runs when both are in. */
            seat->write_halves = 1u;
        }
        break;
    case FA_OP_SPECIAL:
        handle_special(s, seat, &r);
        break;
    default:
        unsupported(s);
        break;
    }
}

/* True when a data message with this counter byte is one of the block's halves already taken. */
static bool data_message_sent_again(const FaServerSeat *seat, uint8_t counter, unsigned *half)
{
    unsigned h;

    for (h = 0; h < 2u; h++)
    {
        if ((seat->data_taken & (1u << h)) != 0u && seat->data_counter[h] == counter)
        {
            *half = h;
            return true;
        }
    }
    return false;
}

/* A data message of a block the client writes (write capture: the write request, then two
 * 1032-byte messages, each acknowledged, then our reply). */
static void handle_write_data(FaServer *s, FaServerSeat *seat, const uint8_t *body)
{
    unsigned half = seat->write_halves - 1u;

    memcpy(seat->block + (size_t)half * FA_DATA_BYTES, body + FA_ENVELOPE_SIZE, FA_DATA_BYTES);
    seat->data_counter[half] = body[4]; /* the envelope's counter byte */
    seat->data_taken = (uint8_t)(seat->data_taken | (1u << half));
    send_ack(s, seat, seat->data_ack[half]);
    if (half == 0u)
    {
        seat->write_halves = 2u;
        return;
    }
    seat->write_halves = 0;
    start_job(s, seat, FA_JOB_WRITE);
}

/* ------------------------------------------------------------------------------------------- */
/* The interface                                                                                */
/* ------------------------------------------------------------------------------------------- */

bool fa_server_init(FaServer *s, const FaServerConfig *cfg)
{
    unsigned i;

    if (s == NULL || cfg == NULL || cfg->seats == NULL || cfg->seat_count == 0u ||
        cfg->storage.run == NULL || cfg->deliver == NULL)
    {
        return false;
    }
    memset(s, 0, sizeof *s);
    s->cfg = *cfg;
    s->next_conversation = cfg->first_conversation;
    for (i = 0; i < cfg->seat_count; i++)
    {
        free_seat(&cfg->seats[i]);
    }
    return true;
}

static void send_confirm(FaServer *s, FaServerSeat *seat)
{
    uint8_t confirm[FA_ENVELOPE_SIZE];

    put_be16(confirm, FA_TYPE_CONFIRM);
    put_be16(confirm + 2, seat->client_word);
    put_be16(confirm + 4, seat->conversation);
    put_be16(confirm + 6, CONFIRM_TRAILER);
    send_body(s, seat, confirm, sizeof confirm);
}

bool fa_server_is_letter(const uint8_t *body, size_t len)
{
    const size_t name_len = sizeof LETTER_SERVICE - 1u;
    size_t payload;
    size_t extra;

    if (body == NULL || len < 4u)
    {
        return false;
    }
    payload = be16(body + 2);
    extra = 4u + payload;
    /* The service name first (FF 0A "*FA-SERVER"), then after the two strings the extras:
     * 07E2 0000 <word> ... (every captured letter). */
    return body[1] == LETTER_XSLET && len >= extra + 6u && payload >= 2u + name_len &&
           body[4] == 0xFFu && body[5] == name_len &&
           memcmp(body + 6, LETTER_SERVICE, name_len) == 0 && be16(body + extra) == LETTER_EXTRA_ID;
}

void fa_server_forget(FaServer *s, unsigned seat)
{
    if (s != NULL && seat < s->cfg.seat_count)
    {
        free_seat(&s->cfg.seats[seat]);
    }
}

int fa_server_letter(FaServer *s, uint32_t carrier_ref, const uint8_t *body, size_t len)
{
    uint16_t word;
    unsigned i;
    FaServerSeat *seat = NULL;

    if (s == NULL)
    {
        return -1;
    }
    if (!fa_server_is_letter(body, len))
    {
        s->stats.malformed++;
        return -1;
    }
    word = be16(body + 4u + be16(body + 2) + 4u);

    for (i = 0; i < s->cfg.seat_count; i++)
    {
        FaServerSeat *t = &s->cfg.seats[i];
        if (t->used && t->carrier_ref == carrier_ref && t->client_word == word)
        {
            /* The same letter again: a real client resends until it sees the confirm. */
            s->stats.letters_again++;
            send_confirm(s, t);
            return (int)i;
        }
    }
    for (i = 0; i < s->cfg.seat_count; i++)
    {
        if (!s->cfg.seats[i].used)
        {
            seat = &s->cfg.seats[i];
            break;
        }
    }
    if (seat == NULL)
    {
        /* What a real server answers when full is NOT known (BUGS.md S1); nothing is sent. */
        s->stats.refused_full++;
        return -1;
    }
    free_seat(seat);
    seat->used = true;
    seat->carrier_ref = carrier_ref;
    seat->client_word = word;
    seat->conversation = s->next_conversation;
    s->next_conversation = (uint16_t)(s->next_conversation + 1u);
    s->stats.letters++;
    send_confirm(s, seat);
    return (int)i;
}

void fa_server_message(FaServer *s, const uint8_t *body, size_t len)
{
    FaEnvelope e;
    FaServerSeat *seat;
    unsigned half = 0;

    if (s == NULL || !fa_envelope_parse(body, len, &e))
    {
        if (s != NULL)
        {
            s->stats.malformed++;
        }
        return;
    }
    seat = find_seat(s, e.conversation);
    if (seat == NULL)
    {
        s->stats.unknown_conversation++;
        return;
    }
    switch (e.type)
    {
    case FA_TYPE_SHORT_ACK:
        /* The client received something of ours. Nothing to do while the link below resends
         * lost frames itself. */
        break;
    case FA_TYPE_SESSION_FINISHED:
        /* 0782 <conversation> <word> 8000 0000: close what is open, answer 07C0, free the seat. */
        if (len < SESSION_FINISHED_SIZE || seat->busy)
        {
            s->stats.malformed++;
            return;
        }
        (void)new_job(seat);
        start_job(s, seat, FA_JOB_SESSION_END);
        break;
    case FA_TYPE_REQUEST:
        if (len == FA_DATA_MESSAGE_SIZE && data_message_sent_again(seat, e.counter, &half))
        {
            /* A data message of the block being written that was already taken (its ack was
             * not seen): the same ack again; the block and the write stay as they are. */
            s->stats.repeats++;
            send_body(s, seat, seat->data_ack[half], sizeof seat->data_ack[half]);
        }
        else if (seat->write_halves != 0u && len == FA_DATA_MESSAGE_SIZE)
        {
            handle_write_data(s, seat, body);
        }
        else
        {
            handle_request(s, seat, body, len);
        }
        break;
    default:
        s->stats.malformed++;
        break;
    }
}

unsigned fa_server_seats_used(const FaServer *s)
{
    unsigned i;
    unsigned n = 0;

    if (s == NULL)
    {
        return 0;
    }
    for (i = 0; i < s->cfg.seat_count; i++)
    {
        if (s->cfg.seats[i].used)
        {
            n++;
        }
    }
    return n;
}

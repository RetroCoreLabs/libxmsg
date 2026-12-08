/*
 * fa_server_xmsg.h - the COSMOS file server (fa_server.h) on a libxmsg node.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The small connector of extras/docs/cosmos/file-server-design.md, section 3 (cosmos::server_xmsg):
 *
 *  - The program's node callback `on_letter` hands every port-0 letter to fa_server_xmsg_offer().
 *    A letter for *FA-SERVER takes a seat, and the seat gets its own XmsgSession, whose port is
 *    the conversation's session port: the confirm and everything after it go from there, and the
 *    client sends its requests to it.
 *  - Every frame the server sends is 82/84 (frame flags / role) from the session port to the
 *    client's port, the length as XMCSM. MEASURED: all 96 file-access frames D102 sent in
 *    capture-read.txt (RetroIO DOC/captures/FA-READ-WRITE-2026-08-04) that carry a sub-header,
 *    the confirm, short acks, replies, first data fragments and the close alike (counted
 *    2026-12-08; its one 86/84 frame is an XROUT exchange on port 0 before the read).
 *  - One frame per conversation is in flight at a time, as the file client does: the next goes
 *    when the node reports the last delivered. A real server sends its short ack, reply and
 *    first data message in one burst (xmsg-decode skill); waiting is slower, not different on
 *    the wire. A frame refused with XENSE, or in flight when the peer restarts its count, is
 *    sent again; so is one not acknowledged in `ack_timeout_ms` (a real ND resends what it has
 *    not seen acknowledged).
 *  - After the close (07C0) is acknowledged the session is detached and its port is free.
 *
 * Ports are a pool of their own, not one per seat: the server frees a seat when the client says
 * session finished, while the close is still on its way, and a new letter may take that seat at
 * once. Its conversation then gets another port and the old one finishes its close alone. The
 * program provides `ports`; seat_count plus a few covers closes in flight. A letter that finds
 * no free port is dropped and counted (no_session), as when the node has no session place.
 */
#ifndef FA_SERVER_XMSG_H
#define FA_SERVER_XMSG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libcosmos/fa/fa_server.h"
#include "libxmsg/xmsg/xmsg_node.h"
#include "libxmsg/xmsg/xmsg_session.h"

#ifdef __cplusplus
extern "C"
{
#endif

/** Frames waiting per conversation: a read's short ack, reply and two data messages, and room
 *  for the same answer again when the client repeats its request. */
#define FA_SERVER_XMSG_QUEUE 8u

/** Sub-header of every server frame (MEASURED, see above). */
#define FA_SERVER_XMSG_FRAME_FLAGS 0x82u
#define FA_SERVER_XMSG_ROLE        0x84u

/** Sends of one frame after XENSE before it is given up. */
#define FA_SERVER_XMSG_XENSE_TRIES 3u

/** One frame waiting. A data message keeps only its envelope; its 1024 bytes are read from the
 *  seat's block when it is sent (the block stays until the client's next request). */
typedef struct FaServerXmsgItem
{
    uint16_t len; /**< the whole body's length */
    uint8_t half; /**< 0: `body` is the whole message; 1 or 2: data message, that half */
    /* A data message: the request it answers (seat op, seq and counter when queued). It is sent
     * only while the seat is still on that request, because its bytes come from the block. */
    uint8_t for_counter;
    uint16_t for_op;
    uint16_t for_seq;
    uint8_t body[FA_SERVER_REPLY_MAX];
} FaServerXmsgItem;

struct FaServerXmsg;

/** One conversation's session. */
typedef struct FaServerXmsgPort
{
    XmsgSession base; /**< must be first */
    struct FaServerXmsg *owner;
    unsigned seat; /**< the conversation's seat (while attached) */
    FaServerXmsgItem queue[FA_SERVER_XMSG_QUEUE];
    uint8_t q_head;
    uint8_t q_count;
    bool inflight; /**< the head item was committed and is not yet acknowledged */
    uint16_t inflight_flags1;
    uint32_t inflight_since_ms;
    uint8_t xense_tries;
    bool closing; /**< the close is queued: detach when it is delivered */
} FaServerXmsgPort;

typedef struct FaServerXmsgStats
{
    uint32_t frames_out;
    uint32_t resends;       /**< after XENSE, a peer restart or no acknowledgement in time */
    uint32_t given_up;      /**< frames dropped after too many XENSE or another XMSG error */
    uint32_t queue_full;    /**< frames the server gave that did not fit the queue */
    uint32_t no_session;    /**< letters dropped: no free port, or no room on the node */
    uint32_t no_port;       /**< frames the server gave for a seat with no live port */
    uint32_t stale_dropped; /**< data messages of a request the seat had moved past */
    uint32_t repeats_in;    /**< datagrams the node marked as repeats (already handled) */
} FaServerXmsgStats;

typedef struct FaServerXmsgConfig
{
    FaServerConfig server; /**< `deliver` and `deliver_ctx` are set by the connector */
    FaServerXmsgPort *ports;
    unsigned port_count;
    uint32_t ack_timeout_ms; /**< 0 means 5000 */
} FaServerXmsgConfig;

typedef struct FaServerXmsg
{
    FaServer server;
    XmsgNode *node;
    FaServerXmsgPort *ports;
    unsigned port_count;
    uint32_t ack_timeout_ms;
    FaServerXmsgPort *taking; /**< the free port offered to the letter being taken */
    bool taking_used;         /**< the server delivered that letter's confirm to it */
    FaServerXmsgStats stats;
} FaServerXmsg;

/**
 * @brief Start the server on a node.
 * @return XMSG_OK, or XMSG_EINVAL when the config is not usable.
 */
int fa_server_xmsg_init(FaServerXmsg *x, XmsgNode *node, const FaServerXmsgConfig *cfg);

/**
 * @brief Offer a port-0 letter (from the node's on_letter callback).
 * @return 1 when it was a letter for *FA-SERVER (taken, repeated, or refused for want of a seat
 *         or session), 0 when it was not ours.
 */
int fa_server_xmsg_offer(FaServerXmsg *x, const XmsgDatagram *dg, uint32_t now_ms);

/** @brief The storage finished a job it answered FA_STORAGE_PENDING to (see fa_server_job_done). */
void fa_server_xmsg_job_done(FaServerXmsg *x, FaServerJob *job);

#ifdef __cplusplus
}
#endif

#endif /* FA_SERVER_XMSG_H */

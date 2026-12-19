/*
 * xmsg_node.h - one XMSG node: a link to a peer machine and the sessions running over it.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The node owns the whole stack below the protocols: the link (link/xmsg_link.h - today the LAPB
 * link with its byte framer, link/xmsg_link_lapb.h),
 * the datagram numbers per peer, fragment reassembly, port words, the acknowledgement duty and
 * the transmit pump. Applications call three things: feed received bytes, tick with the time,
 * and attach sessions. Everything else happens in callbacks.
 *
 * Datagram duties, all measured against real ND machines (see the C# XmsgNode / XmsgServerHost):
 *  - EVERY data frame is answered with a 14-byte ACK echoing its Flags1; without ACKs the peer
 *    retransmits and finally fails the session with XEIMA.
 *  - a reachability request (0x19) from the peer zeroes our count to it and is answered with a
 *    reply (0x13); our own request never touches our count;
 *  - an error frame carrying XENSE steps our count down (xmsg_flags1.h) and the sessions on that
 *    peer are told; XEIMA and other codes are only reported;
 *  - INNAK (0x17) is logged and counted - what it asks for is not established;
 *  - an XSGSY routing question to our port 0 is answered by the node itself, from its routing
 *    table (see "Routing questions" below); the application does nothing for it;
 *  - after the link comes up, no data is sent until it has been quiet for `settle_ms`: the ND
 *    kernel sends bursts of SABMs at start-up and a frame between two resets draws an FRMR.
 *
 * Sending: a session asks for the staging buffer, writes its body (up to XMSG_DG_MAX_BODY), and
 * commits with the sub-header fields. The node allocates the Flags1, builds one frame - or a first
 * fragment and a continuation when the body is longer than 594 bytes - into LAPB window slots, and
 * the pump frames and writes them as the transport accepts bytes. The body is NOT padded here;
 * protocols that need word alignment (file access) pad before committing.
 *
 * Threads: none. Every call must come from the same thread (or loop) that calls tick.
 */
#ifndef XMSG_NODE_H
#define XMSG_NODE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libhdlc/byte_frame.h"
#include "libxmsg/lapb/lapb.h"
#include "libxmsg/link/xmsg_link.h"
#include "libxmsg/link/xmsg_link_lapb.h"  /* XmsgFraming, the LAPB link */
#include "libxmsg/link/xmsg_link_ndeth.h" /* the ND Ethernet link, xmsg_node_init_ndeth() */
#include "libxmsg/xmsg/xmsg_dg.h"
#include "libxmsg/xmsg/xmsg_flags1.h"
#include "libxmsg/xmsg/xmsg_frag.h"
#include "libxmsg/xmsg/xmsg_portword.h"
#include "libxmsg/xmsg/xmsg_session.h"
#include "libxmsg/xmsg_config.h"
#include "libxmsg/xrout/xrout_name.h"
#include "libxmsg/xrout/xrout_route.h"
#include "libxmsg/xmsg_errors.h"
#include "libxmsg/xmsg_ports.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* XmsgFraming, how the transport carries frames, is in link/xmsg_link_lapb.h since the LAPB link
 * and its framer moved there (2026-12-19); it is included above, so it is still reached here. */

/** Short frames (ACK, reachability reply) waiting for a window slot. */
#define XMSG_NODE_PENDING_SHORT 32

/** XROUT replies (XSGSY, XSGNI) waiting for a window slot. The host asks two XSGSY per system,
 *  see XMSG-PROTOCOL.md section 9.1.1, and LIST-NAMES one XSGNI at a time; four covers that with
 *  room. */
#define XMSG_NODE_PENDING_ROUTE 4

/** XROUT replies remembered, so a repeated request gets the same reply at the same Flags1. */
#define XMSG_NODE_ROUTE_MEMORY 4

/** Recent Flags1 values received per peer, for repeat detection. */
#define XMSG_NODE_RECENT_RX 4

/** Node parameters. xmsg_node_config_default() fills the measured defaults. */
typedef struct XmsgNodeConfig
{
    uint16_t own_node;          /**< our LAPB node number; also the default system number */
    uint16_t own_system;        /**< our XMSG system number (0 = same as own_node) */
    LapbConfig lapb;            /**< link parameters; own_node is copied into it */
    uint32_t settle_ms;         /**< quiet time after link-up before data may flow; 500 */
    uint32_t resync_timeout_ms; /**< xmsg_node_resync() may ask again after this long; 5000 */
    XmsgFraming framing;        /**< how the transport carries frames */
    bool transport_adds_fcs;    /**< raw framing only: the hardware appends and checks the FCS */
    uint32_t
        hdlc_accm; /**< async framing: BYTE_FRAME_ACCM_NONE (nd100x) or ALL_CONTROL (USB gateway) */
    uint16_t portword_seed;    /**< seed for minting port words */
    uint8_t persist_every;     /**< Flags1 store policy; 1 = save every frame */
    bool answer_routing;       /**< answer XSGSY routing questions at port 0; true. When false they
                             *   go to on_letter like any other port-0 datagram */
    uint16_t route_link_index; /**< XSGSY detail for the directly connected peer; 1 */
    bool answer_names;         /**< answer XSGNI "get next name" questions at port 0; true. When
                             *   false they go to on_letter like any other port-0 datagram */
    char system_name[XROUT_NAME_LEN_MAX + 1u]; /**< our own system name, the XSGNI row
                             *   own_system:0001; "" (the default) = "D" + own_system in
                             *   decimal, the form of every captured system name (D100, D19999) */
    bool reject_closed_ports; /**< answer data to a port no session owns with XEIMA and no ACK,
                               *   as real ND machines do; true. Turn off ONLY for a node that
                               *   takes every datagram through its unhandled callback (a test
                               *   tap standing in for a host); it then ACKs them as before */
} XmsgNodeConfig;

/** What the node tells the application. Any pointer may be NULL. */
typedef struct XmsgNodeCallbacks
{
    void *ctx;
    /** The link changed state. `up` = LAPB usable; `ready` = up and settled, data may flow. */
    void (*link_state)(void *ctx, LapbState state, bool up, bool ready, const char *reason);
    /** The peer announced a (re)start; our count to it is zero now. */
    void (*peer_reach)(void *ctx, uint16_t peer_node);
    /** A data frame for port 0 (a letter for a named service): the XROUT layer handles these. */
    void (*on_letter)(void *ctx, const XmsgDatagram *dg, uint32_t now_ms);
    /** A data frame no session claimed. */
    void (*unhandled)(void *ctx, const XmsgDatagram *dg);
    /** Asked, before a data frame is acknowledged, for a local port no session of this node owns:
     *  is it open in the host? true = acknowledge and pass the frame on as usual; false (or no
     *  callback) = refuse it with XEIMA when `reject_closed_ports` is on. For a host that keeps
     *  its own ports (a host with its own XMSG kernel on top of this node). Called from inside
     *  the node's receive path: answer at once and do not call the node back. Port 0 is never
     *  asked. */
    bool (*port_open)(void *ctx, uint16_t port);
} XmsgNodeCallbacks;

/** A short frame waiting to be sent. */
typedef struct XmsgPendingShort
{
    uint8_t subtype;
    uint16_t dst_node;
    uint16_t flags1;
    uint16_t flags2;
} XmsgPendingShort;

/** An XROUT reply (XSGSY or XSGNI) waiting to be sent. Both have the same frame: only the body
 *  differs, and it is written when the request is read. */
typedef struct XmsgPendingRoute
{
    uint16_t peer_node;
    uint16_t req_flags1;   /**< the request's number, to remember the answer by */
    uint16_t asker_system; /**< the request's source system and port, echoed in both */
    uint16_t asker_port;   /**< address fields of the reply (C# ListRoutingServer.cs) */
    bool is_repeat;        /**< send again at reply_flags1, spend no new number */
    bool is_name;          /**< XSGNI (counted in name_replies) rather than XSGSY */
    uint16_t reply_flags1;
    uint8_t body[XROUT_NAME_REP_MAX]; /**< the reply body, XROUT head on */
    uint8_t body_len;
} XmsgPendingRoute;

/** An XROUT reply that went out. */
typedef struct XmsgRouteAnswer
{
    bool in_use;
    uint16_t peer_node;
    uint16_t req_flags1;
    uint16_t reply_flags1;
} XmsgRouteAnswer;

/** Recently received Flags1 from one peer, for repeat detection. */
typedef struct XmsgRecentRx
{
    bool in_use;
    uint16_t node;
    uint16_t flags1[XMSG_NODE_RECENT_RX];
    uint8_t count;
    uint8_t head;
} XmsgRecentRx;

/** Node statistics. */
typedef struct XmsgNodeStats
{
    uint32_t datagrams_in;
    uint32_t datagrams_out;
    uint32_t acks_sent;
    uint32_t closed_port_rejects; /**< data to a port no session owns, answered with XEIMA */
    uint32_t acks_received;
    uint32_t bad_headers; /**< frames whose header checksum or layout was wrong */
    uint32_t repeats;     /**< data frames seen before (same peer, same Flags1) */
    uint32_t errors_in;   /**< 0x07 frames */
    uint32_t xense_in;
    uint32_t innak_in;
    uint32_t reach_in;
    uint32_t resyncs; /**< our own count reset after a resync (xmsg_node_resync) */
    uint32_t unhandled;
    uint32_t short_queue_full;
    uint32_t route_requests; /**< XSGSY questions received at port 0 */
    uint32_t route_replies;  /**< XSGSY replies sent, repeats included */
    uint32_t route_bad;      /**< XSGSY questions that could not be read or queued */
    uint32_t name_requests;  /**< XSGNI questions received at port 0 */
    uint32_t name_replies;   /**< XSGNI replies sent, repeats included */
    uint32_t name_bad;       /**< XSGNI questions that could not be read or queued */
} XmsgNodeStats;

/** The node. Large: keep it static or in a long-lived struct, never on a small stack. */
struct XmsgNode
{
    XmsgNodeConfig cfg;
    XmsgPorts ports;
    XmsgNodeCallbacks cb;

    /* The link under the node (link/xmsg_link.h). The node calls only link.ops. xmsg_node_init()
     * puts LAPB over HDLC here (lapb_link, with its byte framer); xmsg_node_init_ndeth() puts the
     * ND Ethernet link here, whose storage the caller keeps (lapb_link and lapb then stay unused). */
    XmsgLink link;
    XmsgLinkLapb lapb_link;

    /* link and datagram state */
    LapbLink lapb; /**< the LAPB link that lapb_link runs; kept here because programs read its
                    *   state and statistics (node.lapb.stats, lapb_peer_node(&node.lapb)) */
    XmsgFlags1Table flags1;
    XmsgPortwordAlloc portwords;
    XmsgReassembler reasm;
    XmsgPendingShort pending_short[XMSG_NODE_PENDING_SHORT];
    uint8_t pending_head;
    uint8_t pending_count;
    XmsgRecentRx recent[XMSG_MAX_PEERS];     /**< received Flags1, for repeat detection */
    XmsgRecentRx recent_ack[XMSG_MAX_PEERS]; /**< acknowledged Flags1, so a fragmented
                                                  message's two ACKs are reported once */
    bool pumping;                            /**< the pump is running: no re-entry */

    /* XSGSY and XSGNI: our routing and name tables, replies waiting, replies sent */
    XroutRouteTable routes;
    XroutNameTable names;
    XmsgPendingRoute pending_route[XMSG_NODE_PENDING_ROUTE];
    uint8_t pending_route_head;
    uint8_t pending_route_count;
    XmsgRouteAnswer route_answers[XMSG_NODE_ROUTE_MEMORY];
    uint8_t route_answer_next;

    /* the staging buffer a session builds its body in */
    uint8_t stage[XMSG_DG_MAX_BODY];
    bool stage_open;

    /* sessions */
    XmsgSession *sessions[XMSG_MAX_SESSIONS];
    uint8_t next_session_poll; /**< round robin start */

    /* link readiness */
    uint32_t rx_now_ms; /**< the time of the feed call, for the LAPB callbacks */
    bool link_up;
    bool ready;
    uint32_t quiet_since_ms; /**< last LAPB frame of any kind, for the settle timer */
    bool settle;             /**< wait settle_ms after link-up: LAPB only (xmsg_node_init_ndeth) */
    bool quiet_valid;

    /* xmsg_node_resync(): our reachability request is out, waiting for the reply */
    bool resync_pending;
    uint16_t resync_peer;
    uint32_t resync_sent_ms; /**< when the request went out, for resync_timeout_ms */

    XmsgNodeStats stats;
};

/**
 * @brief Fill the defaults: settle 500 ms, async framing, no ACCM escaping, persist every frame,
 *        LAPB defaults for `own_node`.
 */
void xmsg_node_config_default(XmsgNodeConfig *cfg, uint16_t own_node);

/**
 * @brief Set up a node. Installs the log sink from `ports`.
 * @return XMSG_OK or XMSG_EINVAL.
 */
int xmsg_node_init(XmsgNode *n, const XmsgNodeConfig *cfg, const XmsgPorts *ports,
                   const XmsgNodeCallbacks *cb);

/**
 * @brief Set up a node on the ND Ethernet link (link/xmsg_link_ndeth.h) in place of LAPB over
 *        HDLC. `ports.transport` is not used (it may be empty); frames leave through `transport`
 *        and come in through xmsg_node_feed_frame(), one whole Ethernet frame per call.
 *        cfg.lapb, cfg.framing, cfg.transport_adds_fcs and cfg.hdlc_accm do not apply.
 *        There is no settle time (cfg.settle_ms is not used): the node is ready as soon as the
 *        link is UP. The settle time is for LAPB start-up bursts; a machine that confirmed an
 *        Ethernet connection drops it unless data follows at once (MEASURED 2026-12-19).
 *        The link_state callback then carries the link's NdEthState numbers in its LapbState
 *        argument. xmsg_node_link_start() opens a connection to `peer_system` (the reopen a
 *        restarted SINTRAN sends); with `peer_system` 0 the node waits for the peer to speak.
 * @param eth           The link's storage (about 96 KiB); must outlive the node.
 * @param local_link_id This node's link id: a value the peer has not seen from us, never 0.
 * @return XMSG_OK or XMSG_EINVAL.
 */
int xmsg_node_init_ndeth(XmsgNode *n, const XmsgNodeConfig *cfg, const XmsgPorts *ports,
                         const XmsgNodeCallbacks *cb, XmsgLinkNdEth *eth, uint16_t local_link_id,
                         uint16_t peer_system, const NdEthTransport *transport);

/**
 * @brief Show every frame of the node's link to `tap` (xmsg_link.h), for a capture file
 *        (libxmsg_pcap/xmsg_pcap.h). NULL stops it. The tap is copied.
 */
void xmsg_node_set_frame_tap(XmsgNode *n, const XmsgFrameTap *tap);

/** @brief Start the link (SABM). */
int xmsg_node_link_start(XmsgNode *n, uint32_t now_ms);

/** @brief Take the link down politely (DISC). */
int xmsg_node_link_stop(XmsgNode *n, uint32_t now_ms);

/** @brief The transport closed under us: drop everything, go to DISCONNECTED without sending. */
void xmsg_node_transport_lost(XmsgNode *n);

/**
 * @brief Feed received bytes (async framing).
 * @return XMSG_OK, or XMSG_ESTATE when the node uses raw framing.
 */
int xmsg_node_feed(XmsgNode *n, const uint8_t *bytes, size_t len, uint32_t now_ms);

/**
 * @brief Feed one received frame (raw framing): address .. info, with FCS when the hardware did
 *        not strip it (cfg.transport_adds_fcs false means the FCS is present and checked here).
 */
int xmsg_node_feed_frame(XmsgNode *n, const uint8_t *frame, size_t len, uint32_t now_ms);

/** @brief Run timers, retry pending output, poll sessions. Call at least every 100 ms. */
int xmsg_node_tick(XmsgNode *n, uint32_t now_ms);

/** @brief LAPB usable. */
bool xmsg_node_is_up(const XmsgNode *n);

/** @brief Up and settled: data may be sent. */
bool xmsg_node_is_ready(const XmsgNode *n);

/** @brief Our XMSG system number. */
uint16_t xmsg_node_system(const XmsgNode *n);

/**
 * @brief Attach a session: it gets a port word and starts receiving.
 * @return XMSG_OK, XMSG_EINVAL, or XMSG_ENOSPC when XMSG_MAX_SESSIONS are attached.
 */
int xmsg_node_attach(XmsgNode *n, XmsgSession *s);

/** @brief Detach a session. */
int xmsg_node_detach(XmsgNode *n, XmsgSession *s);

/**
 * @brief Get the staging buffer to build a datagram body in.
 * @param body Receives the buffer.
 * @param cap  Receives XMSG_DG_MAX_BODY.
 * @return XMSG_OK; XMSG_ESTATE when the link is not ready; XMSG_EAGAIN when a send is already
 *         open or the window has no free slot.
 */
int xmsg_node_send_begin(XmsgNode *n, uint8_t **body, size_t *cap);

/**
 * @brief Commit the staged body as a datagram to a peer: allocates the Flags1, fragments if
 *        needed, and queues the frame(s) in the window.
 * @param peer_node   The peer.
 * @param sub         Sub-header fields; src_system is replaced by our own system (to send
 *                    another system's address, use xmsg_node_send_commit_forward()).
 * @param body_len    Bytes written to the staging buffer; 1..XMSG_DG_MAX_BODY.
 * @param flags1_used Receives the number used (NULL allowed).
 * @return XMSG_OK; XMSG_EAGAIN when the window lacks the one or two slots needed (the staged body
 *         stays, try again later); XMSG_EINVAL; XMSG_ESTATE with no open send.
 */
int xmsg_node_send_commit(XmsgNode *n, uint16_t peer_node, const XmsgSubhdr *sub, size_t body_len,
                          uint32_t now_ms, uint16_t *flags1_used);

/**
 * @brief Like xmsg_node_send_commit(), but the sub-header's src_system goes on the wire as given
 *        instead of our own system: for a letter we forward or send back, which keeps the
 *        address of its first sender.
 *
 * MEASURED (nd-lang docs/measurements/connect-to-remote-lane2-2026-12-08.md, section 6, two
 * linked SINTRANs 100 and 200): a letter for *TADADM reached system 200 where nobody held the
 * name; 200's XROUT set its byte 1 to 02 and sent it back with frame flags 86, role 60, and BOTH
 * sub-header addresses the sender's (0064:057E as destination and as source), while the SINTRAN
 * header's source node stayed 200 (00C8). That header word is still our own node here.
 */
int xmsg_node_send_commit_forward(XmsgNode *n, uint16_t peer_node, const XmsgSubhdr *sub,
                                  size_t body_len, uint32_t now_ms, uint16_t *flags1_used);

/**
 * @brief Like xmsg_node_send_commit() but at a given Flags1: a retransmission of something the
 *        peer asked for again (a file server replaying a reply). Allocates nothing.
 */
int xmsg_node_send_repeat(XmsgNode *n, uint16_t peer_node, const XmsgSubhdr *sub, size_t body_len,
                          uint16_t flags1, uint32_t now_ms);

/** @brief Give up an open send. */
void xmsg_node_send_cancel(XmsgNode *n);

/*
 * Routing questions (XSGSY, XROUT service 75)
 *
 * A SINTRAN host's LIST-ROUTING-INFO asks our XROUT (port 0) for its route to a system. The node
 * answers by itself, from `routes`, which always holds:
 *   - ourselves:            how 4 (local), detail = our system number, distance 0;
 *   - the machine at the other end of the link, once LAPB has learned its node number:
 *                           how 1 (neighbour), detail = cfg.route_link_index, distance 1 hop.
 *     Its system number is taken to be its node number, as in every capture and in the C#
 *     Topology.BuildRoutingEntries (an assumption: no capture has a node whose two differ).
 * plus whatever the application adds with xmsg_node_route_put() (an entry it adds for one of
 * those two systems wins).
 *
 * How the answer is sent, each point taken from real machines in the captures:
 *   - the request is acknowledged like every data frame (list-routing-info-100-102-then-102-100,
 *     frame 9: D100 acknowledges 102's request 0x012B);
 *   - the reply is an ordinary data frame on OUR OWN Flags1 count to that peer. It is not the
 *     request's number: in the same capture D100 answers request 0x012B with reply 0x00F4, and
 *     test1.pcapng and the route-through capture show the same. (The C# node and XMSG-PROTOCOL.md
 *     9.1.1 echo the request's number; that was read off captures where both counts happened to
 *     be level, and it would put the reply one AHEAD in the live D100 case: request 0x0029 while
 *     our next was 0x0028.)
 *   - sub-header 86 60, both address fields = the asker's system and port, XMCSM 0x0100, body
 *     01 00 00 10 + p1..p4 (every captured reply; C# ListRoutingServer.BuildResponse);
 *   - two requests with different numbers (the host sends two per system) get two replies;
 *   - a REPEAT of a request (same Flags1) gets the same reply again at the same Flags1 and spends
 *     no number (house rule for retransmissions; no capture shows a host repeating one).
 */

/**
 * @brief Add a routing entry, or replace the one for that system - the two automatic ones too.
 * @return XMSG_OK, XMSG_EINVAL (NULL, system 0), XMSG_ENOSPC (XROUT_ROUTE_MAX entries).
 */
int xmsg_node_route_put(XmsgNode *n, const XroutRouteEntry *e);

/** @brief The routing table the node answers from (the automatic entries appear once known). */
const XroutRouteTable *xmsg_node_routes(XmsgNode *n);

/*
 * Name questions (XSGNI, XROUT service 69)
 *
 * A SINTRAN host's LIST-NAMES reads our XROUT's name table one row at a time: "first row with
 * magic >= 0", then ">= previous magic + 1", until the end form (xrout_name.h has the bytes). The
 * node answers by itself, from `names`, which always holds our own system name row
 * (own_system:0001, cfg.system_name) plus the rows the application adds with xmsg_node_name_put():
 * other system names (aliases, port word 0x0001) and named ports (*TADADM, ...) with their port
 * word and, for a connection port, the free-seat count. A row the application puts at
 * own_system:0001 replaces the automatic one.
 *
 * The reply is sent exactly as the XSGSY reply above (our own next Flags1, both address fields =
 * the asker's, repeat = same reply at the same number), which is what D100 does in the capture of
 * 2026-11-10: its replies run 0x0011..0x001E on its own count while 102's requests run
 * 0x0012..0x001F.
 */

/**
 * @brief Add a name row, or replace the one with the same system and port word.
 * @return XMSG_OK, XMSG_EINVAL (NULL, a row xrout_name_row_set() refuses), XMSG_ENOSPC
 *         (XROUT_NAME_ROWS_MAX rows).
 */
int xmsg_node_name_put(XmsgNode *n, const XroutNameRow *r);

/**
 * @brief Remove a name row (a named port that closed).
 * @return XMSG_OK, or XMSG_EINVAL when there is no such row. The automatic own-name row comes
 *         back at the next question.
 */
int xmsg_node_name_remove(XmsgNode *n, uint16_t system, uint16_t port);

/** @brief The name table the node answers from (the own-name row included). */
const XroutNameTable *xmsg_node_names(XmsgNode *n);

/** @brief Send a reachability request (our restart announcement). Does not touch our count. */
int xmsg_node_send_reach(XmsgNode *n, uint16_t peer_node, uint32_t now_ms);

/**
 * @brief Start our count to a peer again at 0, the way the peer will: send a reachability
 *        request, and when the peer's reply comes, set our Flags1 to it back to 0 (saved), then
 *        tell every session to that peer (on_peer_restart) so it sends its unacknowledged
 *        frame again at the new number.
 *
 * For a peer that drops our frames in silence: a SINTRAN host does that when the Flags1 we
 * send is BEHIND what it expects from us (it takes them for old repeats). MEASURED 2026-11-09
 * on RetroCore D100, node 101: letters at 0x0079, 0x04E2 and 0x0000 drew no answer at all; after
 * a reachability request from node 101, a letter at 0x0000 was accepted and the whole session
 * ran. (Ahead is the other case: the host answers XENSE and the count steps down.)
 *
 * @param n         Node.
 * @param peer_node The peer.
 * @param now_ms    Time.
 * Only one request waits at a time. A second call for the same peer sends nothing while the
 * first is younger than cfg.resync_timeout_ms; after that the reply is taken as lost and the
 * request goes out again. The wait is also dropped when the link goes down, so a reply lost
 * with the link cannot block resyncs for the rest of the run.
 *
 * @return XMSG_OK (also when one is already waiting for its reply), XMSG_ESTATE when the link
 *         is not up.
 */
int xmsg_node_resync(XmsgNode *n, uint16_t peer_node, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_NODE_H */

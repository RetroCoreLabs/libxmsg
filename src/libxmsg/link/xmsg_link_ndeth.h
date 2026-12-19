/*
 * xmsg_link_ndeth.h - the XMSG link over Ethernet: the ND link layer that SINTRAN and COSMOS use
 * on an Ethernet segment, behind the link interface (xmsg_link.h).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * A C port of RetroIO's NdLinkLayer, NdLinkHeader, Ieee8023Frame and NdMacAddress
 * (RetroIO src/RetroIO.Protocols.Xmsg.Ethernet), made on 2026-12-19. The behaviour, the constants
 * and the reasons for them are RetroIO's; every constant below carries the capture or the live
 * run it was measured from, as the C# does. Nothing was added that the C# does not do. Where the
 * link interface asks for something the C# has no counterpart for (start, stop, a state number),
 * the choice is written at the function and marked as ours.
 *
 * WHAT IS ON THE WIRE (RetroIO Ieee8023Frame.cs, VERIFIED on the wire 2026-08-01):
 *   0..5    destination MAC        08 00 26, then the system number LOW byte first, then 00
 *   6..11   source MAC
 *   12..13  802.3 LENGTH, big-endian (not an EtherType: above 1500 it is DIX and not ours)
 *   14..16  LLC: A8 A8 03 (DSAP, SSAP, UI). No SNAP.
 *   17..27  the 11-byte ND link header (below)
 *   28..    the SINTRAN datagram; frames are padded to 60 bytes, and the padding is not message.
 *
 * THE ND LINK HEADER (RetroIO NdLinkHeader.cs, VERIFIED on 96 frames, both directions):
 *   +0  0x0B  the header's own length (11), checked as a signature
 *   +1  0x02  constant on every frame seen, meaning unknown
 *   +2  kind  0x20 data, 0x3F acknowledge, 0x0F connection request, 0x1F connection confirm,
 *             0x60 / 0x6F disconnect request, 0x70 / 0x7F disconnect confirm. The HIGH nibble is
 *             the NPDU type; the low nibble is NOT explained.
 *   +3  0x00
 *   +4  sequence, SEVEN bits (wraps 0x7F -> 0x00, measured 2026-08-11)
 *   +5  first id field: the DESTINATION's link id (zero on a connection request)
 *   +7  second id field: the SENDER's own link id
 *   +9  trailing field: the payload length on data, 0 on acknowledge, the sender's system number
 *       on a connection request / confirm, unknown on a disconnect request.
 * The C# names the two id fields "sender" and "receiver" the other way round; the comments there
 * say so, and this port names them by what they hold.
 *
 * Same rules as the rest of the library: no heap, no threads, nothing blocks. The datagrams
 * waiting for the send window are kept inside the struct, so it is large (about 96 KiB).
 */
#ifndef XMSG_LINK_NDETH_H
#define XMSG_LINK_NDETH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libxmsg/link/xmsg_link.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* ---- the 802.3 frame ----------------------------------------------------------------------- */

#define NDETH_MAC_LEN        6u
#define NDETH_LENGTH_OFFSET  12u
#define NDETH_LLC_OFFSET     14u
#define NDETH_LLC_LEN        3u
#define NDETH_PAYLOAD_OFFSET 17u   /* where the ND link header starts */
#define NDETH_SAP            0xA8u /* the ND/COSMOS LLC service access point, DSAP and SSAP */
#define NDETH_LLC_UI         0x03u /* LLC control: unnumbered information */
#define NDETH_MAX_LLC_LENGTH 1500u /* above this the length field is an EtherType (DIX) */
#define NDETH_MIN_FRAME      60u   /* short frames are padded to this */
#define NDETH_MAX_FRAME      (NDETH_LLC_OFFSET + NDETH_MAX_LLC_LENGTH)

/* ---- the ND link header -------------------------------------------------------------------- */

#define NDETH_HDR_LEN        11u
#define NDETH_HDR_SIGNATURE0 0x0Bu
#define NDETH_HDR_SIGNATURE1 0x02u
/* Our connection request, repeated as a SINTRAN K repeats its own (MEASURED 2026-12-19, private
 * hub, two boots): eleven sends per burst (141-362 ms apart there; SINTRAN's timer is NOT known,
 * 200 ms is inside that spread), bursts 15, 30, 60, 120, 240 s apart, each with the next link id.
 * Past 240 s nothing was measured; the gap stays at 240 s (NOT VALIDATED). */
#define NDETH_REQUEST_SENDS        11u
#define NDETH_REQUEST_INTERVAL_MS  200u
#define NDETH_REQUEST_FIRST_GAP_MS 15000u
#define NDETH_REQUEST_LAST_GAP_MS  240000u
/** The largest datagram one frame carries: 1500 - 3 (LLC) - 11 (link header). */
#define NDETH_MAX_DATAGRAM (NDETH_MAX_LLC_LENGTH - NDETH_LLC_LEN - NDETH_HDR_LEN)
/** Sequences count through seven bits (RetroIO NdLinkHeader.SequenceModulus, MEASURED
 *  2026-08-11: no frame in three real captures has bit 7 set; 0x7F is followed by 0x00). */
#define NDETH_SEQ_MODULUS 128u

/** The kind byte (header +2). Only the values seen on the wire; see the top of this file. */
enum
{
    NDETH_KIND_CONNECTION_REQUEST = 0x0F,
    NDETH_KIND_CONNECTION_CONFIRM = 0x1F, /* accepted by D100 2026-08-27, D100's own 2026-11-21 */
    NDETH_KIND_DATA = 0x20,
    NDETH_KIND_ACKNOWLEDGE = 0x3F,
    NDETH_KIND_DISCONNECT_REQUEST_60 = 0x60, /* low nibble's meaning NOT known */
    NDETH_KIND_DISCONNECT_REQUEST_NS = 0x6F, /* by network service, both-ends capture 2026-08-03 */
    NDETH_KIND_DISCONNECT_CONFIRM_70 = 0x70, /* INFERRED from where it sits, never documented */
    NDETH_KIND_DISCONNECT_CONFIRM_7F = 0x7F  /* MEASURED 2026-11-21 */
};

/** One ND link header, the fields named by what they hold. */
typedef struct NdEthHeader
{
    uint8_t kind;
    uint8_t sequence;
    uint16_t dest_link_id; /**< +5: the destination's link id (C# SenderLinkId) */
    uint16_t own_link_id;  /**< +7: the sender's own link id (C# ReceiverLinkId) */
    uint16_t trailing;     /**< +9: payload length on data only; see the top of this file */
} NdEthHeader;

/** The station address of an ND system number: 08 00 26, LOW byte, HIGH byte, physical user. */
void ndeth_mac_from_system(uint16_t system_number, uint8_t physical_user,
                           uint8_t out[NDETH_MAC_LEN]);
/** The system number in an ND address; false when the address has no ND prefix. */
bool ndeth_mac_system(const uint8_t mac[NDETH_MAC_LEN], uint16_t *system_number);
/** The next sequence, wrapping in seven bits. */
uint8_t ndeth_next_sequence(uint8_t sequence);

/** Parse a header; false when too short or the signature bytes are wrong. */
bool ndeth_header_parse(const uint8_t *src, size_t len, NdEthHeader *out);
/** Write a header in wire order into 11 bytes. */
void ndeth_header_write(const NdEthHeader *h, uint8_t out[NDETH_HDR_LEN]);

/**
 * @brief Build a whole frame: MACs, the 802.3 length, LLC, then `payload` (link header and
 * datagram), padded with zeros to 60 bytes. Returns the frame length, or 0 when `cap` is too
 * small or the declared length would pass 1500.
 */
size_t ndeth_frame_build(const uint8_t dest[NDETH_MAC_LEN], const uint8_t src[NDETH_MAC_LEN],
                         const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap);
/**
 * @brief Parse a received frame. False (never an error) for DIX, a foreign SAP, a non-UI control
 * byte, or a declared length past the end of the buffer: a node on a shared segment sees all of
 * those. `payload` is the LLC payload, its length taken from the DECLARED 802.3 length (the
 * padding after it is not message, and in one capture held four non-zero bytes).
 */
bool ndeth_frame_parse(const uint8_t *frame, size_t len, const uint8_t **dest, const uint8_t **src,
                       const uint8_t **payload, size_t *payload_len);

/* ---- the link ------------------------------------------------------------------------------ */

/** First data sequence on a fresh connection (MEASURED 2026-08-04: D100 starts at 0 and does not
 *  follow a peer that starts at 1). */
#define NDETH_INITIAL_SEQUENCE 0u
/** Frames left unacknowledged before sending stops and datagrams queue. MEASURED, a floor and not
 *  the protocol's limit: the widest burst any real ND was seen to send (D100 to D102,
 *  ND-TO-ND-WRITE-2026-08-10 readback-proves-content.pcapng). With no window, live on D100
 *  2026-08-10, our backlog reached 33 and D100 gave up with SINTRAN error 267B. */
#define NDETH_SEND_WINDOW 6u
/** Frames outstanding before the peer has told us where our numbering is: one, so exactly one
 *  frame has to be kept for a resend (RetroIO UnpositionedWindow). */
#define NDETH_UNPOSITIONED_WINDOW 1u
/** Datagrams that may wait behind the window; ours, not the protocol's. */
#define NDETH_MAX_QUEUED 64u
/** The sequence byte and trailing field of the disconnect request a reopen sends, COPIED from
 *  the one capture (D102, 2026-11-21); their meaning is NOT known. */
#define NDETH_REOPEN_DISCONNECT_SEQUENCE 0x03u
#define NDETH_REOPEN_DISCONNECT_TRAILING 0x0001u

/** Where outgoing whole frames go. Returns 0 when sent, negative when the transport is gone. A
 *  frame transport (RETH over TCP, a pcap device) takes a frame whole or not at all. */
typedef struct NdEthTransport
{
    void *ctx;
    int (*send_frame)(void *ctx, const uint8_t *frame, size_t len);
} NdEthTransport;

/** The link's state number, as given to XmsgLinkUp.state (ours: the C# has flags, not states). */
typedef enum NdEthState
{
    NDETH_STATE_NO_PEER = 0,   /**< no frame from the peer yet and no reopen asked for */
    NDETH_STATE_REOPENING = 1, /**< our disconnect or connection request is out */
    NDETH_STATE_UP = 2         /**< the peer is known: datagrams go out */
} NdEthState;

/** What the link counts; the names are RetroIO's properties. */
typedef struct NdEthStats
{
    uint32_t data_frames_received;
    uint32_t acknowledgements_received;
    uint32_t duplicate_data_frames_received; /**< above zero is a fault, almost always ours */
    uint32_t stale_acknowledgements;
    uint32_t unknown_kinds_received;
    uint32_t connection_requests_received;
    uint32_t connection_requests_sent;
    uint32_t connection_confirms_received;
    uint32_t connection_confirms_sent;
    uint32_t disconnect_requests_received;
    uint32_t disconnect_confirms_received;
    uint32_t disconnect_confirms_sent;
    uint32_t datagrams_refused_queue_full;
} NdEthStats;

/** The ND Ethernet link for one peer. Opaque to callers; fields are here for static storage. */
typedef struct XmsgLinkNdEth
{
    NdEthTransport transport;
    XmsgLinkUp up;
    uint16_t local_system;
    uint8_t local_mac[NDETH_MAC_LEN];
    uint16_t local_link_id;
    uint16_t peer_system; /**< configured peer for start() (0: wait for the peer to speak) */
    uint8_t peer_mac[NDETH_MAC_LEN];
    uint16_t peer_link_id; /**< 0 until learned */
    bool has_learned_peer;
    int reopen; /**< 0 none, 1 waiting for disconnect confirm, 2 for connection confirm */
    int reopen_retries_left;
    uint8_t next_sequence;
    uint8_t peer_next_expected;
    uint8_t next_expected_from_peer;
    bool have_seen_peer_data;
    /* A connection stands: our request was confirmed, we confirmed the peer's, or the peer sends
     * data or acknowledgements. Cleared by a disconnect request, a new request of ours, stop and a
     * lost carrier. Learning the peer's address is not enough: a 60 teaches it too. */
    bool connected;
    bool have_peer_position;
    /* The one datagram sent before the peer's position was known (RetroIO _unpositioned). */
    bool have_unpositioned;
    uint16_t unpositioned_len;
    uint8_t unpositioned[NDETH_MAX_DATAGRAM];
    /* Datagrams waiting for the window, oldest first (a ring). */
    uint16_t queue_len[NDETH_MAX_QUEUED];
    uint8_t queue[NDETH_MAX_QUEUED][NDETH_MAX_DATAGRAM];
    unsigned queue_head;
    unsigned queue_count;
    /* reserve/commit buffer, and the frame being built. */
    uint8_t reserve_buf[NDETH_MAX_DATAGRAM];
    bool reserved;
    uint8_t frame[NDETH_MAX_FRAME];
    int transport_error; /**< the first negative send_frame result, reported by push */
    /* Our connection request while it waits for its confirm (MEASURED from a SINTRAN K, see
     * xmsg_link_ndeth.c open_new_connection): sends in this burst, when the burst and the last
     * send were, and the time to the next burst. */
    uint8_t req_sent;
    uint32_t req_burst_ms;
    uint32_t req_last_ms;
    uint32_t req_gap_ms;
    XmsgFrameTap tap;    /**< the frame observer (xmsg_link.h); no function = none */
    uint32_t tap_now_ms; /**< the time given with the last call in, for the tap of frames we send */
    int last_state;
    NdEthStats stats;
} XmsgLinkNdEth;

/**
 * @brief Set the link up and fill in `out`.
 * @param local_system  this node's ND system number (its MAC is built from it)
 * @param local_link_id this node's link id; any value the peer has not seen from us, never 0
 * @param peer_system   the peer to open a connection to on start(), or 0 to wait for the peer
 */
int xmsg_link_ndeth_init(XmsgLinkNdEth *l, uint16_t local_system, uint16_t local_link_id,
                         uint16_t peer_system, const NdEthTransport *transport,
                         const XmsgLinkUp *up, XmsgLink *out);

/** Close the connection and open a new one, as a SINTRAN machine does when its XMSG restarts
 *  (RetroIO Reopen, MEASURED 2026-11-21): 0x60, wait for 0x7F, 0x0F with a new link id, wait for
 *  0x1F. Datagrams wait in the queue meanwhile. */
void xmsg_link_ndeth_reopen(XmsgLinkNdEth *l, uint16_t peer_system);

/** Send one datagram: XMSG_OK when it went out, XMSG_EAGAIN when it was queued behind the window
 *  (queued is NOT sent; RetroIO NdSendOutcome.Queued), XMSG_ESTATE when no peer is known,
 *  XMSG_EINVAL when empty or too long, XMSG_ENOSPC when the queue is full. */
int xmsg_link_ndeth_send(XmsgLinkNdEth *l, const uint8_t *datagram, size_t len);

/** Take one received frame. XMSG_OK when it was an ND frame for us, XMSG_EPROTO otherwise. */
int xmsg_link_ndeth_rx(XmsgLinkNdEth *l, const uint8_t *frame, size_t len, uint32_t now_ms);

/** Frames sent and not acknowledged, and how many may be right now. */
unsigned xmsg_link_ndeth_outstanding(const XmsgLinkNdEth *l);
unsigned xmsg_link_ndeth_window(const XmsgLinkNdEth *l);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_LINK_NDETH_H */

/*
 * xmsg_link_lapb.h - the XMSG link over an HDLC line: LAPB in the ND dialect and the frame
 * format the transport wants (xmsg_link.h).
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * This is the code that sat inside xmsg_node.c until 2026-12-19, moved here unchanged: the byte
 * framer (RFC 1662 style flags, escapes and FCS-16, for a TCP bridge such as nd100x --hdlc or a
 * USB serial gateway), or whole frames with or without the FCS for line hardware that frames
 * itself, and the LAPB link (lapb.h) that numbers, windows and resends the frames.
 *
 * The LapbLink itself stays where it was, in XmsgNode.lapb, and this link works on it through a
 * pointer. Programs and tests read the LAPB state and statistics there (node.lapb.stats,
 * lapb_peer_node(&node.lapb)), and moving it would have changed every one of them; that is a
 * separate decision, not part of putting the link behind an interface.
 */
#ifndef XMSG_LINK_LAPB_H
#define XMSG_LINK_LAPB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "libhdlc/byte_frame.h"
#include "libxmsg/lapb/lapb.h"
#include "libxmsg/link/xmsg_link.h"
#include "libxmsg/xmsg_config.h"
#include "libxmsg/xmsg_ports.h"

#ifdef __cplusplus
extern "C"
{
#endif

/** How the transport carries frames. */
typedef enum XmsgFraming
{
    XMSG_FRAMING_ASYNC = 0, /**< RFC 1662 byte stream: TCP bridge, USB serial gateway */
    XMSG_FRAMING_RAW = 1    /**< whole frames: line hardware that frames and checks the FCS */
} XmsgFraming;

/** The LAPB link's state. Set up with xmsg_link_lapb_init(); the fields are private. */
typedef struct XmsgLinkLapb
{
    LapbLink *lapb; /**< the LAPB link, owned by the caller (XmsgNode.lapb) */
    XmsgTransportPort transport;
    XmsgLinkUp up;
    XmsgFraming framing;
    bool transport_adds_fcs; /**< raw framing only: the hardware appends and checks the FCS */
    uint32_t accm;           /**< async framing: the control characters escaped on the way out */

    byte_frame_rx rx;
    byte_frame_tx tx;
    uint8_t rx_buf[XMSG_LAPB_N1 + 4];
    uint8_t tx_frame[XMSG_LAPB_N1 + 2];             /**< the frame being sent */
    uint8_t tx_scratch[2 * (XMSG_LAPB_N1 + 4) + 2]; /**< its encoded bytes */
    size_t tx_len;                                  /**< encoded bytes in tx_scratch */
    size_t tx_sent;                                 /**< of which already accepted */
    bool tx_frame_open;                             /**< a frame is being encoded/sent */
    XmsgFrameTap tap; /**< the frame observer (xmsg_link.h); no function = none */
} XmsgLinkLapb;

/**
 * @brief Set up the link over an initialised-to-be LapbLink and make `out` point at it.
 * @param l         Link state.
 * @param lapb      The LAPB link to run (initialised here with `lapb_cfg`).
 * @param lapb_cfg  LAPB parameters.
 * @param framing   How the transport carries frames.
 * @param transport_adds_fcs Raw framing: the hardware appends and checks the FCS.
 * @param accm      Async framing: BYTE_FRAME_ACCM_NONE (nd100x) or ALL_CONTROL (USB gateway).
 * @param transport Where outgoing bytes or frames go; `write` must be set.
 * @param up        Where the link reports to.
 * @param out       Filled with the table and `l`.
 * @return XMSG_OK or XMSG_EINVAL.
 */
int xmsg_link_lapb_init(XmsgLinkLapb *l, LapbLink *lapb, const LapbConfig *lapb_cfg,
                        XmsgFraming framing, bool transport_adds_fcs, uint32_t accm,
                        const XmsgTransportPort *transport, const XmsgLinkUp *up, XmsgLink *out);

/** @brief The framer's receive statistics (FCS errors and the rest). */
const byte_frame_rx_stats *xmsg_link_lapb_rx_stats(const XmsgLinkLapb *l);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_LINK_LAPB_H */

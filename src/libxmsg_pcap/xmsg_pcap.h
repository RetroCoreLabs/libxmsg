/*
 * xmsg_pcap.h - an optional pcap writer for the frame tap at a link's lower edge.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * A SEPARATE library (xmsg::pcap, CMake option XMSG_WITH_PCAP) that the core never depends on, like
 * xmsg::tcp. It turns the calls of an XmsgFrameTap (libxmsg/link/xmsg_link.h) into a classic pcap
 * stream that Wireshark and tcpdump read. It opens no file and reads no clock itself (library code
 * must not, house C standard 7.4/9.4): the program gives it a write function, and optionally a
 * clock, in XmsgPcapOutput.
 *
 * Checked on 2026-12-19, not taken from memory:
 *   - link types, https://www.tcpdump.org/linktypes.html: LINKTYPE_ETHERNET = 1 ("IEEE 802.3
 *     Ethernet"), for the ND Ethernet link; LINKTYPE_LAPB_WITH_DIR = 207 ("X.25 LAPB, with a
 *     direction header"), for the LAPB link;
 *   - https://www.tcpdump.org/linktypes/LINKTYPE_LAPB_WITH_DIR.html: one direction octet, zero for
 *     a frame the capturing host received and non-zero for one it sent, then the LAPB frame;
 *   - Wireshark epan/dissectors/packet-lapb.c reads address and control and hands the rest on,
 *     with no FCS handling, so the frame goes in without its FCS (the LAPB tap gives it so).
 *     Wireshark hands the information field to its X.25 dissector, which does not know XMSG;
 *   - the file layout of RetroIO's PcapWriter.cs (the hub's capture files), so one Wireshark
 *     set-up reads both: magic A1B2C3D4 written little-endian (microsecond times), version 2.4,
 *     zone 0, accuracy 0, snap length 65535; each record: seconds, microseconds, stored length,
 *     length on the wire, all little-endian, then the bytes.
 *
 * Typical use:
 *   static XmsgPcap cap;
 *   XmsgPcapOutput out = {file, my_write, my_clock_us};
 *   xmsg_pcap_start(&cap, XMSG_PCAP_LINKTYPE_ETHERNET, &out);   // the node runs on Ethernet
 *   XmsgFrameTap tap = xmsg_pcap_tap(&cap);
 *   xmsg_node_set_frame_tap(&node, &tap);
 */
#ifndef XMSG_PCAP_H
#define XMSG_PCAP_H

#include <stddef.h>
#include <stdint.h>

#include "libxmsg/link/xmsg_link.h"
#include "libxmsg/xmsg_errors.h"

#ifdef __cplusplus
extern "C"
{
#endif

/* clang-format off */
#define XMSG_PCAP_LINKTYPE_ETHERNET      1u   /**< LINKTYPE_ETHERNET: the ND Ethernet link */
#define XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR 207u /**< LINKTYPE_LAPB_WITH_DIR: the LAPB link */
#define XMSG_PCAP_FILE_HEADER_LEN        24u
#define XMSG_PCAP_RECORD_HEADER_LEN      16u
#define XMSG_PCAP_SNAP_LEN               65535u /**< as RetroIO's PcapWriter */
/* clang-format on */

/** Where the bytes go, and where the time comes from. */
typedef struct XmsgPcapOutput
{
    void *ctx;
    /** Take `len` bytes; return `len`, or a negative value when they could not be stored. */
    int (*write)(void *ctx, const uint8_t *bytes, size_t len);
    /** Microseconds since 1970-01-01 UTC. NULL: the tap's own milliseconds are used as the time
     *  (from 1970, so a viewer shows time since the link's clock started). */
    uint64_t (*clock_us)(void *ctx);
} XmsgPcapOutput;

/** One capture. Set up with xmsg_pcap_start(); read `frames` and `error`, leave the rest. */
typedef struct XmsgPcap
{
    XmsgPcapOutput out;
    uint32_t link_type;
    uint32_t frames; /**< records written */
    int error; /**< the first failed write (negative), or 0; once set, nothing more is written */
} XmsgPcap;

/** @brief The 24-byte file header. @return XMSG_PCAP_FILE_HEADER_LEN. */
size_t xmsg_pcap_file_header(uint8_t out[XMSG_PCAP_FILE_HEADER_LEN], uint32_t link_type);

/**
 * @brief Start a capture: write the file header.
 * @param link_type XMSG_PCAP_LINKTYPE_ETHERNET or XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR.
 * @return XMSG_OK; XMSG_EINVAL (NULL, no write function, another link type); the write's
 *         negative value when the header could not be written.
 */
int xmsg_pcap_start(XmsgPcap *p, uint32_t link_type, const XmsgPcapOutput *out);

/**
 * @brief Write one record. For LAPB_WITH_DIR the direction octet (1 sent, 0 received) goes before
 *        the frame and counts in both lengths. A frame over the snap length is stored cut, its
 *        length on the wire kept.
 * @return XMSG_OK; the stored error once a write has failed; XMSG_EINVAL.
 */
int xmsg_pcap_write(XmsgPcap *p, int outgoing, const uint8_t *frame, size_t len, uint32_t now_ms);

/** @brief The tap for xmsg_node_set_frame_tap(); `p` must outlive it. Its ctx is `p`. */
XmsgFrameTap xmsg_pcap_tap(XmsgPcap *p);

#ifdef __cplusplus
}
#endif

#endif /* XMSG_PCAP_H */

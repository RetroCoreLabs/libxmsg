/*
 * test_pcap.c - the frame tap at a link's lower edge, and xmsg::pcap, which turns it into a
 *               classic pcap file.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The numbers checked here were read on 2026-12-19, not taken from memory:
 *   - https://www.tcpdump.org/linktypes.html: LINKTYPE_ETHERNET = 1 ("IEEE 802.3 Ethernet"),
 *     LINKTYPE_LAPB_WITH_DIR = 207 ("X.25 LAPB, with a direction header");
 *   - https://www.tcpdump.org/linktypes/LINKTYPE_LAPB_WITH_DIR.html: one direction octet, "zero
 *     if the frame was received by the host that captured the traffic and non-zero if the frame
 *     was sent by that host", then the LAPB frame;
 *   - Wireshark epan/dissectors/packet-lapb.c: the dissector reads the address and control octets
 *     and hands the rest on, with no FCS handling, so the frame is written without its FCS;
 *   - the file header and record layout of RetroIO's PcapWriter.cs (the hub's capture files):
 *     magic A1B2C3D4 written little-endian (microsecond times), version 2.4, zone 0, accuracy 0,
 *     snap length 65535, then per frame seconds, microseconds, stored length, length on the wire.
 */
#include "libxmsg/link/xmsg_link_lapb.h"
#include "libxmsg/link/xmsg_link_ndeth.h"
#include "libxmsg_pcap/xmsg_pcap.h"

#include "test_util.h"

#include <stdio.h>

/* ---- a byte sink standing in for the program's file ---------------------------------------- */

typedef struct Sink
{
    uint8_t bytes[4096];
    size_t len;
    int fail_after; /**< refuse once this many bytes are stored; -1 = never */
} Sink;

static int sink_write(void *ctx, const uint8_t *bytes, size_t len)
{
    Sink *s = (Sink *)ctx;
    if ((s->fail_after >= 0 && s->len + len > (size_t)s->fail_after) ||
        s->len + len > sizeof s->bytes)
    {
        return -1;
    }
    memcpy(s->bytes + s->len, bytes, len);
    s->len += len;
    return (int)len;
}

static uint64_t s_clock_us;
static uint64_t fixed_clock(void *ctx)
{
    (void)ctx;
    return s_clock_us;
}

static void link_type_numbers_are_the_documented_ones(void)
{
    CHECK_EQ(XMSG_PCAP_LINKTYPE_ETHERNET, 1u);
    CHECK_EQ(XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR, 207u);
}

static void file_headers_match_retroio(void)
{
    uint8_t h[XMSG_PCAP_FILE_HEADER_LEN];
    CHECK_EQ(xmsg_pcap_file_header(h, XMSG_PCAP_LINKTYPE_ETHERNET), XMSG_PCAP_FILE_HEADER_LEN);
    CHECK_BYTES(h, sizeof h,
                "D4 C3 B2 A1 02 00 04 00 00 00 00 00 00 00 00 00 FF FF 00 00 01 00 00 00");
    CHECK_EQ(xmsg_pcap_file_header(h, XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR), XMSG_PCAP_FILE_HEADER_LEN);
    CHECK_BYTES(h, sizeof h,
                "D4 C3 B2 A1 02 00 04 00 00 00 00 00 00 00 00 00 FF FF 00 00 CF 00 00 00");
}

/* An Ethernet frame is stored as it is; a LAPB frame gets the direction octet first. */
static void records_carry_time_lengths_and_direction(void)
{
    static XmsgPcap p;
    Sink s;
    XmsgPcapOutput out = {&s, sink_write, fixed_clock};
    static const uint8_t eth[] = {0x08, 0x00, 0x26, 0x64, 0x00, 0x00};
    static const uint8_t sabm[] = {0x01, 0x3F};

    memset(&s, 0, sizeof s);
    s.fail_after = -1;
    s_clock_us = 1734600000ull * 1000000ull + 123456ull; /* 2024-12-19 09:20:00.123456 UTC */
    CHECK_EQ(xmsg_pcap_start(&p, XMSG_PCAP_LINKTYPE_ETHERNET, &out), XMSG_OK);
    CHECK_EQ(s.len, XMSG_PCAP_FILE_HEADER_LEN);
    xmsg_pcap_tap(&p).frame(&p, 1, eth, sizeof eth, 0);
    /* 1734600000 = 0x6763E540, 123456 = 0x0001E240, 6 bytes stored and on the wire. */
    CHECK_BYTES(s.bytes + XMSG_PCAP_FILE_HEADER_LEN, 16 + sizeof eth,
                "40 E5 63 67 40 E2 01 00 06 00 00 00 06 00 00 00 08 00 26 64 00 00");
    CHECK_EQ(p.frames, 1);

    memset(&s, 0, sizeof s);
    s.fail_after = -1;
    CHECK_EQ(xmsg_pcap_start(&p, XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR, &out), XMSG_OK);
    xmsg_pcap_tap(&p).frame(&p, 1, sabm, sizeof sabm, 0);
    xmsg_pcap_tap(&p).frame(&p, 0, sabm, sizeof sabm, 0);
    CHECK_BYTES(s.bytes + XMSG_PCAP_FILE_HEADER_LEN + 8, 8 + 3, "03 00 00 00 03 00 00 00 01 01 3F");
    CHECK_BYTES(s.bytes + XMSG_PCAP_FILE_HEADER_LEN + 16 + 3 + 8, 8 + 3,
                "03 00 00 00 03 00 00 00 00 01 3F");
    CHECK_EQ(p.frames, 2);
}

/* Without a clock the link's own milliseconds are the time (from 1970, so a viewer shows it as
 * time since the start). */
static void without_a_clock_the_link_time_is_used(void)
{
    static XmsgPcap p;
    Sink s;
    XmsgPcapOutput out = {&s, sink_write, NULL};
    static const uint8_t f[] = {0xAA};
    memset(&s, 0, sizeof s);
    s.fail_after = -1;
    CHECK_EQ(xmsg_pcap_start(&p, XMSG_PCAP_LINKTYPE_ETHERNET, &out), XMSG_OK);
    xmsg_pcap_tap(&p).frame(&p, 0, f, sizeof f, 3250); /* 3.250 s */
    CHECK_BYTES(s.bytes + XMSG_PCAP_FILE_HEADER_LEN, 8, "03 00 00 00 90 D0 03 00");
}

/* A write that fails is kept, not hidden: the first error stays, nothing more is written. */
static void a_failed_write_is_reported_and_stops_the_capture(void)
{
    static XmsgPcap p;
    Sink s;
    XmsgPcapOutput out = {&s, sink_write, fixed_clock};
    static const uint8_t f[] = {0x01, 0x02, 0x03};
    memset(&s, 0, sizeof s);
    s.fail_after = XMSG_PCAP_FILE_HEADER_LEN + 4; /* the record header does not fit */
    CHECK_EQ(xmsg_pcap_start(&p, XMSG_PCAP_LINKTYPE_ETHERNET, &out), XMSG_OK);
    xmsg_pcap_tap(&p).frame(&p, 0, f, sizeof f, 0);
    CHECK(p.error < 0);
    CHECK_EQ(p.frames, 0);
    s.fail_after = -1;
    xmsg_pcap_tap(&p).frame(&p, 0, f, sizeof f, 0);
    CHECK_EQ(p.frames, 0);
    CHECK_EQ(s.len, XMSG_PCAP_FILE_HEADER_LEN);
    /* Refused at the start: a file header that cannot be written, an unknown link type. */
    memset(&s, 0, sizeof s);
    s.fail_after = 3;
    CHECK(xmsg_pcap_start(&p, XMSG_PCAP_LINKTYPE_ETHERNET, &out) < 0);
    s.fail_after = -1;
    CHECK_EQ(xmsg_pcap_start(&p, 105u, &out), XMSG_EINVAL);
    CHECK_EQ(xmsg_pcap_start(NULL, XMSG_PCAP_LINKTYPE_ETHERNET, &out), XMSG_EINVAL);
}

/* ---- the taps in the links ------------------------------------------------------------------ */

typedef struct Seen
{
    unsigned count;
    int outgoing[8];
    size_t len[8];
    uint8_t first[8][4];
} Seen;

static void on_tap(void *ctx, int outgoing, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    Seen *s = (Seen *)ctx;
    (void)now_ms;
    if (s->count < 8u)
    {
        s->outgoing[s->count] = outgoing;
        s->len[s->count] = len;
        memcpy(s->first[s->count], frame, (len < 4u) ? len : 4u);
    }
    s->count++;
}

static int eth_send(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    (void)frame;
    return (int)len;
}

static void up_seen(void *ctx, uint32_t now)
{
    (void)ctx;
    (void)now;
}
static void up_info(void *ctx, const uint8_t *info, size_t len)
{
    (void)ctx;
    (void)info;
    (void)len;
}
static void up_state(void *ctx, int state, bool up, const char *reason)
{
    (void)ctx;
    (void)state;
    (void)up;
    (void)reason;
}
static void up_done(void *ctx, uint32_t now)
{
    (void)ctx;
    (void)now;
}

/* The Ethernet link shows every whole frame: ours as it leaves, the peer's as it comes. */
static void the_ethernet_link_taps_both_ways(void)
{
    static XmsgLinkNdEth l;
    XmsgLink link;
    NdEthTransport t = {NULL, eth_send};
    XmsgLinkUp up = {NULL, up_seen, up_info, up_state, up_done};
    Seen seen;
    XmsgFrameTap tap = {&seen, on_tap};
    uint8_t f[64];
    uint8_t dst[NDETH_MAC_LEN], src[NDETH_MAC_LEN], hdr[NDETH_HDR_LEN];
    NdEthHeader h = {NDETH_KIND_CONNECTION_REQUEST, 0, 0, 0x0212, 100};
    size_t n;

    memset(&seen, 0, sizeof seen);
    CHECK_EQ(xmsg_link_ndeth_init(&l, 102, 0x2143, 100, &t, &up, &link), XMSG_OK);
    link.ops->set_tap(link.self, &tap);
    CHECK_EQ(link.ops->start(link.self, 0), XMSG_OK); /* our 0F leaves */
    CHECK_EQ(seen.count, 1);
    CHECK_EQ(seen.outgoing[0], 1);
    CHECK(seen.len[0] >= 14u + 3u + NDETH_HDR_LEN);
    CHECK_BYTES(seen.first[0], 4, "08 00 26 64"); /* to system 100 */

    ndeth_mac_from_system(102, 0, dst);
    ndeth_mac_from_system(100, 0, src);
    ndeth_header_write(&h, hdr);
    n = ndeth_frame_build(dst, src, hdr, sizeof hdr, f, sizeof f);
    CHECK_EQ(link.ops->rx_frame(link.self, f, n, 0), XMSG_OK);
    CHECK_EQ(seen.outgoing[1], 0); /* the peer's 0F, as it came */
    CHECK_EQ(seen.len[1], n);
    CHECK_BYTES(seen.first[1], 4, "08 00 26 66");
    CHECK_EQ(seen.outgoing[2], 1); /* our 1F */
    CHECK_EQ(seen.count, 3);

    /* No tap: nothing is called. */
    link.ops->set_tap(link.self, NULL);
    CHECK_EQ(link.ops->rx_frame(link.self, f, n, 0), XMSG_OK);
    CHECK_EQ(seen.count, 3);
}

static int lapb_write(void *ctx, const uint8_t *bytes, size_t len)
{
    (void)ctx;
    (void)bytes;
    return (int)len;
}

/* The LAPB link shows each frame without flags, escapes or FCS: address, control, information. */
static void the_lapb_link_taps_both_ways_without_fcs(void)
{
    static XmsgLinkLapb l;
    static LapbLink lapb;
    LapbConfig cfg;
    XmsgTransportPort tr;
    XmsgLink link;
    XmsgLinkUp up = {NULL, up_seen, up_info, up_state, up_done};
    Seen seen;
    XmsgFrameTap tap = {&seen, on_tap};
    /* The peer's UA answering our SABM, framed as nd100x sends it: 7E 01 73 FCS 7E. The FCS is
     * computed here, not typed in. */
    uint8_t ua[8] = {0x7E, 0x01, 0x73};
    uint16_t fcs = hdlc_fcs_compute(ua + 1, 2);

    memset(&seen, 0, sizeof seen);
    memset(&tr, 0, sizeof tr);
    tr.write = lapb_write;
    lapb_config_default(&cfg, 102);
    CHECK_EQ(xmsg_link_lapb_init(&l, &lapb, &cfg, XMSG_FRAMING_ASYNC, false, BYTE_FRAME_ACCM_NONE,
                                 &tr, &up, &link),
             XMSG_OK);
    link.ops->set_tap(link.self, &tap);
    CHECK_EQ(link.ops->start(link.self, 0), XMSG_OK);
    CHECK_EQ(link.ops->push(link.self, 0), 0);
    CHECK_EQ(seen.count, 1);
    CHECK_EQ(seen.outgoing[0], 1);
    /* Address, control (SABM with P) and the two bytes of our node number that this node's SABM
     * carries (102 = 0x66); an FCS would make it 6 bytes. Measured 2026-12-19. */
    CHECK_EQ(seen.len[0], 4);
    CHECK_BYTES(seen.first[0], 4, "01 3F 00 66");

    hdlc_fcs_append(ua + 3, fcs);
    ua[5] = 0x7E;
    CHECK_EQ(link.ops->rx_bytes(link.self, ua, 6, 10), XMSG_OK);
    CHECK_EQ(seen.count, 2);
    CHECK_EQ(seen.outgoing[1], 0);
    CHECK_EQ(seen.len[1], 2);
    CHECK_BYTES(seen.first[1], 2, "01 73");
}

/* ---- a real file, read back ------------------------------------------------------------------ */

static int file_write(void *ctx, const uint8_t *bytes, size_t len)
{
    return (fwrite(bytes, 1, len, (FILE *)ctx) == len) ? (int)len : -1;
}

static void a_file_reads_back_as_written(void)
{
    static XmsgPcap p;
    const char *path = "test_pcap_out.pcap";
    FILE *f = fopen(path, "wb");
    uint8_t back[64];
    static const uint8_t frame[] = {0x08, 0x00, 0x26, 0x66, 0x00, 0x00, 0x08, 0x00, 0x26, 0x64};
    CHECK(f != NULL);
    if (f == NULL)
    {
        return;
    }
    XmsgPcapOutput out = {f, file_write, fixed_clock};
    s_clock_us = 0;
    CHECK_EQ(xmsg_pcap_start(&p, XMSG_PCAP_LINKTYPE_ETHERNET, &out), XMSG_OK);
    xmsg_pcap_tap(&p).frame(&p, 1, frame, sizeof frame, 0);
    CHECK_EQ(fclose(f), 0);
    f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f == NULL)
    {
        return;
    }
    CHECK_EQ(fread(back, 1, sizeof back, f), 24u + 16u + sizeof frame);
    CHECK_EQ(fclose(f), 0);
    CHECK_EQ(remove(path), 0);
    CHECK_BYTES(back + 20, 4, "01 00 00 00");
    CHECK_BYTES(back + 32, 8, "0A 00 00 00 0A 00 00 00");
    CHECK(memcmp(back + 40, frame, sizeof frame) == 0);
}

int main(void)
{
    printf("[pcap]\n");
    link_type_numbers_are_the_documented_ones();
    file_headers_match_retroio();
    records_carry_time_lengths_and_direction();
    without_a_clock_the_link_time_is_used();
    a_failed_write_is_reported_and_stops_the_capture();
    the_ethernet_link_taps_both_ways();
    the_lapb_link_taps_both_ways_without_fcs();
    a_file_reads_back_as_written();
    TEST_DONE();
}

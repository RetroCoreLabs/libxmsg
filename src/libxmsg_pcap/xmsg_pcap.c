/*
 * xmsg_pcap.c - an optional pcap writer for the frame tap. See xmsg_pcap.h.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include "libxmsg_pcap/xmsg_pcap.h"

#include <string.h>

static void put_u16(uint8_t *at, uint16_t v)
{
    at[0] = (uint8_t)(v & 0xFFu);
    at[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *at, uint32_t v)
{
    at[0] = (uint8_t)(v & 0xFFu);
    at[1] = (uint8_t)((v >> 8) & 0xFFu);
    at[2] = (uint8_t)((v >> 16) & 0xFFu);
    at[3] = (uint8_t)(v >> 24);
}

size_t xmsg_pcap_file_header(uint8_t out[XMSG_PCAP_FILE_HEADER_LEN], uint32_t link_type)
{
    put_u32(out + 0, 0xA1B2C3D4u); /* microsecond times; little-endian as written */
    put_u16(out + 4, 2u);          /* version 2.4 */
    put_u16(out + 6, 4u);
    put_u32(out + 8, 0u);  /* this zone: UTC */
    put_u32(out + 12, 0u); /* timestamp accuracy: always 0 */
    put_u32(out + 16, XMSG_PCAP_SNAP_LEN);
    put_u32(out + 20, link_type);
    return XMSG_PCAP_FILE_HEADER_LEN;
}

/* All or nothing: a short write is a failed write, since a record cut in two spoils the file. */
static int put(XmsgPcap *p, const uint8_t *bytes, size_t len)
{
    int r;
    if (len == 0u)
    {
        return XMSG_OK;
    }
    r = p->out.write(p->out.ctx, bytes, len);
    if (r < 0)
    {
        return r;
    }
    return ((size_t)r == len) ? XMSG_OK : XMSG_EIO;
}

int xmsg_pcap_start(XmsgPcap *p, uint32_t link_type, const XmsgPcapOutput *out)
{
    uint8_t h[XMSG_PCAP_FILE_HEADER_LEN];
    int r;
    if (p == NULL || out == NULL || out->write == NULL ||
        (link_type != XMSG_PCAP_LINKTYPE_ETHERNET && link_type != XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR))
    {
        return XMSG_EINVAL;
    }
    memset(p, 0, sizeof *p);
    p->out = *out;
    p->link_type = link_type;
    (void)xmsg_pcap_file_header(h, link_type);
    r = put(p, h, sizeof h);
    if (r != XMSG_OK)
    {
        p->error = r;
    }
    return r;
}

int xmsg_pcap_write(XmsgPcap *p, int outgoing, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    uint8_t rec[XMSG_PCAP_RECORD_HEADER_LEN];
    uint8_t dir;
    uint64_t us;
    size_t extra;
    size_t wire;
    size_t stored;
    int r;
    if (p == NULL || (frame == NULL && len > 0u))
    {
        return XMSG_EINVAL;
    }
    if (p->error != 0)
    {
        return p->error;
    }
    us = (p->out.clock_us != NULL) ? p->out.clock_us(p->out.ctx) : (uint64_t)now_ms * 1000u;
    extra = (p->link_type == XMSG_PCAP_LINKTYPE_LAPB_WITH_DIR) ? 1u : 0u;
    wire = len + extra;
    stored = (wire > XMSG_PCAP_SNAP_LEN) ? XMSG_PCAP_SNAP_LEN : wire;
    put_u32(rec + 0, (uint32_t)(us / 1000000u));
    put_u32(rec + 4, (uint32_t)(us % 1000000u));
    put_u32(rec + 8, (uint32_t)stored);
    put_u32(rec + 12, (uint32_t)wire);
    r = put(p, rec, sizeof rec);
    if (r == XMSG_OK && extra != 0u)
    {
        /* LINKTYPE_LAPB_WITH_DIR: non-zero = sent by the capturing host, zero = received. */
        dir = (outgoing != 0) ? 1u : 0u;
        r = put(p, &dir, 1u);
    }
    if (r == XMSG_OK)
    {
        r = put(p, frame, stored - extra);
    }
    if (r != XMSG_OK)
    {
        p->error = r;
        return r;
    }
    p->frames++;
    return XMSG_OK;
}

static void tap_frame(void *ctx, int outgoing, const uint8_t *frame, size_t len, uint32_t now_ms)
{
    (void)xmsg_pcap_write((XmsgPcap *)ctx, outgoing, frame, len, now_ms);
}

XmsgFrameTap xmsg_pcap_tap(XmsgPcap *p)
{
    XmsgFrameTap t;
    t.ctx = p;
    t.frame = tap_frame;
    return t;
}

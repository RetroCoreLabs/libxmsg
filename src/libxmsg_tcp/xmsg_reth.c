/*
 * xmsg_reth.c - RETH: whole Ethernet frames over one TCP connection. See xmsg_reth.h.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
/* The Arduino IDE compiles every .c file under src/, so a board build must find nothing here. */
#if !defined(ARDUINO) && !defined(ESP_PLATFORM) && !defined(PICO_BUILD)

#include "libxmsg_tcp/xmsg_reth.h"

#include <string.h>

static const uint8_t k_magic[4] = {0x52, 0x45, 0x54, 0x48}; /* "RETH" */

void xmsg_reth_reader_init(XmsgRethReader *r)
{
    if (r != NULL)
    {
        memset(r, 0, sizeof *r);
    }
}

bool xmsg_reth_reader_greeted(const XmsgRethReader *r)
{
    return r != NULL && !r->failed && r->hello_have == XMSG_RETH_HELLO_LEN;
}

int xmsg_reth_reader_feed(XmsgRethReader *r, const uint8_t *bytes, size_t len,
                          XmsgRethFrameFn on_frame, void *ctx)
{
    size_t pos = 0;
    if (r == NULL || (bytes == NULL && len > 0u) || on_frame == NULL)
    {
        return XMSG_EINVAL;
    }
    if (r->failed)
    {
        return XMSG_EPROTO;
    }
    while (pos < len)
    {
        if (r->hello_have < XMSG_RETH_HELLO_LEN)
        {
            r->hello[r->hello_have++] = bytes[pos++];
            /* Only the four magic bytes are checked, as RetroIO does; the version byte is not. */
            if (r->hello_have == XMSG_RETH_HELLO_LEN &&
                memcmp(r->hello, k_magic, sizeof k_magic) != 0)
            {
                r->failed = true;
                return XMSG_EPROTO;
            }
            continue;
        }
        if (r->prefix_have < 2u)
        {
            r->prefix[r->prefix_have++] = bytes[pos++];
            if (r->prefix_have == 2u)
            {
                r->frame_len = ((size_t)r->prefix[0] << 8) | r->prefix[1];
                r->frame_have = 0;
                if (r->frame_len == 0u || r->frame_len > XMSG_RETH_MAX_FRAME)
                {
                    r->failed = true;
                    return XMSG_EPROTO;
                }
            }
            continue;
        }
        size_t want = r->frame_len - r->frame_have;
        size_t take = (len - pos < want) ? (len - pos) : want;
        memcpy(r->frame + r->frame_have, bytes + pos, take);
        r->frame_have += take;
        pos += take;
        if (r->frame_have == r->frame_len)
        {
            r->prefix_have = 0;
            on_frame(ctx, r->frame, r->frame_len);
        }
    }
    return XMSG_OK;
}

/* Put bytes behind what already waits; all or nothing, so a frame is never cut in the stream. */
static int queue_bytes(XmsgReth *r, const uint8_t *bytes, size_t len)
{
    if (r->out_len + len > sizeof r->out)
    {
        return XMSG_EIO;
    }
    memcpy(r->out + r->out_len, bytes, len);
    r->out_len += len;
    return XMSG_OK;
}

/* Send what the socket takes now. */
static int flush(XmsgReth *r)
{
    XmsgTransportPort port = xmsg_tcp_port(r->tcp);
    size_t sent = 0;
    while (sent < r->out_len)
    {
        int n = port.write(port.ctx, r->out + sent, r->out_len - sent);
        if (n < 0)
        {
            return XMSG_EIO;
        }
        if (n == 0)
        {
            break; /* the socket is full; the rest goes on a later poll */
        }
        sent += (size_t)n;
    }
    if (sent > 0u)
    {
        memmove(r->out, r->out + sent, r->out_len - sent);
        r->out_len -= sent;
    }
    return XMSG_OK;
}

int xmsg_reth_start(XmsgReth *r, XmsgTcp *tcp)
{
    uint8_t hello[XMSG_RETH_HELLO_LEN];
    if (r == NULL || tcp == NULL)
    {
        return XMSG_EINVAL;
    }
    if (!xmsg_tcp_connected(tcp))
    {
        return XMSG_ESTATE;
    }
    r->tcp = tcp;
    r->out_len = 0;
    xmsg_reth_reader_init(&r->reader);
    memcpy(hello, k_magic, sizeof k_magic);
    hello[4] = XMSG_RETH_VERSION;
    (void)queue_bytes(r, hello, sizeof hello);
    return (flush(r) == XMSG_OK) ? XMSG_OK : XMSG_EIO;
}

int xmsg_reth_send(XmsgReth *r, const uint8_t *frame, size_t len)
{
    uint8_t prefix[2];
    if (r == NULL || frame == NULL || len == 0u || len > XMSG_RETH_MAX_FRAME)
    {
        return XMSG_EINVAL;
    }
    if (r->tcp == NULL || !xmsg_tcp_connected(r->tcp))
    {
        return XMSG_ESTATE;
    }
    if (r->out_len + 2u + len > sizeof r->out)
    {
        return XMSG_EIO;
    }
    prefix[0] = (uint8_t)(len >> 8);
    prefix[1] = (uint8_t)(len & 0xFFu);
    (void)queue_bytes(r, prefix, sizeof prefix);
    (void)queue_bytes(r, frame, len);
    if (flush(r) != XMSG_OK)
    {
        return XMSG_EIO;
    }
    return (int)len;
}

int xmsg_reth_poll(XmsgReth *r, XmsgRethFrameFn on_frame, void *ctx)
{
    uint8_t buffer[2048];
    int n;
    if (r == NULL || r->tcp == NULL || on_frame == NULL)
    {
        return XMSG_EINVAL;
    }
    if (flush(r) != XMSG_OK)
    {
        xmsg_tcp_disconnect(r->tcp);
        return XMSG_EIO;
    }
    while ((n = xmsg_tcp_recv(r->tcp, buffer, sizeof buffer)) > 0)
    {
        if (xmsg_reth_reader_feed(&r->reader, buffer, (size_t)n, on_frame, ctx) != XMSG_OK)
        {
            xmsg_tcp_disconnect(r->tcp);
            return XMSG_EIO;
        }
    }
    return (n < 0) ? XMSG_EIO : XMSG_OK;
}

static int send_frame(void *ctx, const uint8_t *frame, size_t len)
{
    return xmsg_reth_send((XmsgReth *)ctx, frame, len);
}

NdEthTransport xmsg_reth_transport(XmsgReth *r)
{
    NdEthTransport t;
    t.ctx = r;
    t.send_frame = send_frame;
    return t;
}

#else

/* A translation unit must not be empty (ISO C). */
typedef int xmsg_reth_not_built_here;

#endif

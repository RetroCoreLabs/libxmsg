/*
 * xmsg_tcp.c - the optional HDLC-over-TCP transport. See xmsg_tcp.h.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
/* The Arduino IDE compiles every .c file under src/, so a board build must find nothing here. */
#if !defined(ARDUINO) && !defined(ESP_PLATFORM) && !defined(PICO_BUILD)

#include "libxmsg_tcp/xmsg_tcp.h"

#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET xmsg_tcp_sock;
#else
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
typedef int xmsg_tcp_sock;
#endif

/* No socket. Both a Windows INVALID_SOCKET and a failed POSIX descriptor convert to -1. */
#define XMSG_TCP_NONE ((intptr_t)-1)

/* Writing to a connection the peer closed must give an error, not kill the program. */
#ifdef MSG_NOSIGNAL
#define XMSG_TCP_SEND_FLAGS MSG_NOSIGNAL
#else
#define XMSG_TCP_SEND_FLAGS 0
#endif

static void close_socket(intptr_t s)
{
    if (s == XMSG_TCP_NONE)
    {
        return;
    }
#ifdef _WIN32
    (void)closesocket((xmsg_tcp_sock)s);
#else
    (void)close((xmsg_tcp_sock)s);
#endif
}

static bool would_block(void)
{
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
#endif
}

static bool set_nonblocking(intptr_t s)
{
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket((xmsg_tcp_sock)s, (long)FIONBIO, &on) == 0;
#else
    int flags = fcntl((xmsg_tcp_sock)s, F_GETFL, 0);
    return flags >= 0 && fcntl((xmsg_tcp_sock)s, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

/* A connected socket: non-blocking, and no waiting to fill a segment (HDLC frames are small and
 * the far end answers each one). */
static bool prepare_peer(intptr_t s)
{
    int one = 1;
    (void)setsockopt((xmsg_tcp_sock)s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one,
                     (socklen_t)sizeof one);
#ifdef SO_NOSIGPIPE
    (void)setsockopt((xmsg_tcp_sock)s, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one,
                     (socklen_t)sizeof one);
#endif
    return set_nonblocking(s);
}

/* Windows needs the socket library started once before any call; each XmsgTcp does its own, and
 * Windows counts them. */
static bool start_sockets(XmsgTcp *t)
{
#ifdef _WIN32
    if (!t->started)
    {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        {
            return false;
        }
        t->started = true;
    }
#else
    (void)t;
#endif
    return true;
}

void xmsg_tcp_init(XmsgTcp *t)
{
    if (t == NULL)
    {
        return;
    }
    t->listener = XMSG_TCP_NONE;
    t->peer = XMSG_TCP_NONE;
    t->started = false;
}

int xmsg_tcp_connect(XmsgTcp *t, const char *host, uint16_t port)
{
    if (t == NULL || host == NULL || port == 0)
    {
        return XMSG_EINVAL;
    }
    if (t->peer != XMSG_TCP_NONE)
    {
        return XMSG_ESTATE;
    }
    if (!start_sockets(t))
    {
        return XMSG_EIO;
    }

    /* The port as text for getaddrinfo, built by hand. */
    char service[6];
    char digits[5];
    size_t count = 0;
    for (uint16_t rest = port; rest != 0; rest = (uint16_t)(rest / 10u))
    {
        digits[count++] = (char)('0' + rest % 10u);
    }
    for (size_t i = 0; i < count; i++)
    {
        service[i] = digits[count - 1u - i];
    }
    service[count] = '\0';

    struct addrinfo hints;
    struct addrinfo *result = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, service, &hints, &result) != 0)
    {
        return XMSG_EIO;
    }
    intptr_t found = XMSG_TCP_NONE;
    for (const struct addrinfo *a = result; a != NULL && found == XMSG_TCP_NONE; a = a->ai_next)
    {
        intptr_t s = (intptr_t)socket(a->ai_family, a->ai_socktype, a->ai_protocol);
        if (s == XMSG_TCP_NONE)
        {
            continue;
        }
        if (connect((xmsg_tcp_sock)s, a->ai_addr, (socklen_t)a->ai_addrlen) == 0 && prepare_peer(s))
        {
            found = s;
        }
        else
        {
            close_socket(s);
        }
    }
    freeaddrinfo(result);
    if (found == XMSG_TCP_NONE)
    {
        return XMSG_EIO;
    }
    t->peer = found;
    return XMSG_OK;
}

int xmsg_tcp_listen(XmsgTcp *t, const char *address, uint16_t port)
{
    if (t == NULL)
    {
        return XMSG_EINVAL;
    }
    if (t->listener != XMSG_TCP_NONE)
    {
        return XMSG_ESTATE;
    }
    if (!start_sockets(t))
    {
        return XMSG_EIO;
    }

    struct addrinfo hints;
    struct addrinfo *result = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST;
    /* getaddrinfo only turns the address into its binary form; the port is filled in below. */
    if (getaddrinfo((address != NULL) ? address : "127.0.0.1", NULL, &hints, &result) != 0)
    {
        return XMSG_EINVAL;
    }
    struct sockaddr_in where;
    memcpy(&where, result->ai_addr, sizeof where);
    freeaddrinfo(result);
    where.sin_port = htons(port);

    intptr_t s = (intptr_t)socket(AF_INET, SOCK_STREAM, 0);
    if (s == XMSG_TCP_NONE)
    {
        return XMSG_EIO;
    }
#ifndef _WIN32
    /* POSIX: rebind a port whose last connection is still closing down. Not on Windows, where
     * this option would let two programs listen on the same port. */
    int one = 1;
    (void)setsockopt((xmsg_tcp_sock)s, SOL_SOCKET, SO_REUSEADDR, &one, (socklen_t)sizeof one);
#endif
    if (bind((xmsg_tcp_sock)s, (struct sockaddr *)&where, (socklen_t)sizeof where) != 0 ||
        listen((xmsg_tcp_sock)s, 1) != 0 || !set_nonblocking(s))
    {
        close_socket(s);
        return XMSG_EIO;
    }
    t->listener = s;
    return XMSG_OK;
}

uint16_t xmsg_tcp_listen_port(const XmsgTcp *t)
{
    if (t == NULL || t->listener == XMSG_TCP_NONE)
    {
        return 0;
    }
    struct sockaddr_in where;
    socklen_t size = (socklen_t)sizeof where;
    if (getsockname((xmsg_tcp_sock)t->listener, (struct sockaddr *)&where, &size) != 0)
    {
        return 0;
    }
    return ntohs(where.sin_port);
}

int xmsg_tcp_accept(XmsgTcp *t)
{
    if (t == NULL || t->listener == XMSG_TCP_NONE)
    {
        return XMSG_ESTATE;
    }
    if (t->peer != XMSG_TCP_NONE)
    {
        return 0;
    }
    intptr_t s = (intptr_t)accept((xmsg_tcp_sock)t->listener, NULL, NULL);
    if (s == XMSG_TCP_NONE)
    {
        return would_block() ? 0 : XMSG_EIO;
    }
    if (!prepare_peer(s))
    {
        close_socket(s);
        return XMSG_EIO;
    }
    t->peer = s;
    return 1;
}

bool xmsg_tcp_connected(const XmsgTcp *t)
{
    return t != NULL && t->peer != XMSG_TCP_NONE;
}

int xmsg_tcp_recv(XmsgTcp *t, uint8_t *buffer, size_t capacity)
{
    if (t == NULL || buffer == NULL || capacity == 0)
    {
        return XMSG_EINVAL;
    }
    if (t->peer == XMSG_TCP_NONE)
    {
        return XMSG_ESTATE;
    }
    int want = (capacity > 65536u) ? 65536 : (int)capacity;
    int got = (int)recv((xmsg_tcp_sock)t->peer, (char *)buffer, want, 0);
    if (got > 0)
    {
        return got;
    }
    if (got < 0 && would_block())
    {
        return 0;
    }
    xmsg_tcp_disconnect(t);
    return XMSG_EIO;
}

static int write_peer(void *ctx, const uint8_t *bytes, size_t len)
{
    XmsgTcp *t = (XmsgTcp *)ctx;
    if (t->peer == XMSG_TCP_NONE)
    {
        return XMSG_ESTATE;
    }
    int give = (len > 65536u) ? 65536 : (int)len;
    int sent = (int)send((xmsg_tcp_sock)t->peer, (const char *)bytes, give, XMSG_TCP_SEND_FLAGS);
    if (sent >= 0)
    {
        return sent;
    }
    /* A dead connection stays "connected" until xmsg_tcp_recv() reports it, so the program hears
     * of the loss in one place only. */
    return would_block() ? 0 : XMSG_EIO;
}

XmsgTransportPort xmsg_tcp_port(XmsgTcp *t)
{
    XmsgTransportPort port;
    memset(&port, 0, sizeof port);
    port.ctx = t;
    port.write = write_peer;
    return port;
}

void xmsg_tcp_disconnect(XmsgTcp *t)
{
    if (t == NULL)
    {
        return;
    }
    close_socket(t->peer);
    t->peer = XMSG_TCP_NONE;
}

void xmsg_tcp_close(XmsgTcp *t)
{
    if (t == NULL)
    {
        return;
    }
    xmsg_tcp_disconnect(t);
    close_socket(t->listener);
    t->listener = XMSG_TCP_NONE;
#ifdef _WIN32
    if (t->started)
    {
        (void)WSACleanup();
        t->started = false;
    }
#endif
}

#else

/* A translation unit must not be empty (ISO C). */
typedef int xmsg_tcp_not_built_here;

#endif

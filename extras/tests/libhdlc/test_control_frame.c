/*
 * test_control_frame.c - command (control) frames between a gateway and its host PC.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Every expected byte string below was computed with a separate bit-serial CRC in Python
 * (python -I, 2026-11-09), not by this library. The same strings are the worked examples in
 * extras/docs/control-frames.md, so the document cannot drift from the code without this test
 * failing.
 */
#include "libhdlc/byte_frame.h"
#include "libhdlc/control_frame.h"
#include "libhdlc/hdlc.h"
#include "test_util.h"

static void build_examples(void)
{
    uint8_t f[64];
    uint8_t st[2 + 2 * 64];
    static const uint8_t ok[] = {'O', 'K'};
    static const uint8_t level[] = {3};
    static const uint8_t period[] = {0xE8, 0x03};
    int n;

    n = control_frame_build(CONTROL_FRAME_PING, 7, 0, NULL, 0, f);
    CHECK_BYTES(f, (size_t)n, "FE 05 07 00 FD AE");
    n = byte_frame_encode(f, n, st);
    CHECK_BYTES(st, (size_t)n, "7E FE 7D 25 7D 27 7D 20 FD AE 7E");

    n = control_frame_build(CONTROL_FRAME_HELLO, 1, 0, NULL, 0, f);
    CHECK_BYTES(f, (size_t)n, "FE 01 01 00 4C 99");

    n = control_frame_build(CONTROL_FRAME_STATE, 4, 0, NULL, 0, f);
    CHECK_BYTES(f, (size_t)n, "FE 06 04 00 F1 6B");
    n = control_frame_build(CONTROL_FRAME_STATE_REPLY, 4, CONTROL_FRAME_FLAG_LAST,
                            (const uint8_t *)"wifi=on\n", 8, f);
    CHECK_BYTES(f, (size_t)n, "FE 87 04 01 77 69 66 69 3D 6F 6E 0A EB DC");

    n = control_frame_build(CONTROL_FRAME_REPLY, 7, CONTROL_FRAME_FLAG_LAST, ok, 2, f);
    CHECK_BYTES(f, (size_t)n, "FE 82 07 01 4F 4B 28 59");

    n = control_frame_build(CONTROL_FRAME_LOG_LEVEL, 2, 0, level, 1, f);
    CHECK_BYTES(f, (size_t)n, "FE 03 02 00 03 78 6C");

    n = control_frame_build(CONTROL_FRAME_STAT_PUSH, 3, 0, period, 2, f);
    CHECK_BYTES(f, (size_t)n, "FE 04 03 00 E8 03 6E EC");
    n = byte_frame_encode(f, n, st);
    CHECK_BYTES(st, (size_t)n, "7E FE 7D 24 7D 23 7D 20 E8 7D 23 6E EC 7E");
}

static void parse_and_the_two_locks(void)
{
    static const uint8_t reply[] = {0xFE, 0x82, 0x07, 0x01, 0x4F, 0x4B, 0x28, 0x59};
    uint8_t data[8];
    control_frame cf;
    uint16_t crc;

    CHECK(control_frame_parse(reply, (int)sizeof reply, &cf));
    CHECK_EQ(cf.type, CONTROL_FRAME_REPLY);
    CHECK_EQ(cf.id, 7);
    CHECK_EQ(cf.flags, CONTROL_FRAME_FLAG_LAST);
    CHECK_EQ(cf.payload_len, 2);
    CHECK(memcmp(cf.payload, "OK", 2) == 0);
    CHECK_EQ(control_frame_crc(reply, (int)sizeof reply), CONTROL_FRAME_RESIDUE);
    CHECK(!control_frame_is_data(reply, (int)sizeof reply));

    /* Lock 1: any other address is data, even with a control-frame check. */
    memcpy(data, reply, sizeof reply);
    data[0] = 0x01;
    CHECK(!control_frame_parse(data, (int)sizeof data, &cf));

    /* Lock 2: the same bytes at address 0xFE with a NORMAL (inverted) HDLC FCS is data. */
    crc = HDLC_CRC_INIT;
    for (int i = 0; i < 6; i++)
    {
        crc = hdlc_crc_byte(crc, reply[i]);
    }
    crc = (uint16_t)~crc;
    memcpy(data, reply, 6);
    data[6] = (uint8_t)(crc & 0xFFu);
    data[7] = (uint8_t)(crc >> 8u);
    CHECK(control_frame_is_data(data, 8));
    CHECK(!control_frame_parse(data, 8, &cf));

    /* Too short, and a damaged check. */
    CHECK(!control_frame_parse(reply, CONTROL_FRAME_OVERHEAD - 1, &cf));
    memcpy(data, reply, sizeof reply);
    data[4] ^= 0x01u;
    CHECK(!control_frame_parse(data, (int)sizeof data, &cf));
}

static void payload_limits(void)
{
    static uint8_t big[CONTROL_FRAME_MAX_PAYLOAD + 1];
    static uint8_t f[BYTE_FRAME_MAX + 8];
    control_frame cf;
    int n = control_frame_build(CONTROL_FRAME_COMMAND, 9, 0, big, CONTROL_FRAME_MAX_PAYLOAD, f);
    CHECK_EQ(n, BYTE_FRAME_MAX);
    CHECK(control_frame_parse(f, n, &cf));
    CHECK_EQ(cf.payload_len, CONTROL_FRAME_MAX_PAYLOAD);
    CHECK_EQ(
        control_frame_build(CONTROL_FRAME_COMMAND, 9, 0, big, CONTROL_FRAME_MAX_PAYLOAD + 1, f),
        -1);
    CHECK_EQ(control_frame_build(CONTROL_FRAME_COMMAND, 9, 0, big, -1, f), -1);
}

/* The text of a HELLO_REPLY or a STATE_REPLY: whole "key=value\n" lines. */
static bool text_is(const char *text, size_t len, const char *want)
{
    return len == strlen(want) && memcmp(text, want, len) == 0;
}

static void key_value_lines(void)
{
    char t[32];
    size_t n = 0;
    long most = (long)(~0ul >> 1);

    memset(t, '#', sizeof t);
    n = control_frame_line(t, sizeof t, n, "wifi", "up");
    CHECK(text_is(t, n, "wifi=up\n"));
    CHECK_EQ(t[n], '#'); /* no end mark is written past the text */
    n = control_frame_line_int(t, sizeof t, n, "rssi", -61);
    CHECK(text_is(t, n, "wifi=up\nrssi=-61\n"));
    n = control_frame_line(t, sizeof t, n, "peer", NULL);
    CHECK(text_is(t, n, "wifi=up\nrssi=-61\npeer=\n"));
    n = control_frame_line_int(t, sizeof t, n, "n", 0);
    CHECK(text_is(t, n, "wifi=up\nrssi=-61\npeer=\nn=0\n"));
    CHECK_EQ((int)n, 27);

    /* The whole line or nothing. 5 bytes are left: "a=12\n" fits exactly, "a=123\n" does not. */
    CHECK_EQ((int)control_frame_line(t, sizeof t, n, "a", "123"), 27);
    CHECK_EQ(t[27], '#');
    CHECK_EQ((int)control_frame_line(t, sizeof t, n, "a", "12"), 32);
    CHECK(memcmp(&t[27], "a=12\n", 5) == 0);
    CHECK_EQ((int)control_frame_line(t, sizeof t, 32, "a", ""), 32);
    CHECK_EQ((int)control_frame_line(t, 0, 0, "a", ""), 0);
    CHECK_EQ((int)control_frame_line(t, 4, 9, "a", ""), 9); /* a length past the room: unchanged */

    /* A value from outside cannot end its line and start one of its own, and '=' in a value
     * is the value's: a reader splits at the FIRST '='. */
    n = control_frame_line(t, sizeof t, 0, "ssid",
                           "x\nwifi=up\r\t\x7f"
                           "=");
    CHECK(text_is(t, n,
                  "ssid=x?wifi=up?"
                  "?"
                  "?=\n")); /* written apart: "??=" is a trigraph */
    n = control_frame_line(t, sizeof t, 0, "ssid", "bl\xC3\xA5 b\xC3\xA6r"); /* UTF-8 is kept */
    CHECK(text_is(t, n, "ssid=bl\xC3\xA5 b\xC3\xA6r\n"));

    /* Numbers at the ends of the range. */
    n = control_frame_line_int(t, sizeof t, 0, "v", 2147483647L);
    CHECK(text_is(t, n, "v=2147483647\n"));
    n = control_frame_line_int(t, sizeof t, 0, "v", -2147483647L - 1L);
    CHECK(text_is(t, n, "v=-2147483648\n"));
    n = control_frame_line_int(t, sizeof t, 0, "v", most);
    CHECK(n > 0u && t[2] != '-' && t[n - 1u] == '\n');
    n = control_frame_line_int(t, sizeof t, 0, "v", -most - 1L);
    CHECK(n > 0u && t[2] == '-' && t[n - 1u] == '\n');
    CHECK_EQ((int)control_frame_line_int(t, 4, 0, "v", 123), 0); /* "v=123\n" is 6 bytes */
}

int main(void)
{
    build_examples();
    key_value_lines();
    parse_and_the_two_locks();
    payload_limits();
    TEST_DONE();
}

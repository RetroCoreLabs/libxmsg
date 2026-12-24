/**************************************************************************
** CONTROL_FRAME - messages between the host PC and this firmware        **
**                                                                       **
** Ronny Hansen                                                          **
** SPDX-License-Identifier: MIT  Copyright (c) 2026 Ronny Hansen       **
***************************************************************************/
#include "libhdlc/control_frame.h"

#include "libhdlc/hdlc.h"

uint16_t control_frame_crc(const uint8_t *frame, int len)
{
    uint16_t crc = HDLC_CRC_INIT;

    for (int i = 0; i < len; i++)
    {
        crc = hdlc_crc_byte(crc, frame[i]);
    }
    return crc;
}

bool control_frame_parse(const uint8_t *frame, int len, control_frame *out)
{
    if (len < CONTROL_FRAME_OVERHEAD || frame[0] != CONTROL_FRAME_ADDRESS)
    {
        return false;
    }
    if (control_frame_crc(frame, len) != CONTROL_FRAME_RESIDUE)
    {
        return false;
    }

    out->type = frame[1];
    out->id = frame[2];
    out->flags = frame[3];
    out->payload = &frame[CONTROL_FRAME_HEADER];
    out->payload_len = len - CONTROL_FRAME_OVERHEAD;
    return true;
}

bool control_frame_is_data(const uint8_t *frame, int len)
{
    if (len < 2)
    {
        return false;
    }
    return control_frame_crc(frame, len) == HDLC_CRC_GOOD;
}

int control_frame_build(uint8_t type, uint8_t id, uint8_t flags, const uint8_t *payload,
                        int payload_len, uint8_t *out)
{
    int n = 0;
    uint16_t crc;

    if (payload_len < 0 || payload_len > CONTROL_FRAME_MAX_PAYLOAD)
    {
        return -1;
    }

    out[n++] = CONTROL_FRAME_ADDRESS;
    out[n++] = type;
    out[n++] = id;
    out[n++] = flags;
    for (int i = 0; i < payload_len; i++)
    {
        out[n++] = payload[i];
    }
    /* Stored WITHOUT inversion on purpose: that is the second lock, see the
     * header. The receiver's register then ends at CONTROL_FRAME_RESIDUE. */
    crc = control_frame_crc(out, n);
    out[n++] = (uint8_t)(crc & 0xFFu);
    out[n++] = (uint8_t)(crc >> 8u);
    return n;
}

size_t control_frame_line(char *text, size_t cap, size_t len, const char *key, const char *value)
{
    size_t key_len = 0;
    size_t value_len = 0;
    size_t n = len;

    if (value == NULL)
    {
        value = "";
    }
    while (key[key_len] != '\0')
    {
        key_len++;
    }
    while (value[value_len] != '\0')
    {
        value_len++;
    }
    /* The whole line or nothing: key, '=', value, '\n'. */
    if (len > cap || key_len + value_len + 2u > cap - len)
    {
        return len;
    }
    for (size_t i = 0; i < key_len; i++)
    {
        text[n++] = key[i];
    }
    text[n++] = '=';
    for (size_t i = 0; i < value_len; i++)
    {
        unsigned char c = (unsigned char)value[i];

        /* A control byte in a value would end the line (or hide the rest in a terminal). */
        text[n++] = (c < 0x20u || c == 0x7Fu) ? '?' : (char)c;
    }
    text[n++] = '\n';
    return n;
}

size_t control_frame_line_int(char *text, size_t cap, size_t len, const char *key, long value)
{
    char digits[24]; /* a 64-bit long: 19 digits, a sign and the end mark */
    unsigned long rest = (value < 0) ? (0ul - (unsigned long)value) : (unsigned long)value;
    size_t at = sizeof digits;

    digits[--at] = '\0';
    do
    {
        digits[--at] = (char)('0' + (int)(rest % 10ul));
        rest /= 10ul;
    } while (rest != 0ul);
    if (value < 0)
    {
        digits[--at] = '-';
    }
    return control_frame_line(text, cap, len, key, &digits[at]);
}

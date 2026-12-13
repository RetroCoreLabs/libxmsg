/*
 * xmsg_gendef.c - XMSG's generation variables from the text of (UTILITY)XMSG-SYS-DEF-L:SYMB.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include "libxmsg/kernel/xmsg_gendef.h"

#include <string.h>

void xmsg_gendef_defaults(XmsgGenVars *v)
{
    if (v == NULL)
    {
        return;
    }
    /* The values of XMSG-SYS-DEF-L.SYMB as ND shipped it (06-JUL-98). */
    v->x4tsk = 80u;
    v->x5prt = 128u;
    v->x4nam = 768u;
    v->x4mes = 256u;
    v->x4mmx = 2500u;
    v->x4bpg = 25u;
    v->from_file = 0u;
}

typedef struct Var
{
    const char *name;
    size_t offset;
    uint16_t bit;
} Var;

static const Var k_vars[] = {
    {"X4TSK", offsetof(XmsgGenVars, x4tsk), XMSG_GEN_X4TSK},
    {"X5PRT", offsetof(XmsgGenVars, x5prt), XMSG_GEN_X5PRT},
    {"X4NAM", offsetof(XmsgGenVars, x4nam), XMSG_GEN_X4NAM},
    {"X4MES", offsetof(XmsgGenVars, x4mes), XMSG_GEN_X4MES},
    {"X4MMX", offsetof(XmsgGenVars, x4mmx), XMSG_GEN_X4MMX},
    {"X4BPG", offsetof(XmsgGenVars, x4bpg), XMSG_GEN_X4BPG},
};

/* One line, parity stripped: "NAME, text:value". Returns 1 taken, 0 not a known variable, -1 bad. */
static int take_line(XmsgGenVars *v, const char *line, size_t n)
{
    size_t i;
    size_t k;
    size_t colon = n;
    uint32_t value = 0;
    size_t digits = 0;

    if (n < 6u || line[5] != ',')
    {
        return 0;
    }
    for (k = 0; k < sizeof k_vars / sizeof k_vars[0]; k++)
    {
        if (memcmp(line, k_vars[k].name, 5) == 0)
        {
            break;
        }
    }
    if (k == sizeof k_vars / sizeof k_vars[0])
    {
        return 0;
    }
    for (i = 0; i < n; i++)
    {
        if (line[i] == ':')
        {
            colon = i;
        }
    }
    if (colon == n)
    {
        return -1;
    }
    for (i = colon + 1u; i < n; i++)
    {
        char c = line[i];
        if (c == ' ')
        {
            continue;
        }
        if (c < '0' || c > '9')
        {
            return -1;
        }
        value = value * 10u + (uint32_t)(c - '0');
        digits++;
        if (value > 65535u)
        {
            return -1;
        }
    }
    if (digits == 0u || value == 0u)
    {
        return -1;
    }
    *(uint16_t *)((char *)v + k_vars[k].offset) = (uint16_t)value;
    v->from_file = (uint16_t)(v->from_file | k_vars[k].bit);
    return 1;
}

int xmsg_gendef_parse(XmsgGenVars *v, const char *text, size_t len, int *bad_line)
{
    char line[160];
    size_t n = 0;
    size_t i;
    int lineno = 1;

    if (v == NULL || (text == NULL && len > 0u))
    {
        return -1;
    }
    xmsg_gendef_defaults(v);
    for (i = 0; i <= len; i++)
    {
        char c = i < len ? (char)(text[i] & 0177) : '\n';
        if (c == '\r' || c == '\n')
        {
            if (n > 0u && take_line(v, line, n) < 0)
            {
                if (bad_line != NULL)
                {
                    *bad_line = lineno;
                }
                return -1;
            }
            n = 0;
            if (c == '\n' || (i + 1u < len && (text[i + 1u] & 0177) != '\n'))
            {
                lineno++;
            }
            continue;
        }
        if (c == '\0')
        {
            continue;
        }
        if (n < sizeof line)
        {
            line[n++] = c;
        }
    }
    return 0;
}

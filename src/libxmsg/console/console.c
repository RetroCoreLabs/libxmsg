/*
 * console.c - the bridge's login and command line, the same for every way a user arrives.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * The steps and texts are the ones of examples/host_tad_telnet/host_tad_telnet.c (prompt and
 * direct mode, as Ronny tested them) and XMSGGW telnet_task.cpp (the SINTRAN caller, the
 * re-store at the configured PBKDF2 count, the echo rules in a session, the < > text). Where the
 * two differed, the choice is named at the place.
 */
#include "libxmsg/console/console.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "libxmsg/log/xmsg_log.h"
#include "libxmsg/xmsg_errors.h"
#include "libxmsg/xmsg_time.h"

#define BS     0x08u
#define DEL    0x7Fu
#define CTRL_A 0x01u
#define CR     0x0Du

/* ------------------------------------------------------------------------------------------ */
/* Output                                                                                     */
/* ------------------------------------------------------------------------------------------ */

static bool plain_number(const char *text, uint16_t *number);

/* Copy a string, cut to fit. Returns false when it was cut. */
static bool copy_text(char *out, size_t cap, const char *src)
{
    size_t n = strlen(src);
    bool whole = n < cap;
    if (cap == 0u)
    {
        return false;
    }
    if (!whole)
    {
        n = cap - 1u;
    }
    memcpy(out, src, n);
    out[n] = '\0';
    return whole;
}

static bool line_is(const ConsoleSession *s, uint32_t cap)
{
    return (s->line.caps & cap) != 0u;
}

uint8_t console_7bit(uint8_t b)
{
    switch (b)
    {
    case '[':
        /* fall through */
    case '{':
        return (uint8_t)'<';
    case ']':
        /* fall through */
    case '}':
        return (uint8_t)'>';
    case '|':
        return (uint8_t)'!';
    case '\\':
        return (uint8_t)'/';
    default:
        return b;
    }
}

/* Bytes to the user as they are (echo, onward host text). */
static void out_raw(ConsoleSession *s, const uint8_t *b, size_t n)
{
    if (n == 0u || s->line.write == NULL)
    {
        return;
    }
    (void)s->line.write(s->line.ctx, b, n); /* fewer taken: dropped (see ConsoleLine.write) */
    s->dirty = true;
}

/* The core's own text: through the 7-bit rule when the line asks for it. */
static void say(ConsoleSession *s, const char *text)
{
    size_t n = strlen(text);
    if (!line_is(s, CONSOLE_LINE_7BIT))
    {
        out_raw(s, (const uint8_t *)text, n);
        return;
    }
    while (n > 0u)
    {
        uint8_t chunk[64];
        size_t k = (n < sizeof chunk) ? n : sizeof chunk;
        for (size_t i = 0; i < k; i++)
        {
            chunk[i] = console_7bit((uint8_t)text[i]);
        }
        out_raw(s, chunk, k);
        text += k;
        n -= k;
    }
}

static void sayf(ConsoleSession *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

static void sayf(ConsoleSession *s, const char *fmt, ...)
{
    char text[256];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (n > 0)
    {
        say(s, text); /* a cut line is still zero-terminated */
    }
}

/* End of a burst: tell the line, once, when something was written. */
static void flush(ConsoleSession *s)
{
    if (s->dirty && s->phase != CONSOLE_PH_FREE && s->phase != CONSOLE_PH_DRAIN)
    {
        s->dirty = false;
        if (s->line.flush != NULL)
        {
            s->line.flush(s->line.ctx);
        }
    }
}

/* Whether typed keys are shown. A line whose far side echoes is told (only on a change); the
 * line editor then never echoes. Elsewhere the line editor echoes. */
static void set_echo(ConsoleSession *s, bool on)
{
    if (line_is(s, CONSOLE_LINE_OWN_ECHO))
    {
        s->edit.echo = false;
        if (!s->far_echo_known || s->far_echo != on)
        {
            s->far_echo_known = true;
            s->far_echo = on;
            if (s->line.echo != NULL)
            {
                s->line.echo(s->line.ctx, on);
            }
        }
        return;
    }
    s->edit.echo = on;
}

/* ------------------------------------------------------------------------------------------ */
/* Session life                                                                               */
/* ------------------------------------------------------------------------------------------ */

static void wipe(ConsoleSession *s)
{
    ConsoleHost *h = s->host;
    int place = s->place;
    auth_wipe(s, sizeof *s);
    s->host = h;
    s->place = place;
    s->phase = CONSOLE_PH_FREE;
}

/* Stop a running LIST or NAMES walk, or a pending application command, of a user who went
 * away. */
static void walk_cancel(ConsoleSession *s)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    if (s->listing && s->listing_names && sv->names_cancel != NULL)
    {
        sv->names_cancel(sv->ctx, s->place);
    }
    else if (s->listing && !s->listing_names && sv->list_cancel != NULL)
    {
        sv->list_cancel(sv->ctx, s->place);
    }
    s->listing = false;
    s->listing_names = false;
    if (s->app_pending && sv->command_cancel != NULL)
    {
        sv->command_cancel(sv->ctx, s->place);
    }
    s->app_pending = false;
}

/* The core ends the line. The session is free at once: a close never comes with an onward
 * session still open (EXIT is typed at the prompt; direct mode closes after the end). */
static void close_line(ConsoleSession *s, ConsoleClose why)
{
    ConsoleLine line = s->line;
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: closing the line (%d)", s->place,
             (int)why);
    walk_cancel(s);
    if (s->dirty && line.flush != NULL)
    {
        line.flush(line.ctx);
    }
    wipe(s);
    if (line.close != NULL)
    {
        line.close(line.ctx, why);
    }
}

static void show_prompt(ConsoleSession *s)
{
    const char *p;
    switch (s->phase)
    {
    case CONSOLE_PH_LOGIN:
        p = auth_login_prompt(&s->login);
        if (p != NULL)
        {
            set_echo(s, auth_login_echo(&s->login));
            say(s, p);
        }
        break;
    case CONSOLE_PH_PASSWD:
        set_echo(s, false);
        p = auth_login_prompt(&s->login);
        if (p != NULL)
        {
            say(s, p);
        }
        break;
    case CONSOLE_PH_SETPW:
        set_echo(s, false);
        sayf(s, "%s for %s: ", s->setpw_again ? "again" : "new password", s->setpw.name);
        break;
    case CONSOLE_PH_PROMPT:
        set_echo(s, true);
        if (s->line.prompt != NULL)
        {
            say(s, s->line.prompt);
        }
        else
        {
            say(s, (s->host->cfg.prompt != NULL) ? s->host->cfg.prompt : "> ");
        }
        break;
    default:
        break;
    }
}

static void to_prompt(ConsoleSession *s)
{
    s->phase = CONSOLE_PH_PROMPT;
    s->onward = CONSOLE_ONWARD_NONE;
    s->typed_len = 0;
    s->hangup_sent = false;
    term_line_init(&s->edit, true);
    show_prompt(s);
}

const char *console_tad_user_name(const ConsoleConfig *cfg, const char *user, char *out, size_t cap)
{
    size_t n;
    if (cfg == NULL || out == NULL || cap == 0u)
    {
        return NULL;
    }
    if (cfg->tad_user_suffix == NULL || user == NULL || user[0] == '\0')
    {
        if (cfg->tad_user == NULL)
        {
            return NULL;
        }
        (void)copy_text(out, cap, cfg->tad_user);
        return out;
    }
    n = strlen(user);
    if (n + 1u + strlen(cfg->tad_user_suffix) <= CONSOLE_TAD_USER_MAX &&
        n + 1u + strlen(cfg->tad_user_suffix) < cap)
    {
        size_t k = strlen(cfg->tad_user_suffix);
        memcpy(out, user, n);
        out[n] = '@';
        memcpy(&out[n + 1u], cfg->tad_user_suffix, k + 1u); /* with its zero */
        return out;
    }
    if (n > CONSOLE_TAD_USER_MAX)
    {
        n = CONSOLE_TAD_USER_MAX; /* the name alone, cut to what TAD carries */
    }
    if (n >= cap)
    {
        n = cap - 1u;
    }
    memcpy(out, user, n);
    out[n] = '\0';
    return out;
}

/* Start the onward session. Returns false when it could not start (said to the user). */
/* A system named by the user (CONNECT, NAMES): a plain decimal number is used as it is, any
 * other text goes through services.resolve. Our own system is refused with `own_text`: there is
 * no host behind it to ask (CONNECT to ourselves hung, seen live on XMSGGW 2026-11-10). Our
 * number comes from services.link_info; without that callback the check cannot be made. */
static bool system_number(ConsoleSession *s, const char *system, const char *own_text,
                          uint16_t *number)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    TermLinkInfo li;
    if (!plain_number(system, number) && sv->resolve(sv->ctx, system, number) != 0)
    {
        sayf(s, "unknown system %s\r\n", system);
        return false;
    }
    if (sv->link_info != NULL)
    {
        memset(&li, 0, sizeof li);
        li.peer_node_learned = -1;
        sv->link_info(sv->ctx, &li);
        if (li.own_system != 0u && *number == li.own_system)
        {
            sayf(s, "%s is this gateway; %s\r\n", system, own_text);
            return false;
        }
    }
    return true;
}

static bool onward_start(ConsoleSession *s, const char *system, uint32_t now_ms)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    char name[CONSOLE_TAD_USER_MAX + 1u];
    const char *tad_user =
        console_tad_user_name(&s->host->cfg, s->logged_in ? s->user : NULL, name, sizeof name);
    uint16_t number = 0;
    int rc;
    if (!system_number(s, system, "you cannot connect to the gateway you are on", &number))
    {
        return false;
    }
    if (!copy_text(s->system, sizeof s->system, system))
    {
        say(s, "that system name is too long\r\n");
        return false;
    }
    s->phase = CONSOLE_PH_SESSION;
    s->onward = CONSOLE_ONWARD_OPENING;
    s->onward_echo = true;
    s->typed_len = 0;
    s->session_after_cr = false;
    s->hangup_sent = false;
    term_keyseq_init(&s->keys, line_is(s, CONSOLE_LINE_ESCAPE_MSG) ? 0u : s->host->cfg.escape_ms,
                     s->host->cfg.keyseq_ms);
    (void)now_ms;
    rc = sv->onward_open(sv->ctx, s->place, s->system, number, tad_user);
    if (rc != 0)
    {
        sayf(s, "no free session on the node (%d)\r\n", rc);
        s->onward = CONSOLE_ONWARD_NONE;
        return false;
    }
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d (%s): connect %s (system %u)", s->place,
             s->logged_in ? s->user : "direct", s->system, (unsigned)number);
    sayf(s, "connecting to %s...\r\n", s->system);
    return true;
}

static void start_login(ConsoleSession *s)
{
    const ConsoleConfig *c = &s->host->cfg;
    s->phase = CONSOLE_PH_LOGIN;
    term_line_init(&s->edit, true);
    if (auth_login_init(&s->login, &c->store, (c->rng.fill != NULL) ? &c->rng : NULL,
                        c->login_tries, c->login_delay_ms) != 0)
    {
        say(s, "\r\nThe user list cannot be read. Try again later.\r\n");
        close_line(s, CONSOLE_CLOSE_NO_USERS);
        return;
    }
    if (c->banner != NULL)
    {
        say(s, c->banner);
    }
    show_prompt(s);
}

/* "kind peer" for WHO, each part cut so the whole always fits: the kind to 8 characters, the
 * peer to what is left. A cut is visible only as a shorter peer text, never a lost kind. */
static void remote_text(char *out, size_t cap, const char *kind, const char *peer)
{
    size_t k = strlen(kind);
    size_t p = strlen(peer);
    if (k > 8u)
    {
        k = 8u;
    }
    if (k + 2u > cap)
    {
        out[0] = '\0';
        return;
    }
    memcpy(out, kind, k);
    out[k] = ' ';
    if (p > cap - k - 2u)
    {
        p = cap - k - 2u;
    }
    memcpy(&out[k + 1u], peer, p);
    out[k + 1u + p] = '\0';
}

/* A CONNECT argument that is a plain decimal system number, 1..65535: used as it is. Ronny's
 * rule: "a system number or an alias, never a number read out of a name" - so "102" is a
 * number, "D102" is a name and goes through resolve. */
static bool plain_number(const char *text, uint16_t *number)
{
    uint32_t v = 0;
    if (text[0] == '\0')
    {
        return false;
    }
    for (const char *c = text; *c != '\0'; c++)
    {
        if (*c < '0' || *c > '9')
        {
            return false;
        }
        v = (v * 10u) + (uint32_t)(*c - '0');
        if (v > 65535u)
        {
            return false;
        }
    }
    *number = (uint16_t)v;
    return v != 0u;
}

static void start(ConsoleSession *s, const ConsoleLine *line, uint32_t now_ms)
{
    char peer[CONSOLE_REMOTE_MAX + 1u];
    wipe(s);
    s->line = *line;
    s->connected_ms = now_ms;
    s->onward_echo = true;
    peer[0] = '\0';
    if (line->describe != NULL)
    {
        line->describe(line->ctx, peer, sizeof peer);
    }
    remote_text(s->remote, sizeof s->remote, (line->kind != NULL) ? line->kind : "line",
                (peer[0] != '\0') ? peer : "?");
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: on from %s", s->place, s->remote);
    if (s->host->cfg.mode == CONSOLE_MODE_DIRECT)
    {
        if (!onward_start(s, (s->host->cfg.direct_system != NULL) ? s->host->cfg.direct_system : "",
                          now_ms))
        {
            close_line(s, CONSOLE_CLOSE_SESSION_ENDED);
        }
        return;
    }
    if (line_is(s, CONSOLE_LINE_TRUSTED_ADMIN))
    {
        (void)copy_text(s->user, sizeof s->user, AUTH_DEFAULT_ADMIN);
        s->level = AUTH_LEVEL_ADMIN;
        s->logged_in = true;
        if (s->line.logged_in != NULL)
        {
            s->line.logged_in(s->line.ctx, s->user);
        }
        to_prompt(s);
        return;
    }
    start_login(s);
}

/* ------------------------------------------------------------------------------------------ */
/* Host                                                                                       */
/* ------------------------------------------------------------------------------------------ */

/* The core's command rows; they are at the end of the commands, below. */
static const CliTable CORE_TABLE;

void console_config_default(ConsoleConfig *cfg)
{
    if (cfg == NULL)
    {
        return;
    }
    memset(cfg, 0, sizeof *cfg);
    cfg->mode = CONSOLE_MODE_PROMPT;
    cfg->prompt = "TAD> ";
    cfg->iterations = AUTH_DEFAULT_ITERATIONS;
    cfg->escape_ms = TERM_KEYSEQ_ESC_MS;
    cfg->keyseq_ms = TERM_KEYSEQ_SEQ_MS;
    cfg->login_tries = AUTH_LOGIN_TRIES;
    cfg->login_delay_ms = AUTH_LOGIN_DELAY_MS;
}

int console_host_init(ConsoleHost *h, const ConsoleConfig *cfg, ConsoleSession *sessions,
                      size_t count)
{
    if (h == NULL || cfg == NULL || sessions == NULL || count == 0u ||
        cfg->services.resolve == NULL || cfg->services.onward_open == NULL ||
        cfg->services.onward_write == NULL || cfg->services.onward_hangup == NULL ||
        (cfg->mode == CONSOLE_MODE_PROMPT && cfg->store.lookup == NULL) || cfg->iterations == 0u)
    {
        return -1;
    }
    memset(h, 0, sizeof *h);
    h->cfg = *cfg;
    h->sessions = sessions;
    h->count = count;
    for (size_t i = 0; i < count; i++)
    {
        memset(&sessions[i], 0, sizeof sessions[i]);
        sessions[i].host = h;
        sessions[i].place = (int)i;
    }
    cli_set_init(&h->commands, (cfg->help_title != NULL) ? cfg->help_title : "Console",
                 cfg->help_footer, cfg->local_name);
    cli_set_add(&h->commands, &h->core_node, &CORE_TABLE);
    return 0;
}

void console_host_add_commands(ConsoleHost *h, CliNode *node, const CliTable *table)
{
    if (h != NULL)
    {
        cli_set_add(&h->commands, node, table);
    }
}

bool console_session_full_view(const ConsoleSession *s)
{
    return s != NULL && s->full_view;
}

ConsoleSession *console_host_open_at(ConsoleHost *h, int place, const ConsoleLine *line,
                                     uint32_t now_ms)
{
    ConsoleSession *s;
    if (h == NULL || line == NULL || place < 0 || (size_t)place >= h->count)
    {
        return NULL;
    }
    s = &h->sessions[place];
    if (s->phase != CONSOLE_PH_FREE)
    {
        return NULL;
    }
    start(s, line, now_ms);
    if (s->phase == CONSOLE_PH_FREE)
    {
        return NULL; /* closed at once (no user list, or direct and no session) */
    }
    flush(s);
    return s;
}

ConsoleSession *console_host_open(ConsoleHost *h, const ConsoleLine *line, uint32_t now_ms)
{
    if (h == NULL)
    {
        return NULL;
    }
    for (size_t i = 0; i < h->count; i++)
    {
        if (h->sessions[i].phase == CONSOLE_PH_FREE)
        {
            return console_host_open_at(h, (int)i, line, now_ms);
        }
    }
    return NULL;
}

ConsoleSession *console_host_session(ConsoleHost *h, int place)
{
    if (h == NULL || place < 0 || (size_t)place >= h->count)
    {
        return NULL;
    }
    return &h->sessions[place];
}

bool console_host_place_is_free(const ConsoleHost *h, int place)
{
    if (h == NULL || place < 0 || (size_t)place >= h->count)
    {
        return false;
    }
    return h->sessions[place].phase == CONSOLE_PH_FREE;
}

void console_host_counts(const ConsoleHost *h, uint16_t *in_use, uint16_t *total)
{
    uint16_t n = 0;
    if (h == NULL || in_use == NULL || total == NULL)
    {
        return;
    }
    for (size_t i = 0; i < h->count; i++)
    {
        if (h->sessions[i].phase != CONSOLE_PH_FREE)
        {
            n++;
        }
    }
    *in_use = n;
    *total = (uint16_t)h->count;
}

static void session_keys(ConsoleSession *s, const TermKeyOut *ko);

/* Drop the first `n` typed bytes (taken by the onward session). */
static void typed_drop(ConsoleSession *s, size_t n)
{
    memmove(s->typed, s->typed + n, s->typed_len - n);
    memmove(s->typed_key, s->typed_key + n, s->typed_len - n);
    s->typed_len -= n;
}

/* Offer the typed bytes to the onward session; keep what it does not take. Each call offers
 * plain bytes up to the next function key, or one function key alone; the onward session may
 * take fewer (the host's break setting, tad_asker.h). */
static void typed_flush(ConsoleSession *s)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    while (s->typed_len != 0u && s->onward == CONSOLE_ONWARD_RUNNING)
    {
        size_t chunk = s->typed_key[0];
        bool key = (chunk != 0u);
        int took;
        if (!key)
        {
            chunk = 1;
            while (chunk < s->typed_len && s->typed_key[chunk] == 0u)
            {
                chunk++;
            }
        }
        took = sv->onward_write(sv->ctx, s->place, s->typed, chunk);
        if (took <= 0)
        {
            return;
        }
        if ((size_t)took > chunk)
        {
            took = (int)chunk;
        }
        if (key && (size_t)took != chunk)
        {
            /* Normal under the host's break setting (tad_asker.h): the rest of the key stays
             * marked as one key and goes in later calls. */
            s->typed_key[took] = (uint8_t)(chunk - (size_t)took);
        }
        typed_drop(s, (size_t)took);
        if ((size_t)took != chunk)
        {
            return; /* it takes no more now */
        }
    }
}

static void onward_escape(ConsoleSession *s)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    if (s->onward == CONSOLE_ONWARD_OPENING || s->onward == CONSOLE_ONWARD_RUNNING)
    {
        if (sv->onward_escape != NULL)
        {
            sv->onward_escape(sv->ctx, s->place);
        }
    }
}

void console_host_poll(ConsoleHost *h, uint32_t now_ms)
{
    if (h == NULL)
    {
        return;
    }
    for (size_t i = 0; i < h->count; i++)
    {
        ConsoleSession *s = &h->sessions[i];
        if (s->phase == CONSOLE_PH_LOGIN && auth_login_tick(&s->login, now_ms))
        {
            show_prompt(s);
        }
        if (s->phase == CONSOLE_PH_SESSION)
        {
            TermKeyOut ko;
            if (term_keyseq_poll(&s->keys, now_ms, &ko))
            {
                session_keys(s, &ko); /* a lone ESC: the escape key; or an unfinished key */
            }
            typed_flush(s);
        }
        flush(s);
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Commands                                                                                   */
/* ------------------------------------------------------------------------------------------ */

/* Who asks, for the command engine (cli/cli.h): the session's level, whether its line is the
 * local console (a line trusted as admin without a login is the cable on the machine itself),
 * and its view. The engine's text comes back through say(), so the 7-bit rule holds for it. */
static void call_print(void *ctx, const char *text)
{
    say((ConsoleSession *)ctx, text);
}

static CliCall session_call(ConsoleSession *s)
{
    CliCall call;
    call.set = &s->host->commands;
    call.ctx = s;
    call.print = call_print;
    call.rights = (uint8_t)(((s->level == AUTH_LEVEL_ADMIN) ? CLI_CALL_ADMIN : 0u) |
                            (line_is(s, CONSOLE_LINE_TRUSTED_ADMIN) ? CLI_CALL_LOCAL : 0u) |
                            (s->full_view ? CLI_CALL_FULL : 0u));
    call.failed = NULL; /* a person reads the answer; no program waits for the outcome */
    return call;
}

/* Whether `name` starts with the first `n` bytes of `prefix`, letters compared without case. */
static bool starts_with(const char *name, const char *prefix, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        char a = name[i];
        char b = prefix[i];
        if (a == '\0')
        {
            return false;
        }
        if (a >= 'a' && a <= 'z')
        {
            a = (char)(a - 'a' + 'A');
        }
        if (b >= 'a' && b <= 'z')
        {
            b = (char)(b - 'a' + 'A');
        }
        if (a != b)
        {
            return false;
        }
    }
    return true;
}

/* TAB at the prompt: complete the command word. A unique match is finished and followed by a
 * space; several are completed as far as they agree; when nothing can be added, the matches
 * are listed and the line is drawn again. Only the first word is completed. Not on a line
 * whose far side echoes (CONSOLE_LINE_OWN_ECHO, a SINTRAN caller): the far side has already
 * moved its cursor for the TAB, so our text would land in the wrong place. */
static void complete_word(ConsoleSession *s)
{
    const char *text = s->edit.text;
    size_t lead = 0;
    size_t n;
    CliCall call = session_call(s);
    CliIter it = {0};
    const CliCommand *c;
    const CliCommand *first = NULL;
    size_t common = 0;
    int matches = 0;
    bool lower = false;
    char add[TERM_LINE_MAX + 1u];
    size_t added;

    while (text[lead] == ' ')
    {
        lead++;
    }
    if (strchr(text + lead, ' ') != NULL)
    {
        return; /* past the command word */
    }
    n = strlen(text + lead);
    while ((c = cli_iter_next(&call, &it)) != NULL)
    {
        if (!starts_with(c->name, text + lead, n))
        {
            continue;
        }
        if (first == NULL)
        {
            first = c;
            common = strlen(c->name);
        }
        else
        {
            size_t k = n;
            while (k < common && starts_with(c->name, first->name, k + 1u))
            {
                k++;
            }
            common = k;
        }
        matches++;
    }
    if (matches == 0)
    {
        return;
    }
    for (size_t i = 0; i < n; i++)
    {
        if (text[lead + i] >= 'a' && text[lead + i] <= 'z')
        {
            lower = true; /* typed in lower case: complete in lower case */
        }
    }
    added = 0;
    for (size_t i = n; i < common && added < TERM_LINE_MAX; i++)
    {
        char ch = first->name[i];
        add[added++] = (lower && ch >= 'A' && ch <= 'Z') ? (char)(ch - 'A' + 'a') : ch;
    }
    if (matches == 1 && added < TERM_LINE_MAX)
    {
        add[added++] = ' ';
    }
    add[added] = '\0';
    if (added > 0)
    {
        added = term_line_append(&s->edit, add);
        out_raw(s, (const uint8_t *)add, added);
        return;
    }
    if (matches == 1)
    {
        return;
    }
    say(s, "\r\n");
    memset(&it, 0, sizeof it);
    while ((c = cli_iter_next(&call, &it)) != NULL)
    {
        if (starts_with(c->name, text + lead, n))
        {
            sayf(s, "%s  ", c->name);
        }
    }
    say(s, "\r\n");
    show_prompt(s);
    out_raw(s, (const uint8_t *)s->edit.text, s->edit.len);
}

static void cmd_who(ConsoleSession *self, uint32_t now_ms)
{
    const ConsoleHost *h = self->host;
    char buf[256];
    int head;
    head = term_report_who(NULL, 0, buf, sizeof buf); /* the heading alone */
    if (head <= 0)
    {
        return;
    }
    say(self, buf);
    for (size_t i = 0; i < h->count; i++)
    {
        const ConsoleSession *c = &h->sessions[i];
        TermWhoEntry e;
        if (c->phase == CONSOLE_PH_FREE || c->phase == CONSOLE_PH_DRAIN)
        {
            continue;
        }
        e.terminal = c->place + 1;
        e.user =
            (h->cfg.mode == CONSOLE_MODE_DIRECT) ? "(direct)" : (c->logged_in ? c->user : NULL);
        e.remote = c->remote;
        e.connected_s = xmsg_elapsed_ms(now_ms, c->connected_ms) / 1000u;
        e.system = (c->phase == CONSOLE_PH_SESSION) ? c->system : NULL;
        e.session_state = console_onward_name(c->onward);
        e.is_self = (c == self);
        if (term_report_who(&e, 1, buf, sizeof buf) > head)
        {
            say(self, buf + head); /* the entry's line, without the heading again */
        }
    }
    if (h->cfg.services.who_more != NULL)
    {
        char more[1024];
        if (h->cfg.services.who_more(h->cfg.services.ctx, more, sizeof more) > 0)
        {
            more[sizeof more - 1u] = '\0';
            say(self, more);
        }
    }
}

static void cmd_info(ConsoleSession *s)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    TermLinkInfo li;
    char buf[1024];
    if (sv->link_info == NULL)
    {
        say(s, "INFO: the link facts are not available here\r\n");
    }
    else
    {
        memset(&li, 0, sizeof li);
        li.peer_node_learned = -1;
        sv->link_info(sv->ctx, &li);
        if (term_report_info(&li, buf, sizeof buf) > 0)
        {
            say(s, buf);
        }
    }
    if (sv->info_more != NULL && sv->info_more(sv->ctx, buf, sizeof buf) > 0)
    {
        buf[sizeof buf - 1u] = '\0';
        say(s, buf);
    }
}

/* Say why a LIST or NAMES walk could not start. Returns true when it did start (rc 0). */
static bool walk_started(ConsoleSession *s, const char *what, int rc)
{
    if (rc == XMSG_ESTATE)
    {
        sayf(s, "%s: the link to the host is not ready\r\n", what);
        return false;
    }
    if (rc == XMSG_ENOSPC)
    {
        sayf(s, "%s: every session slot is in use; try again later\r\n", what);
        return false;
    }
    if (rc == XMSG_EAGAIN)
    {
        sayf(s, "%s: another user's %s is running; try again\r\n", what, what);
        return false;
    }
    if (rc != 0)
    {
        sayf(s, "%s: cannot start (%d)\r\n", what, rc);
        return false;
    }
    return true;
}

/* Returns true when the prompt comes back from console_list_done(). */
static bool cmd_list(ConsoleSession *s)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    TermLinkInfo li;
    if (sv->list_start == NULL)
    {
        say(s, "LIST: not available here\r\n");
        return false;
    }
    if (!walk_started(s, "LIST", sv->list_start(sv->ctx, s->place)))
    {
        return false;
    }
    s->listing = true;
    s->listing_names = false;
    memset(&li, 0, sizeof li);
    if (sv->link_info != NULL)
    {
        sv->link_info(sv->ctx, &li);
    }
    sayf(s,
         "Routing table of node %u:\r\n"
         "  system  how                   detail  hops  WANs\r\n",
         (unsigned)li.peer_node_cfg);
    return true;
}

/* Walk the user list; `name` set: also find it. Returns the user count, or -1 without a list.
 * `admins_other` receives the admins whose name is not `name`. */
static int users_scan(ConsoleSession *s, const char *name, bool *found, int *admins_other)
{
    const ConsoleUsers *u = &s->host->cfg.users;
    AuthUser rec;
    int n = 0;
    *found = false;
    *admins_other = 0;
    if (u->get == NULL)
    {
        return -1;
    }
    while (u->get(u->ctx, (size_t)n, &rec) == 0)
    {
        bool same = name != NULL && strcmp(rec.name, name) == 0;
        if (same)
        {
            *found = true;
        }
        else if (rec.level == AUTH_LEVEL_ADMIN)
        {
            (*admins_other)++;
        }
        n++;
    }
    auth_wipe(&rec, sizeof rec);
    return n;
}

static void cmd_users(ConsoleSession *s)
{
    const ConsoleUsers *u = &s->host->cfg.users;
    AuthUser rec;
    if (u->get == NULL)
    {
        say(s, "USERS: not available here\r\n");
        return;
    }
    for (size_t i = 0; u->get(u->ctx, i, &rec) == 0; i++)
    {
        sayf(s, "%-32s %-5s%s\r\n", rec.name, (rec.level == AUTH_LEVEL_ADMIN) ? "admin" : "user",
             rec.must_change ? "  must change password" : "");
    }
    auth_wipe(&rec, sizeof rec);
}

static void cmd_deluser(ConsoleSession *s, const char *name)
{
    const ConsoleUsers *u = &s->host->cfg.users;
    AuthUser rec;
    bool found;
    int admins_other;
    bool is_admin;
    if (u->get == NULL || u->remove == NULL)
    {
        say(s, "DELUSER: not available here\r\n");
        return;
    }
    (void)users_scan(s, name, &found, &admins_other);
    if (!found)
    {
        sayf(s, "no user %s\r\n", name);
        return;
    }
    is_admin = s->host->cfg.store.lookup(s->host->cfg.store.ctx, name, &rec) == 0 &&
               rec.level == AUTH_LEVEL_ADMIN;
    auth_wipe(&rec, sizeof rec);
    if (is_admin && admins_other == 0)
    {
        sayf(s, "%s is the last admin and cannot be deleted\r\n", name);
        return;
    }
    if (u->remove(u->ctx, name) != 0)
    {
        say(s, "cannot write the user list\r\n");
        return;
    }
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d (%s): deleted user %s", s->place, s->user,
             name);
    sayf(s, "user %s deleted\r\n", name);
}

/* ADDUSER and RESETPW: check the name, then ask the password twice (SETPW). */
static void cmd_setpw_begin(ConsoleSession *s, const char *name, bool add, AuthLevel level)
{
    const AuthUserStore *st = &s->host->cfg.store;
    AuthUser found;
    bool exists;
    if (st->save == NULL || s->host->cfg.rng.fill == NULL)
    {
        say(s, "no password can be set here\r\n");
        return;
    }
    if (!auth_name_is_valid(name))
    {
        sayf(s, "a user name is 1 to %u characters, no blank and no ':'\r\n",
             (unsigned)AUTH_NAME_MAX);
        return;
    }
    exists = st->lookup(st->ctx, name, &found) == 0;
    auth_wipe(&found, sizeof found);
    if (add && exists)
    {
        sayf(s, "user %s exists; RESETPW sets a new password\r\n", name);
        return;
    }
    if (!add && !exists)
    {
        sayf(s, "no user %s\r\n", name);
        return;
    }
    memset(&s->setpw, 0, sizeof s->setpw);
    (void)copy_text(s->setpw.name, sizeof s->setpw.name, name);
    s->setpw.level = level;
    s->setpw_add = add;
    s->setpw_again = false;
    s->phase = CONSOLE_PH_SETPW;
}

/* The first entry in SETPW: make the record (hash only). Returns 0 or -1 (said). */
static int setpw_first(ConsoleSession *s, const char *text)
{
    const ConsoleConfig *c = &s->host->cfg;
    AuthUser u;
    int rc;
    if (text[0] == '\0')
    {
        say(s, "an empty password is not allowed\r\n");
        return -1;
    }
    if (s->setpw_add)
    {
        AuthLevel level = s->setpw.level;
        rc = auth_user_make(&u, s->setpw.name, text, c->iterations, &c->rng);
        u.level = level;
        u.must_change = true; /* the admin knows it; the user picks their own */
    }
    else
    {
        rc = (c->store.lookup(c->store.ctx, s->setpw.name, &u) == 0)
                 ? auth_user_reset_password(&u, text, &c->rng)
                 : -1;
    }
    if (rc != 0)
    {
        say(s, "could not set the password\r\n");
        auth_wipe(&u, sizeof u);
        return -1;
    }
    s->setpw = u;
    auth_wipe(&u, sizeof u);
    s->setpw_again = true;
    return 0;
}

/* A line typed in SETPW. The caller wipes the line. */
static void setpw_line(ConsoleSession *s, const char *text)
{
    const AuthUserStore *st = &s->host->cfg.store;
    if (!s->setpw_again)
    {
        if (setpw_first(s, text) != 0)
        {
            auth_wipe(&s->setpw, sizeof s->setpw);
            s->phase = CONSOLE_PH_PROMPT;
        }
        return;
    }
    if (!auth_user_check(&s->setpw, text))
    {
        say(s, "the two passwords differ; nothing changed\r\n");
    }
    else if (st->save(st->ctx, &s->setpw) != 0)
    {
        say(s, "cannot write the user list\r\n");
    }
    else
    {
        XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d (%s): set the password of %s", s->place,
                 s->user, s->setpw.name);
        sayf(s, "password of %s set; it must be changed at the next login\r\n", s->setpw.name);
    }
    auth_wipe(&s->setpw, sizeof s->setpw);
    s->phase = CONSOLE_PH_PROMPT;
}

/* A line typed in PASSWD (the user's own change, through the login dialogue). */
static void passwd_line(ConsoleSession *s, const char *text, uint32_t now_ms)
{
    AuthLoginState st = auth_login_line(&s->login, text, now_ms);
    AuthLoginNote note = auth_login_take_note(&s->login);
    if (note != AUTH_NOTE_NONE)
    {
        sayf(s, "%s\r\n", auth_login_note_text(note));
    }
    if (note == AUTH_NOTE_CHANGED)
    {
        XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d (%s): changed the password", s->place,
                 s->user);
    }
    if (st == AUTH_LOGIN_DONE)
    {
        s->phase = CONSOLE_PH_PROMPT;
    }
}

static void cmd_password(ConsoleSession *s)
{
    if (s->login.state == AUTH_LOGIN_DONE && auth_login_change_begin(&s->login) == 0)
    {
        s->phase = CONSOLE_PH_PASSWD;
        return;
    }
    if (s->login.state != AUTH_LOGIN_DONE)
    {
        say(s, "PASSWORD: this line did not log in with a password\r\n");
        return;
    }
    sayf(s, "%s\r\n", auth_login_note_text(auth_login_take_note(&s->login)));
}

/* Returns true when the prompt comes back from console_names_done(). */
static bool cmd_names(ConsoleSession *s, const char *system)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    TermLinkInfo li;
    uint16_t number = 0;
    if (sv->names_start == NULL)
    {
        say(s, "NAMES: not available here\r\n");
        return false;
    }
    if (system[0] != '\0' && !system_number(s, system, "it has no host of its own to ask", &number))
    {
        return false;
    }
    if (!walk_started(s, "NAMES", sv->names_start(sv->ctx, s->place, number)))
    {
        return false;
    }
    s->listing = true;
    s->listing_names = true;
    memset(&li, 0, sizeof li);
    if (sv->link_info != NULL)
    {
        sv->link_info(sv->ctx, &li);
    }
    /* The port column is the port word >> 7, as LIST-NAMES prints it (0x0401 -> 8). */
    sayf(s,
         "Names known to node %u:\r\n"
         "  name              system  port  free\r\n",
         (number != 0u) ? (unsigned)number : (unsigned)li.peer_node_cfg);
    return true;
}

/* A line the core does not know: offer it to the application (ConsoleServices.command).
 * Returns true when the application took it. */
static bool app_command(ConsoleSession *s, const char *text)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    char out[512];
    if (sv->command == NULL)
    {
        return false;
    }
    int rc;
    out[0] = '\0';
    rc = sv->command(sv->ctx, s->place, text, s->level, out, sizeof out);
    if (rc != 1 && rc != 2)
    {
        return false;
    }
    out[sizeof out - 1u] = '\0'; /* whatever the application wrote, it ends here */
    say(s, out);
    s->app_pending = (rc == 2);
    return true;
}

/* The escape key while an application command runs: stop it. */
static void app_cancel(ConsoleSession *s)
{
    const ConsoleServices *sv = &s->host->cfg.services;
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: application command cancelled", s->place);
    s->app_pending = false;
    if (sv->command_cancel != NULL)
    {
        sv->command_cancel(sv->ctx, s->place);
    }
    say(s, "\r\n<cancelled>\r\n");
    term_line_clear(&s->edit);
    show_prompt(s);
}

/* ------------------------------------------------------------------------------------------ */
/* The core's commands, as rows for the command engine (cli/cli.h)                             */
/* ------------------------------------------------------------------------------------------ */

/* The words after a command. Up to two are read: the first into `a` (made upper case when
 * `upper`), the second into `b` in upper case. Returns how many words there are (3 for three or
 * more), or -1 when one of the two does not fit. */
static int take_words(const char *args, char *a, size_t acap, bool upper, char *b, size_t bcap)
{
    int count = 0;
    a[0] = '\0';
    b[0] = '\0';
    while (args != NULL && *args != '\0')
    {
        size_t len = 0;
        char *to = (count == 0) ? a : b;
        size_t cap = (count == 0) ? acap : bcap;
        bool up = (count == 0) ? upper : true;
        while (*args == ' ')
        {
            args++;
        }
        if (*args == '\0')
        {
            break;
        }
        while (args[len] != '\0' && args[len] != ' ')
        {
            len++;
        }
        if (count >= 2)
        {
            return 3;
        }
        if (len >= cap)
        {
            return -1;
        }
        for (size_t i = 0; i < len; i++)
        {
            char ch = args[i];
            to[i] = (up && ch >= 'a' && ch <= 'z') ? (char)(ch - 'a' + 'A') : ch;
        }
        to[len] = '\0';
        args += len;
        count++;
    }
    return count;
}

/* A command that takes no words got some: say so. Returns true when the line is fine. */
static bool no_words(ConsoleSession *s, const char *args, const char *name)
{
    char a[2];
    char b[2];
    if (take_words(args, a, sizeof a, false, b, sizeof b) == 0)
    {
        return true;
    }
    sayf(s, "%s takes no words after it; HELP %s tells more\r\n", name, name);
    return false;
}

static void row_connect(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    ConsoleHost *h = s->host;
    char system[CONSOLE_SYSTEM_MAX + 1u];
    char extra[2];
    int words = take_words(args, system, sizeof system, true, extra, sizeof extra);
    if (words < 0)
    {
        say(s, "that system name is too long\r\n");
        return;
    }
    if (words != 1)
    {
        say(s, "CONNECT <system>, for example CONNECT D102\r\n");
        return;
    }
    if (onward_start(s, system, h->cmd_now_ms))
    {
        h->cmd_hold_prompt = true; /* no prompt: the host's banner comes */
        return;
    }
    s->phase = CONSOLE_PH_PROMPT;
}

static void row_list(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    if (no_words(s, args, "LIST") && cmd_list(s))
    {
        s->host->cmd_hold_prompt = true; /* the prompt comes back when the walk ends */
    }
}

static void row_names(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    char system[CONSOLE_SYSTEM_MAX + 1u];
    char extra[2];
    int words = take_words(args, system, sizeof system, true, extra, sizeof extra);
    if (words < 0 || words > 1)
    {
        say(s, "NAMES, or NAMES <system>, for example NAMES D102\r\n");
        return;
    }
    if (cmd_names(s, system))
    {
        s->host->cmd_hold_prompt = true; /* the prompt comes back when the walk ends */
    }
}

static void row_who(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    if (no_words(s, args, "WHO"))
    {
        cmd_who(s, s->host->cmd_now_ms);
    }
}

static void row_info(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    if (no_words(s, args, "INFO"))
    {
        cmd_info(s);
    }
}

static void row_password(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    if (no_words(s, args, "PASSWORD"))
    {
        cmd_password(s);
    }
}

/* HELP: the engine writes it from the rows; the application's older free text (help_user,
 * help_admin) follows the plain list. */
static void row_help(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    const ConsoleServices *sv = &s->host->cfg.services;
    cli_help(call, args);
    if (args != NULL)
    {
        return;
    }
    if (sv->help_user != NULL)
    {
        say(s, sv->help_user);
    }
    if (s->level == AUTH_LEVEL_ADMIN && sv->help_admin != NULL)
    {
        say(s, sv->help_admin);
    }
}

/* ADVANCED: this user's view, until the line closes. It is not stored on purpose: the next
 * person at the console starts with the short list again. */
static void row_advanced(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    int on = cli_on_off(args);
    if (on == -2)
    {
        say(s, "ADVANCED ON or ADVANCED OFF; ADVANCED alone shows the view\r\n");
        return;
    }
    if (on >= 0)
    {
        s->full_view = (on == 1);
    }
    say(s, s->full_view ? "View: full. HELP lists every command. ADVANCED OFF goes back.\r\n"
                        : "View: short. Every command works; HELP ALL lists them, ADVANCED ON "
                          "shows them by default.\r\n");
}

static void row_exit(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    if (!no_words(s, args, "EXIT"))
    {
        return;
    }
    s->host->cmd_hold_prompt = true; /* set first: close_line() wipes the session */
    say(s, "bye\r\n");
    close_line(s, CONSOLE_CLOSE_EXIT);
}

static void row_users(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    if (no_words(s, args, "USERS"))
    {
        cmd_users(s);
    }
}

/* ADDUSER <name> [ADMIN]. The name keeps its case: user names are matched exactly. */
static void row_adduser(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    char name[AUTH_NAME_MAX + 1u];
    char extra[8];
    int words = take_words(args, name, sizeof name, false, extra, sizeof extra);
    if (words == 1)
    {
        cmd_setpw_begin(s, name, true, AUTH_LEVEL_USER);
    }
    else if (words == 2 && strcmp(extra, "ADMIN") == 0)
    {
        cmd_setpw_begin(s, name, true, AUTH_LEVEL_ADMIN);
    }
    else
    {
        sayf(s, "ADDUSER <name>, or ADDUSER <name> ADMIN; a name is at most %u characters\r\n",
             (unsigned)AUTH_NAME_MAX);
    }
}

/* The one user name DELUSER and RESETPW take. Returns true with `name` filled. */
static bool one_user_name(ConsoleSession *s, const char *args, const char *command, char *name,
                          size_t cap)
{
    char extra[2];
    if (take_words(args, name, cap, false, extra, sizeof extra) == 1)
    {
        return true;
    }
    sayf(s, "%s <name>; a name is at most %u characters\r\n", command, (unsigned)AUTH_NAME_MAX);
    return false;
}

static void row_deluser(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    char name[AUTH_NAME_MAX + 1u];
    if (one_user_name(s, args, "DELUSER", name, sizeof name))
    {
        cmd_deluser(s, name);
    }
}

static void row_resetpw(const CliCall *call, const char *args)
{
    ConsoleSession *s = (ConsoleSession *)call->ctx;
    char name[AUTH_NAME_MAX + 1u];
    if (one_user_name(s, args, "RESETPW", name, sizeof name))
    {
        cmd_setpw_begin(s, name, false, AUTH_LEVEL_USER);
    }
}

enum
{
    GROUP_SESSIONS = 0,
    GROUP_CONSOLE,
    GROUP_USERS
};

static const char *const CORE_GROUPS[] = {"Sessions and systems", "This console", "Users", NULL};

/* The core's own commands. One row each: the engine finds the row a line names, writes HELP,
 * HELP <command> and <command> ? from it, completes it for TAB, and runs its function. The
 * application's tables follow this one in the list (console_host_add_commands), so a command
 * here wins over one of the same name there. */
static const CliCommand CORE_COMMANDS[] = {
    {"CONNECT", GROUP_SESSIONS, CLI_SHORT, "<system>", "Connect to a SINTRAN system",
     "Example: CONNECT D102\n"
     "In the session, ESC alone breaks the running program. Log out of SINTRAN to\n"
     "come back here.",
     row_connect, NULL, NULL},
    {"LIST", GROUP_SESSIONS, CLI_SHORT, "", "The systems the host we are linked to can reach", NULL,
     row_list, NULL, NULL},
    {"NAMES", GROUP_SESSIONS, 0, "[<system>]", "The system names and named ports a host knows",
     "NAMES alone asks the host we are linked to.\nExample: NAMES D102", row_names, NULL, NULL},
    {"WHO", GROUP_SESSIONS, CLI_SHORT, "", "The users on this bridge", NULL, row_who, NULL, NULL},
    {"INFO", GROUP_CONSOLE, CLI_SHORT, "", "The link to the SINTRAN machine", NULL, row_info, NULL,
     NULL},
    {"HELP", GROUP_CONSOLE, CLI_SHORT, "[ALL|<command>]",
     "The commands; HELP <command> or <command> ? explains one",
     "HELP ALL lists every command under headings.\n"
     "A command can be shortened to a start that fits no other: CONN D102.\n"
     "TAB completes a command word; TAB again lists the choices.",
     row_help, NULL, NULL},
    {"ADVANCED", GROUP_CONSOLE, CLI_SHORT, "[ON|OFF]", "Full view: plain HELP lists every command",
     "The view is yours and lasts until you leave. Every command works in both views.",
     row_advanced, NULL, NULL},
    {"PASSWORD", GROUP_CONSOLE, 0, "", "Change your password", NULL, row_password, NULL, NULL},
    {"EXIT", GROUP_CONSOLE, CLI_SHORT, "", "Close the connection (also LOGOUT, QUIT)", NULL,
     row_exit, NULL, NULL},
    {"LOGOUT", GROUP_CONSOLE, CLI_ALIAS, "", "Close the connection, the same as EXIT", NULL,
     row_exit, NULL, NULL},
    {"QUIT", GROUP_CONSOLE, CLI_ALIAS, "", "Close the connection, the same as EXIT", NULL, row_exit,
     NULL, NULL},
    {"USERS", GROUP_USERS, CLI_ADMIN, "", "The users and their levels", NULL, row_users, NULL,
     NULL},
    {"ADDUSER", GROUP_USERS, CLI_ADMIN, "<name> [ADMIN]", "Add a user",
     "The password is typed next, and the user must change it at the first login.\n"
     "ADDUSER <name> ADMIN adds an administrator.",
     row_adduser, NULL, NULL},
    {"DELUSER", GROUP_USERS, CLI_ADMIN | CLI_EXACT, "<name>", "Delete a user", NULL, row_deluser,
     NULL, NULL},
    {"RESETPW", GROUP_USERS, CLI_ADMIN | CLI_EXACT, "<name>",
     "Set a new password, which the user must change at the next login", NULL, row_resetpw, NULL,
     NULL},
    CLI_END};

static const CliTable CORE_TABLE = {CORE_COMMANDS, CORE_GROUPS, false};

/* One line typed at the prompt: the command engine finds its row and this function runs it,
 * or hands it to the application (ConsoleServices.command) when the row is the application's
 * to run, or when no row fits and the application may still know the line. */
static void prompt_line(ConsoleSession *s, const char *text, uint32_t now_ms)
{
    ConsoleHost *h = s->host;
    CliCall call = session_call(s);
    CliMatch match;
    CliStatus st;
    if (s->listing)
    {
        say(s, s->listing_names ? "NAMES is still running\r\n" : "LIST is still running\r\n");
        return;
    }
    if (s->app_pending)
    {
        say(s, "the command is still running; the escape key stops it\r\n");
        return;
    }
    h->cmd_hold_prompt = false;
    h->cmd_now_ms = now_ms;
    st = cli_resolve(&call, text, &match);
    if (st == CLI_FOUND && !cli_invoke(&call, &match))
    {
        /* The application's to run. It gets the command's words in full ("CLOCK OFF" for a
         * typed "clo off"), so it never has to know the short forms the engine accepts. */
        char full[TERM_LINE_MAX + 48u];
        bool sub = (match.row != match.command);
        (void)snprintf(full, sizeof full, "%s%s%s%s%s", match.command->name, sub ? " " : "",
                       sub ? match.row->name : "", (match.args != NULL) ? " " : "",
                       (match.args != NULL) ? match.args : "");
        if (!app_command(s, full))
        {
            say(s, "that command is not available here\r\n"); /* a row nobody runs */
        }
    }
    else if (st == CLI_UNKNOWN && !app_command(s, text))
    {
        cli_unknown(&call, text);
    }
    /* The host's flag is read first: a handler that closed the line (EXIT) has wiped `s`. */
    if (h->cmd_hold_prompt || s->app_pending)
    {
        return; /* the prompt comes back later: a session, a walk, console_command_done() */
    }
    show_prompt(s);
}

/* A record kept at another PBKDF2 count is stored again at the configured one, from the
 * password just typed: a password change keeps the record's own count (auth_user.c), so it
 * would otherwise never move (XMSGGW: 100000 rounds took 22.8 s on an ESP32-S2). */
static void restore_count(ConsoleSession *s, const char *password)
{
    const ConsoleConfig *c = &s->host->cfg;
    const AuthUser *rec = auth_login_user(&s->login);
    AuthUser fresh;
    if (rec == NULL || rec->iterations == c->iterations || c->store.save == NULL ||
        c->rng.fill == NULL || password[0] == '\0')
    {
        return;
    }
    if (auth_user_make(&fresh, rec->name, password, c->iterations, &c->rng) == 0)
    {
        fresh.level = rec->level;
        fresh.must_change = rec->must_change;
        /* The save is its own statement: XMSG_LOG does not evaluate its arguments when off. */
        bool saved = c->store.save(c->store.ctx, &fresh) == 0;
        XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO,
                 "place %d: %s stored again at %lu rounds (was "
                 "%lu): %s",
                 s->place, rec->name, (unsigned long)c->iterations, (unsigned long)rec->iterations,
                 saved ? "ok" : "write failed");
    }
    auth_wipe(&fresh, sizeof fresh);
}

static void logged_in(ConsoleSession *s, AuthLoginNote note)
{
    (void)copy_text(s->user, sizeof s->user, s->login.name);
    s->level = auth_login_level(&s->login);
    s->logged_in = true;
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: logged in as %s (%s)%s", s->place, s->user,
             (s->level == AUTH_LEVEL_ADMIN) ? "admin" : "user",
             (note == AUTH_NOTE_CHANGED) ? ", new password stored" : "");
    say(s, "Logged in. HELP lists the commands.\r\n");
    if (s->line.logged_in != NULL)
    {
        s->line.logged_in(s->line.ctx, s->user);
    }
    to_prompt(s);
}

/* One line typed at the login. The line (maybe a password) is wiped by the caller. */
static void login_line(ConsoleSession *s, const char *text, uint32_t now_ms)
{
    AuthLoginState before = s->login.state;
    AuthLoginState st = auth_login_line(&s->login, text, now_ms);
    AuthLoginNote note = auth_login_take_note(&s->login);
    if (note != AUTH_NOTE_NONE)
    {
        sayf(s, "%s\r\n", auth_login_note_text(note));
    }
    if (st == AUTH_LOGIN_NEW_PASSWORD && before == AUTH_LOGIN_PASSWORD)
    {
        say(s, "You must set a new password before going on.\r\n");
    }
    switch (st)
    {
    case AUTH_LOGIN_DONE:
        if (before == AUTH_LOGIN_PASSWORD || before == AUTH_LOGIN_NEW_AGAIN)
        {
            restore_count(s, text); /* the text is the password now in force */
        }
        logged_in(s, note);
        break;
    case AUTH_LOGIN_WAIT:
        XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_WARN, "place %d: login failed", s->place);
        say(s, "Login incorrect\r\n");
        break;
    case AUTH_LOGIN_REFUSED:
        XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_WARN, "place %d: login refused", s->place);
        if (note == AUTH_NOTE_NONE)
        {
            say(s, "Login incorrect\r\n");
        }
        close_line(s, CONSOLE_CLOSE_LOGIN_FAILED);
        break;
    default:
        show_prompt(s);
        break;
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Input                                                                                      */
/* ------------------------------------------------------------------------------------------ */

/* A byte for the command line or the login. */
static void line_byte(ConsoleSession *s, uint8_t k, uint32_t now_ms)
{
    uint8_t echo[3];
    size_t el = 0;
    char text[TERM_LINE_MAX + 1u];
    if (s->phase == CONSOLE_PH_LOGIN && s->login.state == AUTH_LOGIN_WAIT)
    {
        return; /* typed while a failed login waits: thrown away */
    }
    if (k == 0x09u)
    {
        /* TAB: completion at the prompt. Anywhere else (login, a password, a line whose far
         * side echoes) it is ignored, as the editor ignores every control byte. */
        if (s->phase == CONSOLE_PH_PROMPT && s->edit.echo && !line_is(s, CONSOLE_LINE_OWN_ECHO))
        {
            complete_word(s);
        }
        return;
    }
    if (term_line_byte(&s->edit, k, echo, &el) != 1)
    {
        out_raw(s, echo, el);
        return;
    }
    out_raw(s, echo, el);
    memcpy(text, s->edit.text, sizeof text);
    term_line_clear(&s->edit);
    switch (s->phase)
    {
    case CONSOLE_PH_LOGIN:
        login_line(s, text, now_ms);
        break;
    case CONSOLE_PH_PASSWD:
        passwd_line(s, text, now_ms);
        show_prompt(s);
        break;
    case CONSOLE_PH_SETPW:
        setpw_line(s, text);
        show_prompt(s);
        break;
    default:
        prompt_line(s, text, now_ms);
        break;
    }
    auth_wipe(text, sizeof text);
}

/* Local echo of a byte typed in a session, on a line where we echo. Not for the Enter key: the
 * host sends its own CR LF for it (XMSGGW, Ronny's log 2026-11-09 23:37:39: echoing CR gave two
 * new lines per Enter); not for ESC (a function key's start). Not for SINTRAN's three editing
 * keys either, which SINTRAN echoes itself (measured 2026-12-07 on lane 2, its console at @;
 * repository new-planc, docs/measurements/terminal-settings-program-end-2026-12-07.md; BUGS B3):
 *  - DEL (7Fh) and CTRL-A (01h) delete: SINTRAN echoes one "^" and leaves the deleted character
 *    on the screen, BEL on an empty line. In a TAD session the "^" for DEL came back from the host
 *    as a data message (tad-del-keys-2026-12-07.md).
 *  - BS (08h) is NOT an erase: it copies the rest of the previous line, from the current column,
 *    into the line and echoes the copied text; BEL when nothing is left to copy.
 * An erase (BS, space, BS) of our own would be wrong for all three. host_tad_telnet echoed every
 * byte; this is the rule measured live since. */
static void session_echo(ConsoleSession *s, uint8_t b)
{
    if (line_is(s, CONSOLE_LINE_OWN_ECHO) || !s->onward_echo || b == TERM_ESC || b == CR ||
        b == DEL || b == BS || b == CTRL_A)
    {
        return;
    }
    out_raw(s, &b, 1);
}

/* A function key's held bytes into the typed queue as ONE unit, never echoed. All or none:
 * a queue too full for the whole key keeps none of it (the host is not taking input and the
 * user typed far ahead of it, as for a plain byte). */
static void typed_unit(ConsoleSession *s, const uint8_t *b, size_t n)
{
    if (n == 0u || s->typed_len + n > sizeof s->typed)
    {
        return;
    }
    memcpy(s->typed + s->typed_len, b, n);
    memset(s->typed_key + s->typed_len, 0, n);
    s->typed_key[s->typed_len] = (uint8_t)n;
    s->typed_len += n;
}

/* Act on what the key detector gave: escape first, then the held unit, then a plain byte. */
static void session_keys(ConsoleSession *s, const TermKeyOut *ko)
{
    if (ko->escape)
    {
        onward_escape(s);
    }
    typed_unit(s, ko->unit, ko->unit_len);
    if (ko->has_byte && s->typed_len < sizeof s->typed)
    {
        s->typed_key[s->typed_len] = 0;
        s->typed[s->typed_len++] = ko->byte;
        session_echo(s, ko->byte);
    }
}

/* A byte for the onward session: whole function keys and the lone-ESC rule, then queued. */
static void session_byte(ConsoleSession *s, uint8_t k, uint32_t now_ms)
{
    TermKeyOut ko;
    (void)term_keyseq_byte(&s->keys, k, now_ms, &ko);
    session_keys(s, &ko);
}

void console_input(ConsoleSession *s, const uint8_t *bytes, size_t len, uint32_t now_ms)
{
    if (s == NULL || (bytes == NULL && len != 0u))
    {
        return;
    }
    for (size_t i = 0; i < len; i++)
    {
        if (s->phase == CONSOLE_PH_SESSION)
        {
            /* A telnet client in line mode sends Enter as CR LF (Windows telnet). The LF is
             * the other half of that one key: sent on, it was a second Enter for the host and
             * was echoed (a blank line before "Password:", and the password one prompt late;
             * Ronny 2026-12-17). The line editor drops it at the prompt the same way
             * (term_line.h). A bare LF, not right after a CR, goes through as typed. The NUL of
             * CR NUL is dropped earlier, in term_telnet.c. */
            if (s->session_after_cr && bytes[i] == 0x0Au)
            {
                s->session_after_cr = false;
                continue;
            }
            s->session_after_cr = (bytes[i] == CR);
            session_byte(s, bytes[i], now_ms);
        }
        else if (s->phase == CONSOLE_PH_FREE || s->phase == CONSOLE_PH_DRAIN)
        {
            return; /* closed by the line just typed (EXIT): the rest is not ours */
        }
        else if (s->app_pending && bytes[i] == 0x1Bu && !line_is(s, CONSOLE_LINE_ESCAPE_MSG))
        {
            app_cancel(s); /* the escape key, as a byte */
        }
        else
        {
            line_byte(s, bytes[i], now_ms);
        }
    }
    if (s->phase == CONSOLE_PH_SESSION)
    {
        typed_flush(s);
    }
    flush(s);
}

void console_escape(ConsoleSession *s)
{
    if (s != NULL && s->phase == CONSOLE_PH_SESSION)
    {
        onward_escape(s);
    }
    else if (s != NULL && s->app_pending)
    {
        app_cancel(s);
        flush(s);
    }
}

void console_line_lost(ConsoleSession *s)
{
    if (s == NULL || s->phase == CONSOLE_PH_FREE || s->phase == CONSOLE_PH_DRAIN)
    {
        return;
    }
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: the line is gone", s->place);
    walk_cancel(s);
    if (s->phase == CONSOLE_PH_SESSION &&
        (s->onward == CONSOLE_ONWARD_OPENING || s->onward == CONSOLE_ONWARD_RUNNING))
    {
        /* Hang up as a real asker does when its user is done; the place is free once the
         * onward session has ended (console_onward_state). */
        bool sent = s->hangup_sent;
        ConsoleHost *h = s->host;
        int place = s->place;
        wipe(s);
        s->phase = CONSOLE_PH_DRAIN;
        if (!sent)
        {
            h->cfg.services.onward_hangup(h->cfg.services.ctx, place);
        }
        return;
    }
    wipe(s);
}

/* ------------------------------------------------------------------------------------------ */
/* Feeds from the onward session                                                              */
/* ------------------------------------------------------------------------------------------ */

void console_onward_text(ConsoleSession *s, const uint8_t *bytes, size_t len)
{
    if (s == NULL || bytes == NULL || s->phase != CONSOLE_PH_SESSION)
    {
        return;
    }
    out_raw(s, bytes, len);
    flush(s);
}

void console_onward_state(ConsoleSession *s, ConsoleOnward st, int error)
{
    if (s == NULL)
    {
        return;
    }
    if (s->phase == CONSOLE_PH_DRAIN)
    {
        if (st == CONSOLE_ONWARD_CLOSED || st == CONSOLE_ONWARD_FAILED)
        {
            wipe(s); /* the user went earlier; now the place is free */
        }
        return;
    }
    if (s->phase != CONSOLE_PH_SESSION)
    {
        return;
    }
    if (st == CONSOLE_ONWARD_RUNNING)
    {
        s->onward = CONSOLE_ONWARD_RUNNING;
        typed_flush(s);
        flush(s);
        return;
    }
    if (st != CONSOLE_ONWARD_CLOSED && st != CONSOLE_ONWARD_FAILED)
    {
        return;
    }
    if (error != 0)
    {
        sayf(s, "\r\n<session %s, error %d>\r\n", console_onward_name(st), error);
    }
    else
    {
        sayf(s, "\r\n<session %s>\r\n", console_onward_name(st));
    }
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: session to %s %s", s->place, s->system,
             console_onward_name(st));
    if (s->host->cfg.mode == CONSOLE_MODE_DIRECT)
    {
        close_line(s, CONSOLE_CLOSE_SESSION_ENDED);
        return;
    }
    to_prompt(s);
    flush(s);
}

void console_onward_echo(ConsoleSession *s, bool on)
{
    if (s == NULL || s->phase != CONSOLE_PH_SESSION)
    {
        return;
    }
    s->onward_echo = on;
    if (line_is(s, CONSOLE_LINE_OWN_ECHO))
    {
        set_echo(s, on); /* the caller's own machine echoes: tell it to stop for a password */
        flush(s);
    }
}

void console_onward_logout(ConsoleSession *s)
{
    if (s == NULL || s->phase != CONSOLE_PH_SESSION || s->hangup_sent ||
        (s->onward != CONSOLE_ONWARD_OPENING && s->onward != CONSOLE_ONWARD_RUNNING))
    {
        return;
    }
    XMSG_LOG(XMSG_LOG_CONSOLE, XMSG_LOG_INFO, "place %d: the SINTRAN login ended", s->place);
    s->hangup_sent = true;
    s->host->cfg.services.onward_hangup(s->host->cfg.services.ctx, s->place);
}

/* Text of a pending application command; `seven_bit` applies the 7-bit rule on a 7-bit line. */
static int command_out(ConsoleSession *s, const char *text, bool seven_bit)
{
    size_t n;
    size_t done = 0;
    if (s == NULL || text == NULL || !s->app_pending || s->line.write == NULL)
    {
        return -1;
    }
    n = strlen(text);
    while (done < n)
    {
        uint8_t chunk[64];
        size_t k = ((n - done) < sizeof chunk) ? (n - done) : sizeof chunk;
        int took;
        for (size_t i = 0; i < k; i++)
        {
            uint8_t b = (uint8_t)text[done + i];
            chunk[i] = (seven_bit && line_is(s, CONSOLE_LINE_7BIT)) ? console_7bit(b) : b;
        }
        took = s->line.write(s->line.ctx, chunk, k);
        if (took > 0)
        {
            s->dirty = true;
            done += (size_t)took;
        }
        if (took < (int)k)
        {
            break; /* the line is full: the application offers the rest later */
        }
    }
    flush(s);
    return (int)done;
}

int console_command_text(ConsoleSession *s, const char *text)
{
    return command_out(s, text, true);
}

int console_command_raw(ConsoleSession *s, const char *text)
{
    return command_out(s, text, false);
}

void console_command_begin(ConsoleSession *s)
{
    if (s != NULL)
    {
        s->app_pending = true;
    }
}

void console_command_done(ConsoleSession *s)
{
    if (s == NULL || !s->app_pending)
    {
        return;
    }
    s->app_pending = false;
    show_prompt(s);
    flush(s);
}

void console_list_entry(ConsoleSession *s, const XroutRouteEntry *e)
{
    if (s == NULL || e == NULL || !s->listing || s->listing_names)
    {
        return;
    }
    sayf(s, "  %6u  %u %-19s %6u  %4u  %4u\r\n", (unsigned)e->system, (unsigned)e->how,
         xrout_route_how_name(e->how), (unsigned)e->detail, (unsigned)xrout_route_hops(e),
         (unsigned)xrout_route_wans(e));
}

void console_list_done(ConsoleSession *s, int result, unsigned entries)
{
    if (s == NULL || !s->listing || s->listing_names)
    {
        return;
    }
    s->listing = false;
    if (result == XMSG_OK)
    {
        sayf(s, "%u system(s)\r\n", entries);
    }
    else if (result == XMSG_ETIMEDOUT)
    {
        sayf(s, "LIST: the host did not answer (after %u system(s))\r\n", entries);
    }
    else
    {
        sayf(s, "LIST: the host refused the question (error %d, after %u system(s))\r\n", result,
             entries);
    }
    show_prompt(s);
    flush(s);
}

void console_names_row(ConsoleSession *s, const XroutNameRow *row)
{
    if (s == NULL || row == NULL || !s->listing || !s->listing_names)
    {
        return;
    }
    if (xrout_name_is_system(row))
    {
        sayf(s, "  %-16s  %6u  system\r\n", row->name, (unsigned)row->system);
    }
    else if (row->free == XROUT_NAME_NO_FREE)
    {
        sayf(s, "  %-16s  %6u  %4u\r\n", row->name, (unsigned)row->system,
             (unsigned)(row->port >> 7u));
    }
    else
    {
        sayf(s, "  %-16s  %6u  %4u  %4ld\r\n", row->name, (unsigned)row->system,
             (unsigned)(row->port >> 7u), (long)row->free);
    }
}

void console_names_done(ConsoleSession *s, int result, unsigned rows)
{
    if (s == NULL || !s->listing || !s->listing_names)
    {
        return;
    }
    s->listing = false;
    s->listing_names = false;
    if (result == XMSG_OK)
    {
        sayf(s, "%u name(s)\r\n", rows);
    }
    else if (result == XMSG_ETIMEDOUT)
    {
        sayf(s, "NAMES: the host did not answer (after %u name(s))\r\n", rows);
    }
    else
    {
        sayf(s, "NAMES: the host refused the question (error %d, after %u name(s))\r\n", result,
             rows);
    }
    show_prompt(s);
    flush(s);
}

const char *console_onward_name(ConsoleOnward st)
{
    switch (st)
    {
    case CONSOLE_ONWARD_NONE:
        return "none";
    case CONSOLE_ONWARD_OPENING:
        return "opening";
    case CONSOLE_ONWARD_RUNNING:
        return "running";
    case CONSOLE_ONWARD_CLOSED:
        return "closed";
    case CONSOLE_ONWARD_FAILED:
        return "failed";
    default:
        return "?";
    }
}

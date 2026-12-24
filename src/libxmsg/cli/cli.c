/*
 * cli.c - the command engine: see cli.h.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Portable C11, no allocation, no state: everything is read from the caller's tables. Letters
 * are compared without case by this file's own code, not strcasecmp(), which C11 does not have.
 */
#include "libxmsg/cli/cli.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* The longest "COMMAND SUB" path the engine builds for its messages. */
#define PATH_MAX_CHARS 48

/* The widest name column of a command list, and usage column of a sub-command list: a longer
 * one just pushes its own summary out. */
#define NAME_COLUMN_MAX  16
#define USAGE_COLUMN_MAX 40

/* Column of the value in a cli_field() line. */
#define FIELD_LABEL_WIDTH 28

/* A typo is suggested when it is at most this many edits from a command name. */
#define SUGGEST_MAX_EDITS 2

/* A command may be shortened to this many characters or more. One letter is too easy to hit by
 * accident. */
#define SHORTEN_MIN_CHARS 2

/* ------------------------------------------------------------------------------------------ */
/* Text                                                                                       */
/* ------------------------------------------------------------------------------------------ */

static void say(const CliCall *call, const char *text)
{
    if (call != NULL && call->print != NULL && text != NULL)
    {
        call->print(call->ctx, text);
    }
}

void cli_fail(const CliCall *call)
{
    if (call != NULL && call->failed != NULL)
    {
        *call->failed = true;
    }
}

void cli_printf(const CliCall *call, const char *fmt, ...)
{
    char text[256];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(text, sizeof text, fmt, ap); /* a cut line is still zero-terminated */
    va_end(ap);
    say(call, text);
}

static char fold(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static const char *skip_spaces(const char *p)
{
    while (*p == ' ')
    {
        p++;
    }
    return p;
}

/* Length of the word at p: up to a space or the end. */
static size_t word_length(const char *p)
{
    size_t n = 0;
    while (p[n] != '\0' && p[n] != ' ')
    {
        n++;
    }
    return n;
}

/* Whether `name` (upper case) starts with the `len` characters at `word`, any case. */
static bool name_starts(const char *name, const char *word, size_t len)
{
    for (size_t i = 0; i < len; i++)
    {
        if (name[i] == '\0' || name[i] != fold(word[i]))
        {
            return false;
        }
    }
    return true;
}

/* Whether `name` IS the `len` characters at `word`, any case. */
static bool name_is(const char *name, const char *word, size_t len)
{
    return strlen(name) == len && name_starts(name, word, len);
}

/* Whether `text` is the one word `word` (upper case) and nothing else. */
static bool is_only_word(const char *text, const char *word)
{
    size_t len;
    if (text == NULL)
    {
        return false;
    }
    len = word_length(text);
    return name_is(word, text, len) && *skip_spaces(text + len) == '\0';
}

/* Each line of `text` ('\n' between them) on a line of its own, indented. */
static void say_lines(const CliCall *call, const char *text, int indent)
{
    char piece[96];
    if (text == NULL)
    {
        return;
    }
    while (*text != '\0')
    {
        const char *end = strchr(text, '\n');
        size_t len = (end != NULL) ? (size_t)(end - text) : strlen(text);
        if (len > 0u)
        {
            cli_printf(call, "%*s", indent, "");
        }
        while (len > 0u)
        {
            size_t n = (len < sizeof piece - 1u) ? len : sizeof piece - 1u;
            memcpy(piece, text, n);
            piece[n] = '\0';
            say(call, piece);
            text += n;
            len -= n;
        }
        say(call, "\r\n");
        if (*text == '\n')
        {
            text++;
        }
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Rows                                                                                       */
/* ------------------------------------------------------------------------------------------ */

/* Whether the caller's rights let the row exist. */
static bool visible(const CliCall *call, const CliCommand *c)
{
    return (c->flags & CLI_ADMIN) == 0u || (call->rights & CLI_CALL_ADMIN) != 0u;
}

/* Whether a help list shows the row. */
static bool listed(const CliCommand *c)
{
    return (c->flags & (CLI_HIDDEN | CLI_ALIAS)) == 0u;
}

/* Whether a table before `node` has a row of this name: the earlier one hides this one. */
static bool hidden_by_earlier(const CliCall *call, const CliNode *node, const char *name)
{
    for (const CliNode *n = call->set->first; n != NULL && n != node; n = n->next)
    {
        for (const CliCommand *c = n->table->commands; c->name != NULL; c++)
        {
            if (strcmp(c->name, name) == 0)
            {
                return true;
            }
        }
    }
    return false;
}

/* The next top-level row the caller's rights show and no earlier table hides, in list order.
 * `table` receives its table when not NULL. All zeroes in `it` starts the walk. */
static const CliCommand *top_next(const CliCall *call, CliIter *it, const CliTable **table)
{
    if (!it->started)
    {
        it->started = true;
        it->node = call->set->first;
        it->index = 0;
    }
    while (it->node != NULL)
    {
        const CliCommand *c = &it->node->table->commands[it->index];
        if (c->name == NULL)
        {
            it->node = it->node->next;
            it->index = 0;
            continue;
        }
        it->index++;
        if (visible(call, c) && !hidden_by_earlier(call, it->node, c->name))
        {
            if (table != NULL)
            {
                *table = it->node->table;
            }
            return c;
        }
    }
    return NULL;
}

/* The heading a top-level row is listed under. */
static const char *group_title(const CliTable *table, const CliCommand *c)
{
    return (table->groups != NULL && table->groups[c->group] != NULL) ? table->groups[c->group]
                                                                      : "Other";
}

/* A top-level command by its full name, or by a start that fits one command only. `matches`
 * receives how many it fits. */
static const CliCommand *find_top(const CliCall *call, const char *word, size_t len, int *matches,
                                  const CliTable **table)
{
    CliIter it = {0};
    const CliTable *t = NULL;
    const CliCommand *only = NULL;
    const CliTable *only_table = NULL;
    const CliCommand *c;
    int count = 0;

    *matches = 0;
    if (len == 0u)
    {
        return NULL;
    }
    while ((c = top_next(call, &it, &t)) != NULL)
    {
        if (name_is(c->name, word, len))
        {
            *matches = 1; /* the full name wins over longer names it starts */
            if (table != NULL)
            {
                *table = t;
            }
            return c;
        }
        if (len >= SHORTEN_MIN_CHARS && (c->flags & CLI_HIDDEN) == 0u &&
            name_starts(c->name, word, len))
        {
            count++;
            only = c;
            only_table = t;
        }
    }
    *matches = count;
    if (count != 1)
    {
        return NULL;
    }
    if (table != NULL)
    {
        *table = only_table;
    }
    return only;
}

/* The same in a sub-command list. `shorten` false: by full name only. */
static const CliCommand *find_sub(const CliCall *call, const CliCommand *list, const char *word,
                                  size_t len, bool shorten, int *matches)
{
    const CliCommand *only = NULL;
    int count = 0;

    *matches = 0;
    for (const CliCommand *c = list; c->name != NULL; c++)
    {
        if (!visible(call, c))
        {
            continue;
        }
        if (name_is(c->name, word, len))
        {
            *matches = 1;
            return c;
        }
        if (shorten && len >= SHORTEN_MIN_CHARS && (c->flags & CLI_HIDDEN) == 0u &&
            name_starts(c->name, word, len))
        {
            count++;
            only = c;
        }
    }
    *matches = count;
    return (count == 1) ? only : NULL;
}

/* How many single-character edits (insert, delete, replace) turn the `alen` characters at `a`
 * into the name `b`. 99 for words too long to be worth it. */
static int edit_distance(const char *a, size_t alen, const char *b)
{
    int row[16];
    size_t blen = strlen(b);

    if (alen > 15u || blen > 15u)
    {
        return 99;
    }
    for (size_t j = 0; j <= blen; j++)
    {
        row[j] = (int)j;
    }
    for (size_t i = 1; i <= alen; i++)
    {
        int diagonal = row[0];
        char ca = fold(a[i - 1u]);
        row[0] = (int)i;
        for (size_t j = 1; j <= blen; j++)
        {
            int best = diagonal + ((ca == b[j - 1u]) ? 0 : 1);
            if (row[j] + 1 < best)
            {
                best = row[j] + 1;
            }
            if (row[j - 1u] + 1 < best)
            {
                best = row[j - 1u] + 1;
            }
            diagonal = row[j];
            row[j] = best;
        }
    }
    return row[blen];
}

/* One candidate for "Did you mean": keep the name with the fewest edits. */
static void closer(const CliCommand *c, const char *word, size_t len, const char **best,
                   int *best_edits)
{
    int edits = edit_distance(word, len, c->name);
    if (edits < *best_edits)
    {
        *best_edits = edits;
        *best = c->name;
    }
}

/* ------------------------------------------------------------------------------------------ */
/* Messages                                                                                   */
/* ------------------------------------------------------------------------------------------ */

static void say_unclear_top(const CliCall *call, const char *word, size_t len)
{
    CliIter it = {0};
    const CliCommand *c;
    bool first = true;

    cli_fail(call);

    cli_printf(call, "'%.*s' fits more than one:", (int)len, word);
    while ((c = top_next(call, &it, NULL)) != NULL)
    {
        if ((c->flags & CLI_HIDDEN) == 0u && name_starts(c->name, word, len))
        {
            cli_printf(call, "%s %s", first ? "" : ",", c->name);
            first = false;
        }
    }
    say(call, ". Type more of the word.\r\n");
}

static void say_unclear_sub(const CliCall *call, const CliCommand *list, const char *word,
                            size_t len)
{
    bool first = true;

    cli_fail(call);
    cli_printf(call, "'%.*s' fits more than one:", (int)len, word);
    for (const CliCommand *c = list; c->name != NULL; c++)
    {
        if (visible(call, c) && (c->flags & CLI_HIDDEN) == 0u && name_starts(c->name, word, len))
        {
            cli_printf(call, "%s %s", first ? "" : ",", c->name);
            first = false;
        }
    }
    say(call, ". Type more of the word.\r\n");
}

static void say_unknown_top(const CliCall *call, const char *word, size_t len)
{
    CliIter it = {0};
    const CliCommand *c;
    const char *best = NULL;
    int best_edits = SUGGEST_MAX_EDITS + 1;

    cli_fail(call);
    if (len >= 3u) /* a shorter word is "close" to too many names */
    {
        while ((c = top_next(call, &it, NULL)) != NULL)
        {
            if (listed(c))
            {
                closer(c, word, len, &best, &best_edits);
            }
        }
    }
    cli_printf(call, "Unknown command '%.*s'.", (int)len, word);
    if (best != NULL)
    {
        cli_printf(call, " Did you mean %s?", best);
    }
    say(call, " HELP lists the commands.\r\n");
}

static void say_unknown_sub(const CliCall *call, const CliCommand *list, const char *path,
                            const char *word, size_t len)
{
    const char *best = NULL;
    int best_edits = SUGGEST_MAX_EDITS + 1;
    bool first = true;

    for (const CliCommand *c = list; len >= 3u && c->name != NULL; c++)
    {
        if (visible(call, c) && listed(c))
        {
            closer(c, word, len, &best, &best_edits);
        }
    }
    cli_fail(call);
    cli_printf(call, "%s has no '%.*s'.", path, (int)len, word);
    if (best != NULL)
    {
        cli_printf(call, " Did you mean %s %s?", path, best);
    }
    for (const CliCommand *c = list; c->name != NULL; c++)
    {
        if (visible(call, c) && listed(c))
        {
            cli_printf(call, "%s%s", first ? " It takes: " : ", ", c->name);
            first = false;
        }
    }
    if (first)
    {
        say(call, "\r\n"); /* every sub-command is the administrator's: nothing to list */
        return;
    }
    cli_printf(call, ". %s ? explains them.\r\n", path);
}

/* A one-way command typed short is not run. Returns true when it was refused. */
static bool refuse_shortened(const CliCall *call, const CliCommand *c, size_t len)
{
    if ((c->flags & CLI_EXACT) == 0u || strlen(c->name) == len)
    {
        return false;
    }
    cli_fail(call);
    cli_printf(call,
               "Type %s in full: it cannot be undone, so it is not run from a short form.\r\n",
               c->name);
    return true;
}

/* A row for the local console, asked for somewhere else, is not run. */
static bool refuse_remote(const CliCall *call, const CliCommand *c, const char *path)
{
    if ((c->flags & CLI_LOCAL) == 0u || (call->rights & CLI_CALL_LOCAL) != 0u)
    {
        return false;
    }
    cli_printf(call, "%s is for %s only.\r\n", path,
               (call->set->local_name != NULL) ? call->set->local_name : "the local console");
    return true;
}

/* ------------------------------------------------------------------------------------------ */
/* Help                                                                                       */
/* ------------------------------------------------------------------------------------------ */

/* Whether a list of this kind shows the row: every listed row, or only the CLI_SHORT ones. */
static bool in_list(const CliCommand *c, bool all)
{
    return listed(c) && (all || (c->flags & CLI_SHORT) != 0u);
}

static void help_list(const CliCall *call, bool all)
{
    CliIter it = {0};
    const CliTable *t = NULL;
    const CliCommand *c;
    size_t width = 0;
    bool any_short = false;

    while ((c = top_next(call, &it, NULL)) != NULL)
    {
        any_short = any_short || in_list(c, false);
    }
    all = all || !any_short; /* a list that marks no row has only the one view */
    memset(&it, 0, sizeof it);
    while ((c = top_next(call, &it, NULL)) != NULL)
    {
        if (in_list(c, all) && strlen(c->name) > width)
        {
            width = strlen(c->name); /* one name column, so the groups line up */
        }
    }
    if (width > NAME_COLUMN_MAX)
    {
        width = NAME_COLUMN_MAX;
    }
    if (!all)
    {
        cli_printf(call, "%s - the commands you need (HELP ALL lists every one)\r\n\r\n",
                   call->set->title);
        memset(&it, 0, sizeof it);
        while ((c = top_next(call, &it, NULL)) != NULL)
        {
            if (in_list(c, false))
            {
                cli_printf(call, "  %-*s  %s\r\n", (int)width, c->name, c->summary);
            }
        }
        say(call, "\r\n");
        say_lines(call, call->set->short_footer, 0);
        return;
    }
    cli_printf(call, "%s - every command\r\n", call->set->title);
    /* Each heading once, at the first row that has it; under it every table's rows with that
     * heading text, so two parts of a program can share a group. */
    memset(&it, 0, sizeof it);
    while ((c = top_next(call, &it, &t)) != NULL)
    {
        CliIter other = {0};
        const CliTable *ot = NULL;
        const CliCommand *oc;
        const char *title = group_title(t, c);
        bool first_of_group = true;

        if (!listed(c))
        {
            continue;
        }
        while ((oc = top_next(call, &other, &ot)) != NULL && oc != c)
        {
            if (listed(oc) && strcmp(group_title(ot, oc), title) == 0)
            {
                first_of_group = false;
                break;
            }
        }
        if (!first_of_group)
        {
            continue;
        }
        cli_printf(call, "\r\n%s\r\n", title);
        memset(&other, 0, sizeof other);
        while ((oc = top_next(call, &other, &ot)) != NULL)
        {
            if (listed(oc) && strcmp(group_title(ot, oc), title) == 0)
            {
                cli_printf(call, "  %-*s  %s\r\n", (int)width, oc->name, oc->summary);
            }
        }
    }
    say(call, "\r\nHELP <command> or <command> ? explains one command. "
              "A command can be shortened to a start that fits no other.\r\n");
}

/* "PATH args" for a usage line. */
static void usage_text(char *out, size_t cap, const char *path, const CliCommand *c)
{
    bool has = (c->args != NULL && c->args[0] != '\0');
    (void)snprintf(out, cap, "%s%s%s", path, has ? " " : "", has ? c->args : "");
}

/* HELP <command>: usage, summary, the sub-commands, the long text. `path` is the command's
 * full words, "WIFI JOIN". */
static void help_command(const CliCall *call, const CliCommand *c, const char *path)
{
    char usage[96];
    char sub_path[PATH_MAX_CHARS];

    usage_text(usage, sizeof usage, path, c);
    cli_printf(call, "%s\r\n  %s\r\n", usage, (c->summary != NULL) ? c->summary : "");
    if (c->subs != NULL)
    {
        size_t width = 0;
        for (const CliCommand *s = c->subs; s->name != NULL; s++)
        {
            if (visible(call, s) && listed(s))
            {
                (void)snprintf(sub_path, sizeof sub_path, "%s %s", path, s->name);
                usage_text(usage, sizeof usage, sub_path, s);
                if (strlen(usage) > width)
                {
                    width = strlen(usage);
                }
            }
        }
        if (width > USAGE_COLUMN_MAX)
        {
            width = USAGE_COLUMN_MAX;
        }
        say(call, "\r\n");
        for (const CliCommand *s = c->subs; s->name != NULL; s++)
        {
            if (visible(call, s) && listed(s))
            {
                (void)snprintf(sub_path, sizeof sub_path, "%s %s", path, s->name);
                usage_text(usage, sizeof usage, sub_path, s);
                cli_printf(call, "  %-*s  %s\r\n", (int)width, usage, s->summary);
            }
        }
    }
    if (c->detail != NULL)
    {
        say(call, "\r\n");
        say_lines(call, c->detail, 2);
    }
    if (c->explain != NULL)
    {
        say(call, "\r\n");
        c->explain(call);
    }
}

void cli_help(const CliCall *call, const char *args)
{
    char path[PATH_MAX_CHARS];
    const CliCommand *c;
    const char *p;
    int matches = 0;
    size_t len;

    if (call == NULL || call->set == NULL)
    {
        return;
    }
    p = (args != NULL) ? skip_spaces(args) : "";
    if (*p == '\0')
    {
        help_list(call, (call->rights & CLI_CALL_FULL) != 0u);
        return;
    }
    if (is_only_word(p, "ALL"))
    {
        help_list(call, true);
        return;
    }
    len = word_length(p);
    c = find_top(call, p, len, &matches, NULL);
    if (c == NULL)
    {
        if (matches > 1)
        {
            say_unclear_top(call, p, len);
        }
        else
        {
            say_unknown_top(call, p, len);
        }
        return;
    }
    (void)snprintf(path, sizeof path, "%s", c->name);
    /* Further words walk down the sub-commands: HELP WIFI JOIN. */
    p = skip_spaces(p + len);
    while (*p != '\0' && c->subs != NULL)
    {
        const CliCommand *sub;
        size_t used = strlen(path);

        len = word_length(p);
        sub = find_sub(call, c->subs, p, len, true, &matches);
        if (sub == NULL)
        {
            cli_fail(call);
            cli_printf(call, "%s has no '%.*s'. Here is %s:\r\n\r\n", path, (int)len, p, path);
            break;
        }
        (void)snprintf(path + used, sizeof path - used, " %s", sub->name);
        c = sub;
        p = skip_spaces(p + len);
    }
    help_command(call, c, path);
}

/* ------------------------------------------------------------------------------------------ */
/* Finding and running                                                                        */
/* ------------------------------------------------------------------------------------------ */

/* The row `c` was named, with `args` after it: answer a request for help, refuse what the
 * caller may not run here, walk into a sub-command, or report the row to run. */
static CliStatus resolve_row(const CliCall *call, const CliCommand *c, const char *args, char *path,
                             CliMatch *match)
{
    if ((c->flags & CLI_LITERAL) == 0u && (is_only_word(args, "?") || is_only_word(args, "HELP")))
    {
        help_command(call, c, path);
        return CLI_ANSWERED;
    }
    if (refuse_remote(call, c, path))
    {
        return CLI_ANSWERED;
    }
    if (c->subs != NULL && args != NULL)
    {
        size_t len = word_length(args);
        int matches = 0;
        /* A command that also takes free words (REMOTE <host> <port>) gets its sub-commands by
         * full name only: a host called "of" must not be read as OFF. */
        const CliCommand *sub =
            find_sub(call, c->subs, args, len, (c->flags & CLI_FREE) == 0u, &matches);

        if (sub != NULL)
        {
            const char *rest = skip_spaces(args + len);
            size_t used = strlen(path);

            if (refuse_shortened(call, sub, len))
            {
                return CLI_ANSWERED;
            }
            (void)snprintf(path + used, PATH_MAX_CHARS - used, " %s", sub->name);
            return resolve_row(call, sub, (*rest != '\0') ? rest : NULL, path, match);
        }
        if (matches > 1)
        {
            say_unclear_sub(call, c->subs, args, len);
            return CLI_ANSWERED;
        }
        if ((c->flags & CLI_FREE) == 0u)
        {
            say_unknown_sub(call, c->subs, path, args, len);
            return CLI_ANSWERED;
        }
    }
    match->row = c;
    match->args = args;
    return CLI_FOUND;
}

CliStatus cli_resolve(const CliCall *call, const char *line, CliMatch *match)
{
    char path[PATH_MAX_CHARS];
    const CliCommand *c;
    const CliTable *table = NULL;
    const char *rest;
    int matches = 0;
    size_t len;

    if (call == NULL || call->set == NULL || line == NULL || match == NULL)
    {
        return CLI_EMPTY;
    }
    memset(match, 0, sizeof *match);
    line = skip_spaces(line);
    len = word_length(line);
    if (len == 0u)
    {
        return CLI_EMPTY;
    }
    rest = skip_spaces(line + len);
    if (len == 1u && line[0] == '?')
    {
        cli_help(call, (*rest != '\0') ? rest : NULL); /* "?" and "? WIFI" */
        return CLI_ANSWERED;
    }
    c = find_top(call, line, len, &matches, &table);
    if (c == NULL)
    {
        return CLI_UNKNOWN;
    }
    if (refuse_shortened(call, c, len))
    {
        return CLI_ANSWERED;
    }
    match->table = table;
    match->command = c;
    (void)snprintf(path, sizeof path, "%s", c->name);
    return resolve_row(call, c, (*rest != '\0') ? rest : NULL, path, match);
}

bool cli_invoke(const CliCall *call, const CliMatch *match)
{
    if (call == NULL || match == NULL || match->row == NULL || match->table == NULL ||
        match->table->posted || match->row->handler == NULL)
    {
        return false;
    }
    match->row->handler(call, match->args);
    return true;
}

void cli_unknown(const CliCall *call, const char *line)
{
    int matches = 0;
    size_t len;

    if (call == NULL || call->set == NULL || line == NULL)
    {
        return;
    }
    line = skip_spaces(line);
    len = word_length(line);
    (void)find_top(call, line, len, &matches, NULL);
    if (matches > 1)
    {
        say_unclear_top(call, line, len);
    }
    else
    {
        say_unknown_top(call, line, len);
    }
}

CliStatus cli_run(const CliCall *call, const char *line)
{
    CliMatch match;
    CliStatus st = cli_resolve(call, line, &match);

    if (st == CLI_UNKNOWN)
    {
        cli_unknown(call, line);
    }
    else if (st == CLI_FOUND && match.row->handler != NULL)
    {
        /* cli_run() IS the place a posted table's rows run, so `posted` does not stop it. */
        match.row->handler(call, match.args);
    }
    return st;
}

const CliCommand *cli_find(const CliCall *call, const char *word, int *matches)
{
    const CliCommand *c = NULL;
    int count = 0;

    if (call != NULL && call->set != NULL && word != NULL)
    {
        word = skip_spaces(word);
        c = find_top(call, word, word_length(word), &count, NULL);
    }
    if (matches != NULL)
    {
        *matches = count;
    }
    return c;
}

const CliCommand *cli_iter_next(const CliCall *call, CliIter *it)
{
    const CliCommand *c;

    if (call == NULL || call->set == NULL || it == NULL)
    {
        return NULL;
    }
    while ((c = top_next(call, it, NULL)) != NULL)
    {
        if ((c->flags & CLI_HIDDEN) == 0u)
        {
            return c;
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------------ */
/* Lists                                                                                      */
/* ------------------------------------------------------------------------------------------ */

void cli_set_init(CliSet *set, const char *title, const char *short_footer, const char *local_name)
{
    if (set == NULL)
    {
        return;
    }
    set->title = (title != NULL) ? title : "";
    set->short_footer = short_footer;
    set->local_name = local_name;
    set->first = NULL;
}

void cli_set_add(CliSet *set, CliNode *node, const CliTable *table)
{
    CliNode **link;

    if (set == NULL || node == NULL || table == NULL || table->commands == NULL)
    {
        return;
    }
    link = &set->first;
    while (*link != NULL)
    {
        if (*link == node)
        {
            return; /* already in: adding it again would cut the list or make it a ring */
        }
        link = &(*link)->next;
    }
    node->table = table;
    node->next = NULL;
    *link = node;
}

/* ------------------------------------------------------------------------------------------ */
/* Small helpers for handlers                                                                 */
/* ------------------------------------------------------------------------------------------ */

int cli_on_off(const char *args)
{
    if (args == NULL || *skip_spaces(args) == '\0')
    {
        return -1;
    }
    args = skip_spaces(args);
    if (is_only_word(args, "ON"))
    {
        return 1;
    }
    if (is_only_word(args, "OFF"))
    {
        return 0;
    }
    return -2;
}

void cli_heading(const CliCall *call, const char *title)
{
    cli_printf(call, "%s\r\n", (title != NULL) ? title : "");
}

void cli_field(const CliCall *call, const char *label, const char *fmt, ...)
{
    char value[128];
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(value, sizeof value, fmt, ap);
    va_end(ap);
    cli_printf(call, "  %-*s %s\r\n", FIELD_LABEL_WIDTH, (label != NULL) ? label : "", value);
}

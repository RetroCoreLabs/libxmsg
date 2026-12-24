/*
 * test_cli.c - the command engine (cli/cli.h) against a small list of two tables with every
 * kind of row: finding a command, short forms, typos, sub-commands, the rights (administrator,
 * local console), a row hidden by an earlier table, every kind of help, the walk TAB completion
 * uses, and finding without running (cli_resolve) for a caller that runs in another task.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 */
#include <stdio.h>
#include <string.h>

#include "libxmsg/cli/cli.h"
#include "test_util.h"

static char g_out[8192];  /* what the engine wrote */
static char g_ran[512];   /* which handlers ran, with their arguments: "status();join(a b);" */
static bool g_failed;     /* the mark of the last run_as() line (cli_fail) */
static char g_keep[8192]; /* an earlier answer, to compare a second way of asking with */
static int g_ctx_seen;    /* the ctx the last print got, as a number */

static void say(void *ctx, const char *text)
{
    g_ctx_seen = (ctx != NULL) ? *(int *)ctx : -1;
    (void)snprintf(g_out + strlen(g_out), sizeof g_out - strlen(g_out), "%s", text);
}

static void note(const char *who, const char *args)
{
    (void)snprintf(g_ran + strlen(g_ran), sizeof g_ran - strlen(g_ran), "%s(%s);", who,
                   (args != NULL) ? args : "<null>");
}

#define HANDLER(fn, word)                                                                          \
    static void fn(const CliCall *call, const char *a)                                             \
    {                                                                                              \
        (void)call;                                                                                \
        note(word, a);                                                                             \
    }
HANDLER(h_status, "status")
HANDLER(h_stat, "stat")
HANDLER(h_setup, "setup")
HANDLER(h_send, "send")
HANDLER(h_reset, "reset")
HANDLER(h_wifi, "wifi")
HANDLER(h_join, "join")
HANDLER(h_scan, "scan")
HANDLER(h_pass, "pass")
HANDLER(h_clear, "clear")
HANDLER(h_show, "show")
HANDLER(h_remote, "remote")
HANDLER(h_off, "off")
HANDLER(h_old, "old")
HANDLER(h_baud, "baud")
HANDLER(h_exit, "exit")
HANDLER(h_adduser, "adduser")
HANDLER(h_term, "term")
HANDLER(h_exit_late, "exit-of-the-second-table")
HANDLER(h_node, "node")
HANDLER(h_firmware, "firmware")
HANDLER(h_switch, "switch")

/* A handler that answers through the call it was given. */
static void h_who(const CliCall *call, const char *a)
{
    note("who", a);
    cli_printf(call, "you are %s\r\n", ((call->rights & CLI_CALL_ADMIN) != 0u) ? "admin" : "user");
}

static void explain_baud(const CliCall *call)
{
    cli_printf(call, "  the limits of this chip: %d\r\n", 983000);
}

static const CliCommand WIFI_SUBS[] = {
    {"JOIN", 0, CLI_ADMIN, "<name> <password>", "Connect in one step", "A name with spaces: SETUP.",
     h_join, NULL, NULL},
    {"SCAN", 0, 0, "", "List the networks", NULL, h_scan, NULL, NULL},
    {"PASS", 0, CLI_ADMIN | CLI_LITERAL, "<password>", "Store the password", NULL, h_pass, NULL,
     NULL},
    {"SHOW", 0, CLI_ADMIN | CLI_LOCAL | CLI_EXACT, "", "Show the password", NULL, h_show, NULL,
     NULL},
    {"CLEAR", 0, CLI_ADMIN | CLI_EXACT, "", "Erase the settings", NULL, h_clear, NULL, NULL},
    CLI_END};
static const CliCommand REMOTE_SUBS[] = {{"OFF", 0, 0, "", "No TCP", NULL, h_off, NULL, NULL},
                                         CLI_END};

static const CliCommand FIRMWARE_SUBS[] = {
    {"SWITCH", 0, CLI_ADMIN | CLI_EXACT, "", "Run the other firmware", NULL, h_switch, NULL, NULL},
    CLI_END};

/* The first table: what a console core would bring. */
static const CliCommand CORE_ROWS[] = {
    {"STATUS", 0, CLI_SHORT, "", "Health on one screen", "Each row ends in OK.\nSecond line.",
     h_status, NULL, NULL},
    {"WHO", 0, 0, "", "Who is here", NULL, h_who, NULL, NULL},
    {"EXIT", 0, CLI_SHORT, "", "Leave", NULL, h_exit, NULL, NULL},
    {"QUIT", 0, CLI_ALIAS, "", "Leave, the same as EXIT", NULL, h_exit, NULL, NULL},
    {"ADDUSER", 1, CLI_ADMIN, "<name>", "Add a user", NULL, h_adduser, NULL, NULL},
    CLI_END};
static const char *const CORE_GROUPS[] = {"Start here", "Users", NULL};
static const CliTable CORE = {CORE_ROWS, CORE_GROUPS, false};

/* The second table: what an application adds. */
static const CliCommand APP_ROWS[] = {
    {"SETUP", 0, CLI_SHORT | CLI_LOCAL, "", "Guided setup", NULL, h_setup, NULL, NULL},
    {"STAT", 1, 0, "", "Every counter", NULL, h_stat, NULL, NULL},
    {"SEND", 1, CLI_ADMIN, "<hex bytes>", "Send raw bytes", NULL, h_send, NULL, NULL},
    {"WIFI", 0, CLI_SHORT, "", "The WiFi network", "Example: WIFI JOIN Home pw", h_wifi, WIFI_SUBS,
     NULL},
    {"REMOTE", 1, CLI_ADMIN | CLI_FREE, "<host> <port>", "Frames over TCP", NULL, h_remote,
     REMOTE_SUBS, NULL},
    {"BAUD", 1, 0, "[<bit/s>]", "Line speed", NULL, h_baud, NULL, explain_baud},
    {"TERM", 1, CLI_ADMIN | CLI_LOCAL, "", "A session on the cable", NULL, h_term, NULL, NULL},
    {"RESET", 2, CLI_ADMIN | CLI_EXACT, "", "Restart the board", NULL, h_reset, NULL, NULL},
    {"OLDNAME", 2, CLI_HIDDEN, "", "An old spelling", NULL, h_old, NULL, NULL},
    {"EXIT", 2, 0, "", "The second table's EXIT, never seen", NULL, h_exit_late, NULL, NULL},
    CLI_END};
static const char *const APP_GROUPS[] = {"Start here", "Line", "Board", "Empty group", NULL};
static const CliTable APP = {APP_ROWS, APP_GROUPS, false};

/* A third: rows the caller must run its own way. One has no handler; the table is `posted`. */
static const CliCommand POSTED_ROWS[] = {
    {"NODE", 0, CLI_ADMIN, "[<n>]", "The node number", NULL, h_node, NULL, NULL},
    {"LIST-FILES", 0, 0, "<where>", "List files", NULL, NULL, NULL, NULL},
    CLI_END};

/* A fourth, added last. */
static const CliCommand LAST_ROWS[] = {
    {"FIRMWARE", 0, 0, "", "The firmware slots", NULL, h_firmware, FIRMWARE_SUBS, NULL}, CLI_END};
static const CliTable LAST = {LAST_ROWS, NULL, false};
static CliNode s_last_node;
static const CliTable POSTED = {POSTED_ROWS, NULL, true};

static CliSet s_set;
static CliNode s_core_node;
static CliNode s_app_node;
static CliNode s_posted_node;
static int s_ctx = 7;

#define ADMIN_HERE (CLI_CALL_ADMIN | CLI_CALL_LOCAL)

static CliCall call_as(uint8_t rights)
{
    CliCall c = {&s_set, &s_ctx, say, rights, &g_failed};

    g_failed = false;
    return c;
}

static const char *run_as(uint8_t rights, const char *line)
{
    CliCall c = call_as(rights);
    g_out[0] = '\0';
    g_ran[0] = '\0';
    (void)cli_run(&c, line);
    return g_out;
}

static const char *run(const char *line)
{
    return run_as(ADMIN_HERE, line);
}

static const char *help_as(uint8_t rights, const char *args)
{
    CliCall c = call_as(rights);
    g_out[0] = '\0';
    cli_help(&c, args);
    return g_out;
}

static const char *help(const char *args)
{
    return help_as(ADMIN_HERE, args);
}

static bool has(const char *s, const char *p)
{
    return strstr(s, p) != NULL;
}

static bool ran(const char *what)
{
    return strcmp(g_ran, what) == 0;
}

static void keep(const char *text)
{
    (void)snprintf(g_keep, sizeof g_keep, "%s", text);
}

static bool same_as_kept(const char *text)
{
    return strcmp(g_keep, text) == 0;
}

static void finding_a_command(void)
{
    const char *r;
    CliCall c = call_as(ADMIN_HERE);
    int n = -1;

    /* The full name, any case, spaces before it; arguments reach the handler without the
     * spaces in front, and with the ones behind (a password may end in a space). */
    run("STATUS");
    CHECK(ran("status(<null>);"));
    run("  status  ");
    CHECK(ran("status(<null>);"));
    run("SEND   01 02 ");
    CHECK(ran("send(01 02 );"));
    CHECK(run("")[0] == '\0' && g_ran[0] == '\0');
    CHECK(run("    ")[0] == '\0' && g_ran[0] == '\0');

    /* STAT is STAT although STATUS starts the same; STATU can only be STATUS. */
    run("STAT");
    CHECK(ran("stat(<null>);"));
    run("statu");
    CHECK(ran("status(<null>);"));
    run("wi sc");
    CHECK(ran("scan(<null>);"));

    /* A start that fits several is listed, across the tables, and nothing runs. One letter is
     * never enough. */
    r = run("ST");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "'ST' fits more than one: STATUS, STAT. Type more of the word."));
    CHECK_EQ(g_ctx_seen, 7); /* the caller's ctx reaches its print function */
    r = run("S");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "Unknown command 'S'."));

    /* A typo is answered with the closest name and not run. */
    r = run("STATSU");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "Unknown command 'STATSU'. Did you mean STATUS? HELP lists the commands."));
    r = run("XYZZY");
    CHECK(has(r, "Unknown command 'XYZZY'. HELP lists the commands."));
    CHECK(!has(r, "Did you mean"));

    /* A one-way command is not run from a short form. */
    r = run("RES");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "Type RESET in full"));
    run("reset");
    CHECK(ran("reset(<null>);"));

    /* A hidden row works by its full name only and is never suggested or listed. An alias is
     * found by its start. */
    run("OLDNAME x");
    CHECK(ran("old(x);"));
    r = run("OLDNA");
    CHECK(g_ran[0] == '\0');
    CHECK(!has(r, "OLDNAME"));
    run("QUI");
    CHECK(ran("exit(<null>);"));

    /* A handler answers through the call it was given. */
    r = run("WHO");
    CHECK(has(r, "you are admin"));

    /* cli_find, the same lookup. */
    CHECK(cli_find(&c, "statu rest", &n) == &CORE_ROWS[0]);
    CHECK_EQ(n, 1);
    CHECK(cli_find(&c, "ST", &n) == NULL);
    CHECK_EQ(n, 2);
    CHECK(cli_find(&c, "NOPE", &n) == NULL);
    CHECK_EQ(n, 0);
    CHECK(cli_find(&c, NULL, NULL) == NULL);
}

static void several_tables_in_one_list(void)
{
    CliCall c = call_as(ADMIN_HERE);
    CliIter it = {0};
    const CliCommand *row;
    char names[256] = "";
    const char *all;

    /* Both tables are searched; a row of the first hides a row of the same name in the
     * second, when run, when listed and when completed. */
    run("EXIT");
    CHECK(ran("exit(<null>);"));
    run("EX");
    CHECK(ran("exit(<null>);")); /* one EXIT, so the short form is not unclear */
    all = help("ALL");
    CHECK(!has(all, "never seen"));

    /* Two tables that use the same heading text are listed under it together, and the heading
     * comes once. */
    CHECK(has(all, "\r\nStart here\r\n"
                   "  STATUS      Health on one screen\r\n"
                   "  WHO         Who is here\r\n"
                   "  EXIT        Leave\r\n"
                   "  SETUP       Guided setup\r\n"
                   "  WIFI        The WiFi network\r\n"));
    CHECK(strstr(strstr(all, "Start here") + 1, "Start here") == NULL);

    /* A table with no headings lists its rows under "Other". */
    CHECK(has(all, "\r\nOther\r\n  NODE"));

    /* The walk TAB completion uses: every row once, in list order, the hidden one and the
     * hidden-by-an-earlier-table one left out, the alias in. */
    while ((row = cli_iter_next(&c, &it)) != NULL)
    {
        (void)snprintf(names + strlen(names), sizeof names - strlen(names), "%s ", row->name);
    }
    CHECK(strcmp(names, "STATUS WHO EXIT QUIT ADDUSER SETUP STAT SEND WIFI REMOTE BAUD TERM RESET "
                        "NODE LIST-FILES FIRMWARE ") == 0);

    /* Adding a table twice changes nothing (it would make the list a ring). */
    cli_set_add(&s_set, &s_app_node, &APP);
    CHECK(s_posted_node.next == &s_last_node);
    CHECK(s_last_node.next == NULL);
    CHECK(s_app_node.next == &s_posted_node);
}

static void sub_commands(void)
{
    const char *r;

    run("WIFI");
    CHECK(ran("wifi(<null>);"));
    run("WIFI JOIN  Home  secret pw ");
    CHECK(ran("join(Home  secret pw );"));
    run("wifi scan");
    CHECK(ran("scan(<null>);"));

    /* A word that is no sub-command: named, with the list, nothing runs. */
    r = run("WIFI BOGUS 1");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "WIFI has no 'BOGUS'. It takes: JOIN, SCAN, PASS, SHOW, CLEAR. "
                 "WIFI ? explains them."));
    r = run("WIFI SCNA");
    CHECK(has(r, "WIFI has no 'SCNA'. Did you mean WIFI SCAN?"));
    r = run("WIFI S");
    CHECK(has(r, "WIFI has no 'S'."));

    /* A one-way sub-command needs its full name too. */
    r = run("WIFI CLE");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "Type CLEAR in full"));
    run("WIFI CLEAR");
    CHECK(ran("clear(<null>);"));

    /* A command that also takes free words: its sub-commands by full name only, anything else
     * to its own handler. A host called "of" is a host, not OFF. */
    run("REMOTE OFF");
    CHECK(ran("off(<null>);"));
    run("REMOTE of 1362");
    CHECK(ran("remote(of 1362);"));
    run("REMOTE 192.168.1.180 10362");
    CHECK(ran("remote(192.168.1.180 10362);"));
}

static void rights(void)
{
    const char *r;
    CliCall user = call_as(0);
    CliIter it = {0};
    const CliCommand *row;
    char names[256] = "";

    /* A row for the administrator does not exist for a user: unknown when typed in full or
     * short, not suggested for a typo, not listed, not walked for TAB. */
    r = run_as(0, "ADDUSER kari");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "Unknown command 'ADDUSER'. HELP lists the commands."));
    r = run_as(0, "ADDUSE");
    CHECK(!has(r, "Did you mean"));
    r = run_as(0, "SE"); /* SEND is the admin's, so SE can only be SETUP: not run here, though */
    CHECK(has(r, "SETUP is for the cable only."));
    CHECK(!has(help_as(0, "ALL"), "ADDUSER"));
    CHECK(!has(help_as(0, "ALL"), "\r\nUsers\r\n")); /* a group with no row left: no heading */
    CHECK(has(help_as(0, "ADDUSER"), "Unknown command"));
    while ((row = cli_iter_next(&user, &it)) != NULL)
    {
        (void)snprintf(names + strlen(names), sizeof names - strlen(names), "%s ", row->name);
    }
    CHECK(strcmp(names, "STATUS WHO EXIT QUIT SETUP STAT WIFI BAUD LIST-FILES FIRMWARE ") == 0);
    CHECK(cli_find(&user, "ADDUSER", NULL) == NULL);
    r = run_as(0, "WHO");
    CHECK(has(r, "you are user"));

    /* The same for a sub-command: a user's WIFI has SCAN only. */
    r = run_as(0, "WIFI JOIN Home pw");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "WIFI has no 'JOIN'. It takes: SCAN. WIFI ? explains them."));
    CHECK(!has(help_as(0, "WIFI"), "WIFI JOIN <name>"));
    run_as(0, "WIFI SCAN");
    CHECK(ran("scan(<null>);"));

    /* A command whose sub-commands are all the administrator's has nothing to list. */
    r = run_as(0, "FIRMWARE SWITCH");
    CHECK(g_ran[0] == '\0');
    CHECK(strcmp(r, "FIRMWARE has no 'SWITCH'.\r\n") == 0);
    run_as(0, "FIRMWARE");
    CHECK(ran("firmware(<null>);"));
    run_as(ADMIN_HERE, "FIRMWARE SWITCH");
    CHECK(ran("switch(<null>);"));

    /* A row for the local console is listed for everybody and explained to everybody, but an
     * administrator somewhere else may not run it. */
    r = run_as(CLI_CALL_ADMIN, "SETUP");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "SETUP is for the cable only."));
    r = run_as(CLI_CALL_ADMIN, "WIFI SHOW");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "WIFI SHOW is for the cable only."));
    r = run_as(CLI_CALL_ADMIN, "TERM anything at all");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "TERM is for the cable only."));
    CHECK(has(run_as(CLI_CALL_ADMIN, "SETUP ?"), "Guided setup"));
    CHECK(has(help_as(CLI_CALL_ADMIN, NULL), "SETUP"));
    run_as(ADMIN_HERE, "WIFI SHOW");
    CHECK(ran("show(<null>);"));
    /* A short form of a local, one-way sub-command reaches nothing either way. */
    r = run_as(ADMIN_HERE, "WIFI SH");
    CHECK(g_ran[0] == '\0');
    CHECK(has(r, "Type SHOW in full"));
}

static void asking_for_help(void)
{
    const char *h;

    /* The short list: only the rows marked short, from every table, the names in one column,
     * the footer. */
    h = help(NULL);
    CHECK(has(h, "TESTGW - the commands you need (HELP ALL lists every one)\r\n"));
    CHECK(has(h, "  STATUS  Health on one screen\r\n"));
    CHECK(has(h, "  EXIT    Leave\r\n"));
    CHECK(has(h, "  SETUP   Guided setup\r\n"));
    CHECK(has(h, "  WIFI    The WiFi network\r\n"));
    CHECK(!has(h, "SEND"));
    CHECK(!has(h, "RESET"));
    CHECK(has(h, "First time: SETUP.\r\nSecond footer line.\r\n"));
    keep(h);
    CHECK(same_as_kept(help("")));
    CHECK(same_as_kept(run("?")));

    /* Every command: under the group headings, a group with no row gets no heading, a hidden
     * row and an alias are not there. The full view makes this the plain HELP. */
    h = help("ALL");
    CHECK(has(h, "TESTGW - every command\r\n"));
    CHECK(has(h, "\r\nUsers\r\n  ADDUSER     Add a user\r\n"));
    CHECK(has(h, "\r\nLine\r\n  STAT        Every counter\r\n  SEND        Send raw bytes\r\n"));
    CHECK(has(h, "\r\nBoard\r\n  RESET       Restart the board\r\n"));
    CHECK(!has(h, "Empty group"));
    CHECK(!has(h, "OLDNAME"));
    CHECK(!has(h, "QUIT"));
    keep(h);
    CHECK(same_as_kept(help("all")));
    CHECK(same_as_kept(help_as(ADMIN_HERE | CLI_CALL_FULL, NULL)));

    /* One command: usage line, summary, long text line by line. All the spellings. */
    h = help("STATUS");
    CHECK(has(h, "STATUS\r\n  Health on one screen\r\n\r\n  Each row ends in OK.\r\n"
                 "  Second line.\r\n"));
    keep(h);
    CHECK(same_as_kept(run("STATUS ?")));
    CHECK(g_ran[0] == '\0'); /* asking for help runs nothing */
    CHECK(same_as_kept(run("STATUS HELP")));
    CHECK(same_as_kept(run("? STATUS")));
    CHECK(same_as_kept(help("statu")));
    CHECK(has(help("SEND"), "SEND <hex bytes>\r\n  Send raw bytes\r\n"));

    /* A command with sub-commands lists them in columns, then its long text. */
    h = help("WIFI");
    CHECK(has(h, "WIFI\r\n  The WiFi network\r\n"));
    CHECK(has(h, "  WIFI JOIN <name> <password>  Connect in one step\r\n"));
    CHECK(has(h, "  WIFI SCAN                    List the networks\r\n"));
    CHECK(has(h, "\r\n  Example: WIFI JOIN Home pw\r\n"));
    keep(h);
    CHECK(same_as_kept(run("WIFI ?")));

    /* A sub-command, both ways. */
    h = help("WIFI JOIN");
    CHECK(has(h, "WIFI JOIN <name> <password>\r\n  Connect in one step\r\n\r\n"
                 "  A name with spaces: SETUP.\r\n"));
    keep(h);
    CHECK(same_as_kept(run("WIFI JOIN ?")));
    CHECK(g_ran[0] == '\0');
    CHECK(has(help("WIFI NOPE"), "WIFI has no 'NOPE'. Here is WIFI:"));

    /* Text as typed: after PASS a "?" is the password, not a question. */
    run("WIFI PASS ?");
    CHECK(ran("pass(?);"));

    /* The run-time part of a command's help, written through the call. */
    CHECK(has(help("BAUD"),
              "BAUD [<bit/s>]\r\n  Line speed\r\n\r\n  the limits of this chip: 983000\r\n"));

    /* Help for what does not exist. */
    CHECK(has(help("STATSU"), "Unknown command 'STATSU'. Did you mean STATUS?"));
    CHECK(has(help("ST"), "'ST' fits more than one"));
}

static void a_list_with_no_short_rows(void)
{
    /* A program that marks no row has one view only: plain HELP lists everything. */
    static const CliCommand ROWS[] = {{"ONE", 0, 0, "", "The first", NULL, NULL, NULL, NULL},
                                      {"TWO", 0, 0, "", "The second", NULL, NULL, NULL, NULL},
                                      CLI_END};
    static const CliTable T = {ROWS, NULL, false};
    CliSet set;
    CliNode node;
    CliCall c = {&set, NULL, say, 0, NULL};

    cli_set_init(&set, "PLAIN", NULL, NULL);
    cli_set_add(&set, &node, &T);
    g_out[0] = '\0';
    cli_help(&c, NULL);
    CHECK(has(g_out, "PLAIN - every command\r\n"));
    CHECK(has(g_out, "  ONE  The first\r\n  TWO  The second\r\n"));
    CHECK_EQ(g_ctx_seen, -1);
}

static void finding_without_running(void)
{
    CliCall c = call_as(ADMIN_HERE);
    CliMatch m;

    /* A caller that runs commands somewhere else: found, rights checked, nothing run. */
    g_out[0] = '\0';
    g_ran[0] = '\0';
    CHECK_EQ(cli_resolve(&c, "wifi join Home pw", &m), CLI_FOUND);
    CHECK(m.table == &APP);
    CHECK(m.command == &APP_ROWS[3]);
    CHECK(m.row == &WIFI_SUBS[0]);
    CHECK(strcmp(m.args, "Home pw") == 0);
    CHECK(g_ran[0] == '\0' && g_out[0] == '\0');
    CHECK(cli_invoke(&c, &m));
    CHECK(ran("join(Home pw);"));

    /* Help and refusals are answered at once; an unknown line writes NOTHING until the caller
     * asks for it, so it can try the line another way first. */
    CHECK_EQ(cli_resolve(&c, "WIFI ?", &m), CLI_ANSWERED);
    CHECK(has(g_out, "The WiFi network"));
    g_out[0] = '\0';
    CHECK_EQ(cli_resolve(&c, "210", &m), CLI_UNKNOWN);
    CHECK(g_out[0] == '\0');
    cli_unknown(&c, "210");
    CHECK(has(g_out, "Unknown command '210'."));
    g_out[0] = '\0';
    CHECK_EQ(cli_resolve(&c, "ST", &m), CLI_UNKNOWN);
    CHECK(g_out[0] == '\0');
    cli_unknown(&c, "ST");
    CHECK(has(g_out, "fits more than one"));
    CHECK_EQ(cli_resolve(&c, "   ", &m), CLI_EMPTY);

    /* A row with no handler, and a row of a posted table, are found but not run here. */
    g_ran[0] = '\0';
    CHECK_EQ(cli_resolve(&c, "LIST-FILES D100", &m), CLI_FOUND);
    CHECK(m.row == &POSTED_ROWS[1]);
    CHECK(!cli_invoke(&c, &m));
    CHECK_EQ(cli_resolve(&c, "NODE 5", &m), CLI_FOUND);
    CHECK(m.table == &POSTED);
    CHECK(!cli_invoke(&c, &m));
    CHECK(g_ran[0] == '\0');
    /* cli_run() is where a posted row runs. */
    CHECK_EQ(cli_run(&c, "NODE 5"), CLI_FOUND);
    CHECK(ran("node(5);"));
}

static void helpers(void)
{
    CliCall c = call_as(0);
    CliMatch m;
    CliIter it = {0};

    CHECK_EQ(cli_on_off("ON"), 1);
    CHECK_EQ(cli_on_off("on  "), 1);
    CHECK_EQ(cli_on_off("Off"), 0);
    CHECK_EQ(cli_on_off(NULL), -1);
    CHECK_EQ(cli_on_off("   "), -1);
    CHECK_EQ(cli_on_off("MAYBE"), -2);
    CHECK_EQ(cli_on_off("ON X"), -2);
    CHECK_EQ(cli_on_off("ONE"), -2);

    g_out[0] = '\0';
    cli_heading(&c, "Line");
    cli_field(&c, "Bytes received", "%u of %d", 12u, 40);
    CHECK(strcmp(g_out, "Line\r\n  Bytes received               12 of 40\r\n") == 0);

    /* Nothing to print to, nothing to read: no crash. */
    c.print = NULL;
    (void)cli_run(&c, "STATUS ?");
    CHECK_EQ(cli_run(NULL, "STATUS"), CLI_EMPTY);
    CHECK_EQ(cli_run(&c, NULL), CLI_EMPTY);
    CHECK_EQ(cli_resolve(&c, "STATUS", NULL), CLI_EMPTY);
    CHECK(!cli_invoke(&c, NULL));
    memset(&m, 0, sizeof m);
    CHECK(!cli_invoke(&c, &m));
    cli_help(NULL, NULL);
    cli_unknown(NULL, "x");
    cli_heading(NULL, "x");
    cli_field(NULL, "x", "y");
    cli_printf(NULL, "x");
    CHECK(cli_iter_next(NULL, &it) == NULL);
    cli_set_add(NULL, NULL, NULL);
    cli_set_init(NULL, NULL, NULL, NULL);
}

/* A line that was not carried out is marked, so a program that sent it need not read the
 * words: by the engine for its own refusals, by a handler for its own. */
static void h_picky(const CliCall *call, const char *args)
{
    if (args == NULL || strcmp(args, "RIGHT") != 0)
    {
        cli_printf(call, "PICKY wants RIGHT.\r\n");
        cli_fail(call);
        return;
    }
    cli_printf(call, "done\r\n");
}

static void a_line_that_failed_is_marked(void)
{
    static const CliCommand SUBS[] = {
        {"DEEP", 0, 0, "", "A sub-command", NULL, h_picky, NULL, NULL},
        {"DEAL", 0, 0, "", "Starts like DEEP", NULL, h_picky, NULL, NULL},
        CLI_END};
    static const CliCommand ROWS[] = {
        {"PICKY", 0, 0, "RIGHT", "Wants one word", NULL, h_picky, NULL, NULL},
        {"PARENT", 0, 0, "", "Has a sub-command", NULL, NULL, SUBS, NULL},
        {"ERASE", 0, CLI_EXACT, "", "Cannot be undone", NULL, h_picky, NULL, NULL},
        {"ERUPT", 0, 0, "", "Starts like ERASE", NULL, h_picky, NULL, NULL},
        CLI_END};
    static const CliTable T = {ROWS, NULL, false};
    static const struct
    {
        const char *line;
        bool failed;
    } CASES[] = {
        {"PICKY RIGHT", false}, /* carried out */
        {"PICKY WRONG", true},  /* the handler refused */
        {"PICKY", true},
        {"picky RIGHT", false}, /* the command in any case; the argument is the handler's */
        {"NOSUCH", true},       /* no command fits */
        {"ER", true},           /* two commands fit */
        {"ERAS", true},         /* must be typed in full */
        {"ERASE RIGHT", false},
        {"PARENT NOSUCH", true}, /* no such sub-command */
        {"PARENT DE", true},     /* two sub-commands fit */
        {"PARENT DEEP RIGHT", false},
        {"PARENT DEEP", true},
        {"HELP", true}, /* this list has no HELP row: an unknown command */
        {"?", false},   /* asking is not failing */
        {"? PICKY", false},
        {"PICKY ?", false},
        {"? NOSUCH", true}, /* help for a command that does not exist */
        {"? PARENT NOSUCH", true},
        {"", false},
        {"   ", false},
    };
    CliSet set;
    CliNode node;
    bool failed = false;
    CliCall c = {&set, NULL, say, 0, &failed};
    CliCall quiet = {&set, NULL, say, 0, NULL};

    cli_set_init(&set, "MARKS", NULL, NULL);
    cli_set_add(&set, &node, &T);
    for (size_t i = 0; i < sizeof CASES / sizeof CASES[0]; i++)
    {
        bool want = CASES[i].failed;

        failed = false;
        g_out[0] = '\0';
        (void)cli_run(&c, CASES[i].line);
        if (failed != want)
        {
            printf("  line '%s': failed=%d, expected %d (%s)\n", CASES[i].line, (int)failed,
                   (int)want, g_out);
        }
        CHECK(failed == want);
    }
    /* The mark is only ever set, never cleared: the caller clears it before the line. */
    failed = true;
    (void)cli_run(&c, "PICKY RIGHT");
    CHECK(failed);
    /* Nobody asks: nothing is written anywhere, the line runs as before. */
    g_out[0] = '\0';
    (void)cli_run(&quiet, "PICKY WRONG");
    CHECK(has(g_out, "PICKY wants RIGHT."));
    cli_fail(&quiet);
    cli_fail(NULL);
    /* cli_help() on its own marks an unknown name too. */
    failed = false;
    cli_help(&c, "NOSUCH");
    CHECK(failed);
    failed = false;
    cli_help(&c, "PICKY");
    CHECK(!failed);
    cli_help(&c, NULL);
    CHECK(!failed);
}

int main(void)
{
    printf("[cli]\n");
    cli_set_init(&s_set, "TESTGW", "First time: SETUP.\nSecond footer line.", "the cable");
    cli_set_add(&s_set, &s_core_node, &CORE);
    cli_set_add(&s_set, &s_app_node, &APP);
    cli_set_add(&s_set, &s_posted_node, &POSTED);
    cli_set_add(&s_set, &s_last_node, &LAST);
    finding_a_command();
    several_tables_in_one_list();
    sub_commands();
    rights();
    asking_for_help();
    a_list_with_no_short_rows();
    finding_without_running();
    helpers();
    a_line_that_failed_is_marked();
    TEST_DONE();
}

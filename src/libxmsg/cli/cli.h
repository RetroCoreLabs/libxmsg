/*
 * cli.h - one command engine for every text console: tables of commands in, parsing, help and
 * running out.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * A program describes its commands as rows of a table (CliCommand): the word, who may use it,
 * what follows it, one line of summary, the long help, the function that runs it, and its
 * sub-commands. Each part of a program has a table of its own and adds it to a linked list
 * (CliSet). This file is the one piece of code that reads that list. No dispatch code and no
 * help text is written by hand anywhere else: a new command is one function and one row.
 *
 * Who uses it: the libxmsg console (console/console.h: CONNECT, LIST, WHO, USERS ...), the
 * XMSGGW firmware (its gateway and file commands are added to the console's list) and the
 * HDLCGW firmware (a list of one table, no console core).
 *
 * What the engine does for every list (Ronny, 2026-12-22):
 *   - HELP               the short list (rows marked CLI_SHORT), or every command by group in
 *                        the full view (CLI_CALL_FULL) or when no row is marked
 *   - HELP ALL           every command, under group headings
 *   - HELP <command>     what one command takes, its sub-commands and its long text; also
 *     <command> ?        HELP WIFI JOIN and WIFI JOIN ?
 *   - ?                  the same as HELP
 *   - a command may be shortened to any start of its name (two characters or more) that fits
 *     one command only. When it fits several the engine LISTS them (Cisco IOS only says
 *     "ambiguous"; Junos lists).
 *   - a typo gets "Did you mean ...?" (never run, only suggested)
 *   - a row marked CLI_EXACT (RESET, DELUSER) must be typed in full, so a shortened word never
 *     does something that cannot be undone
 *   - a row marked CLI_ADMIN does not exist for an ordinary user: not listed, not completed,
 *     and typing it is an unknown command, the same as a word that is no command at all
 *   - a row marked CLI_LOCAL is listed for everybody but runs on the local console only (the
 *     USB cable): it shows a password, or it asks questions
 *   - TAB completion reads the same rows (cli_iter_next)
 *
 * Several tables in one list: they are searched in the order they were added, and a row hides
 * a later row of the same name. So the console's own HELP, INFO and EXIT win over a firmware
 * table that also has them for its other way in.
 *
 * Running in another task: cli_resolve() finds the command, checks the rights and answers every
 * request for help, and stops there; cli_invoke() runs the handler. A caller that must run a
 * command somewhere else (XMSGGW: the telnet task finds it, the console task runs it) calls the
 * first, carries the line over, and calls cli_run() there.
 *
 * Memory: the tables are const (flash on the ESP32). A list costs one CliSet and one CliNode
 * per table, a few bytes each, supplied by the caller. Nothing is allocated. The engine keeps
 * no state of its own, so it may be used from several tasks at once as long as a list is not
 * changed while it is read.
 */
#ifndef XMSG_CLI_H
#define XMSG_CLI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

struct CliCall;

/**
 * @brief The function that runs one command or sub-command.
 * @param call  Who asks and where the answer goes (cli_printf); call->ctx is the caller's own.
 * @param args  The rest of the line with leading spaces removed, or NULL when nothing follows.
 *              Trailing spaces are kept: they can belong to a WiFi password.
 */
typedef void (*CliHandler)(const struct CliCall *call, const char *args);

/**
 * @brief Where the engine's text goes. The text carries its own CR LF.
 * @param ctx   CliCall.ctx.
 * @param text  Zero-terminated text.
 */
typedef void (*CliPrint)(void *ctx, const char *text);

/** Row flags (CliCommand.flags). */
#define CLI_SHORT 0x0001u /**< listed by HELP in the short view (what a newcomer needs) */
#define CLI_HIDDEN                                                                                 \
    0x0002u               /**< works when typed in full, never listed or completed by its start
                                (an old spelling scripts send) */
#define CLI_EXACT 0x0004u /**< must be typed in full: it cannot be undone (RESET, DELUSER) */
#define CLI_FREE                                                                                   \
    0x0008u /**< has sub-commands AND takes other words: a word that is no
                                sub-command goes to the handler (REMOTE <host> <port>), and the
                                sub-commands are matched by full name only */
#define CLI_LITERAL                                                                                \
    0x0010u               /**< the arguments are text as typed (a password): a lone "?" or
                                 "HELP" after it is an argument, not a request for help */
#define CLI_ADMIN 0x0020u /**< for the administrator: does not exist for anybody else */
#define CLI_LOCAL 0x0040u /**< runs on the local console only (CLI_CALL_LOCAL) */
#define CLI_ALIAS                                                                                  \
    0x0080u /**< another word for a command listed elsewhere (QUIT for EXIT):
                                 not listed, but found by its start and completed by TAB */

/** One row of a command table: a command, or a sub-command of one. */
typedef struct CliCommand
{
    const char *name;    /**< the word, upper case; NULL ends a table */
    uint8_t group;       /**< index into CliTable.groups (top-level rows only) */
    uint16_t flags;      /**< CLI_* row flags */
    const char *args;    /**< what follows the name, "<bit/s>|MAX|DEFAULT", or "" */
    const char *summary; /**< one line, what it does, plain words */
    const char *detail;  /**< more lines for HELP <command>, '\n' between them, or NULL */
    CliHandler handler;  /**< what runs it. NULL: the caller of cli_resolve() runs it its own
                              way (cli_invoke() returns false) */
    const struct CliCommand *subs; /**< sub-commands, ended by a row with name NULL, or NULL */
    /** Prints help that needs numbers known only at run time (the speed limits of this chip),
     *  with cli_printf(). It may run in any task. NULL: none. */
    void (*explain)(const struct CliCall *call);
} CliCommand;

/** The end row of a table of CliCommand. */
#define CLI_END {NULL, 0, 0, NULL, NULL, NULL, NULL, NULL, NULL}

/** One part of a program's commands. */
typedef struct CliTable
{
    const CliCommand *commands; /**< the rows, ended by CLI_END */
    const char *const *groups;  /**< group headings for the full list, ended by NULL. Tables
                                     that use the same heading text are listed under it
                                     together. NULL: every row goes under "Other". */
    bool posted; /**< the caller of cli_resolve() does not run these rows in its own task: it
                      carries the line to another one, which calls cli_run() (cli_invoke()
                      returns false for them) */
} CliTable;

/** A table's place in a list. The caller supplies the storage; it must outlive the list. */
typedef struct CliNode
{
    const CliTable *table;
    struct CliNode *next;
} CliNode;

/** A program's commands: the linked list of its tables, and the words around its help. */
typedef struct CliSet
{
    const char *title;        /**< "HDLCGW": heads the help */
    const char *short_footer; /**< last lines of the short HELP, '\n' between them, or NULL */
    const char *local_name;   /**< what the local console is called in a refusal: "the USB
                                   console". NULL: "the local console" */
    CliNode *first;
} CliSet;

/** Who asks (CliCall.rights). */
#define CLI_CALL_ADMIN 0x01u /**< the administrator: CLI_ADMIN rows exist */
#define CLI_CALL_LOCAL 0x02u /**< on the local console: CLI_LOCAL rows run */
#define CLI_CALL_FULL                                                                              \
    0x04u /**< the full view: plain HELP lists every command, and handlers
                                  may show more */

/** One use of a list: who asks, and where the answer goes. Cheap: build it on the stack. */
typedef struct CliCall
{
    const CliSet *set;
    void *ctx;      /**< the caller's own: given to `print`, and read by its handlers */
    CliPrint print; /**< where text goes; NULL: nowhere */
    uint8_t rights; /**< CLI_CALL_* */
    bool *failed;   /**< set to true when the line is not carried out (cli_fail()); the caller
                         clears it before the line. NULL: nobody wants to know */
} CliCall;

/** What cli_resolve() found. */
typedef enum CliStatus
{
    CLI_EMPTY = 0, /**< nothing typed */
    CLI_ANSWERED,  /**< the engine wrote the answer itself: help, a refusal, an unknown
                        sub-command. Nothing is left to do. */
    CLI_UNKNOWN,   /**< no command fits, or several do. NOTHING was written: the caller may try
                        the line another way first, then calls cli_unknown(). */
    CLI_FOUND      /**< a command to run: see CliMatch */
} CliStatus;

/** A command found by cli_resolve(). */
typedef struct CliMatch
{
    const CliTable *table;     /**< the table the command is in */
    const CliCommand *command; /**< the top-level row */
    const CliCommand *row;     /**< the row to run: `command`, or the sub-command found under
                                    it */
    const char *args;          /**< what follows it in the line (a pointer into the line), or
                                    NULL */
} CliMatch;

/** A walk over the commands a caller sees (cli_iter_next). Start it with all zeroes. */
typedef struct CliIter
{
    const CliNode *node;
    size_t index;
    bool started;
} CliIter;

/**
 * @brief Make an empty list.
 * @param set          The list.
 * @param title        Heads the help; not copied.
 * @param short_footer Last lines of the short HELP, or NULL; not copied.
 * @param local_name   What the local console is called, or NULL; not copied.
 */
void cli_set_init(CliSet *set, const char *title, const char *short_footer, const char *local_name);

/**
 * @brief Add a table at the END of a list. Earlier tables are searched first, and their rows
 *        hide later rows of the same name.
 * @param set   The list.
 * @param node  Storage for the table's place in the list, the caller's; it must outlive the
 *              list and be in no other list.
 * @param table The table; not copied.
 */
void cli_set_add(CliSet *set, CliNode *node, const CliTable *table);

/**
 * @brief Read one line: find the command and its sub-command, check the rights, and answer a
 *        request for help. Runs nothing.
 * @param call  Who asks.
 * @param line  The line as typed, zero-terminated. Not changed.
 * @param match Receives the command for CLI_FOUND.
 * @return See CliStatus.
 */
CliStatus cli_resolve(const CliCall *call, const char *line, CliMatch *match);

/**
 * @brief Run what cli_resolve() found.
 * @param call  Who asks.
 * @param match The command.
 * @return true when its handler ran; false when the row has none or its table is `posted`:
 *         the caller runs it its own way.
 */
bool cli_invoke(const CliCall *call, const CliMatch *match);

/**
 * @brief Write the answer to a line cli_resolve() called CLI_UNKNOWN: the commands a short
 *        form fits, or "Unknown command" with the closest name.
 * @param call Who asks.
 * @param line The same line.
 */
void cli_unknown(const CliCall *call, const char *line);

/**
 * @brief Read and run one line in this task: cli_resolve(), then the handler, or the answer
 *        for an unknown line. A row with no handler does nothing.
 * @param call Who asks.
 * @param line The line as typed.
 * @return What cli_resolve() said.
 */
CliStatus cli_run(const CliCall *call, const char *line);

/**
 * @brief Write help: the list, or one command.
 * @param call Who asks.
 * @param args NULL or empty: the short list, or every command in the full view. "ALL": every
 *             command. Else the words of a command and its sub-command ("WIFI JOIN").
 */
void cli_help(const CliCall *call, const char *args);

/**
 * @brief Find a top-level command the way cli_resolve() does: the full name in any case, or a
 *        start of it (two characters or more) that fits one command only.
 * @param call    Who asks (rows the caller does not see are not found).
 * @param word    The word; it ends at a space or at the end of the text.
 * @param matches Receives how many commands the word fits (0, 1, or more); may be NULL.
 * @return The row when exactly one fits, else NULL.
 */
const CliCommand *cli_find(const CliCall *call, const char *word, int *matches);

/**
 * @brief The next top-level command the caller sees, in list order, for TAB completion: rows
 *        hidden by an earlier one, CLI_HIDDEN rows and rows the caller's rights do not show
 *        are left out.
 * @param call Who asks.
 * @param it   The walk; all zeroes to start.
 * @return The row, or NULL at the end.
 */
const CliCommand *cli_iter_next(const CliCall *call, CliIter *it);

/**
 * @brief Say that the line was NOT carried out: a wrong argument, something refused, a thing
 *        that did not work. A handler calls it next to the text that tells the person why; the
 *        engine calls it itself for a line no command fits, a sub-command a command does not
 *        have, and a command that must be typed in full. A program that sent the line then
 *        knows the outcome without reading the words (the gateways put it in the reply
 *        frame's error flag). Asking for help is not a failure.
 * @param call Who asks; nothing happens when its `failed` is NULL.
 */
void cli_fail(const CliCall *call);

/**
 * @brief Write printf text to the caller (at most 255 bytes a call; longer text is cut).
 * @param call Who asks.
 * @param fmt  printf format, then its arguments.
 */
void cli_printf(const CliCall *call, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/**
 * @brief Read ON or OFF, any case, spaces after it allowed.
 * @param args The argument text, or NULL.
 * @return 1 ON, 0 OFF, -1 nothing was given (NULL or only spaces), -2 something else.
 */
int cli_on_off(const char *args);

/**
 * @brief Write a heading line for a block of cli_field() lines.
 * @param call  Who asks.
 * @param title The heading, for example "Line".
 */
void cli_heading(const CliCall *call, const char *title);

/**
 * @brief Write one "  label                    value" line: the label padded to a fixed column
 *        so a block of them lines up.
 * @param call  Who asks.
 * @param label What the value is, plain words.
 * @param fmt   printf format of the value, then its arguments.
 */
void cli_field(const CliCall *call, const char *label, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#ifdef __cplusplus
}
#endif

#endif /* XMSG_CLI_H */

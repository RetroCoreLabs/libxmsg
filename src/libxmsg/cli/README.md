# Cli

The command engine: one table of commands in, a command line out. The console of a gateway is built
on it, and a program without a console (a firmware's own text commands) can use it alone.

| File | What it does |
|---|---|
| [`cli.h`](cli.h), [`cli.c`](cli.c) | Find a command, check the caller's rights, run it, write every kind of help. |

## What it does

A program describes its commands as rows of a table: name, group, arguments, a one-line summary,
the long help, the function that runs it, and its sub-commands. From the rows alone the engine gives:

- `HELP` (a short list of the commands a newcomer needs), `HELP ALL` (every command, under group
  headings) and `HELP <command>` or `<command> ?` (one command, its sub-commands, an example);
- shortened words: a command may be typed as any start that fits only one (`STATU`); a start that
  fits several is answered with the list of them;
- a wrong word answered with the closest one ("Did you mean STATUS?"), and a wrong sub-command with
  the ones the command takes;
- rights, as marks on the rows: a row for the administrator does not exist for anybody else, a row
  for the local console is listed for all and runs only there, and a row that cannot be undone must
  be typed in full;
- the outcome as a mark, for a program that sent the line: `cli_fail` in a handler says the line
  was not carried out, and the engine says so itself for a line no command fits (`CliCall.failed`).
  The caller need not read the words of the answer.

## Several tables in one list

Tables are joined in a linked list (`CliSet`, `cli_set_add`). Each part of a program brings its own
table and adds it; the engine treats the list as one command list. A row of a table added earlier
hides a row of the same name in a later table. Groups with the same heading are listed together.

A table can be marked `posted`: the engine finds its rows, checks the rights and writes their help,
and the caller runs the command somewhere else (another task, a queue). `cli_resolve` and
`cli_invoke` are the two halves; `cli_run` does both for a program with one task.

## A small example

```c
static void cmd_status(const CliCall *call, const char *args)
{
    (void)args;
    cli_printf(call, "All well.\r\n");
}

static const char *const GROUPS[] = {"Start here", NULL};
static const CliCommand ROWS[] = {
    {"STATUS", 0, CLI_SHORT, "", "Health on one screen", NULL, cmd_status, NULL, NULL},
    CLI_END};
static const CliTable TABLE = {ROWS, GROUPS, false};
static CliNode node;
static CliSet set;

static void print(void *ctx, const char *text) { (void)ctx; fputs(text, stdout); }

void setup(void)
{
    cli_set_init(&set, "MYBOX", NULL, NULL);
    cli_set_add(&set, &node, &TABLE);
}

void line_typed(const char *line)
{
    CliCall call = {&set, NULL, print, CLI_CALL_ADMIN | CLI_CALL_LOCAL, NULL};
    (void)cli_run(&call, line);
}
```

The engine keeps no state and allocates nothing: the tables are constants, and a place in the list
is two pointers the program owns.

[Back to the repository README](../../../README.md)

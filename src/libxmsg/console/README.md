# Console

The login and command line, the same however a user arrives (telnet, USB, CONNECT-TO).

| File | What it does |
|---|---|
| [`console.h`](console.h), [`console.c`](console.c) | The command line. |
| [`console_tad.h`](console_tad.h), [`console_tad.c`](console_tad.c) | A SINTRAN caller (CONNECT-TO) as a console line. |

The commands are rows of tables worked by the [command engine](../cli/README.md). The console
brings its own table (CONNECT, LIST, WHO, INFO, HELP, ADVANCED, EXIT, the user commands) and a
program adds its tables after it with `console_host_add_commands`. A row with no function, and
every row of a table marked `posted`, is handed to the program's own `command` service to run.
A row's function whose answer arrives later (a file list fetched from another machine) calls
`console_command_begin`: the prompt waits, more text goes out with `console_command_text`, the
escape key stops it, and `console_command_done` brings the prompt back.
Each user has their own view: `ADVANCED ON` makes plain `HELP` list every command.

[Back to the repository README](../../../README.md)

# Terminal helpers

For a command line reached over telnet or a serial port.

| File | What it does |
|---|---|
| [`term_telnet.h`](term_telnet.h), [`term_telnet.c`](term_telnet.c) | The telnet part: options and byte doubling. |
| [`term_line.h`](term_line.h), [`term_line.c`](term_line.c) | A small line editor and the command words. |
| [`term_escape.h`](term_escape.h), [`term_escape.c`](term_escape.c) | Telling the ESC key from the start of a key sequence. |
| [`term_keyseq.h`](term_keyseq.h), [`term_keyseq.c`](term_keyseq.c) | Gathering a function key's whole sequence. |
| [`term_report.h`](term_report.h), [`term_report.c`](term_report.c) | The text of the WHO and INFO commands. |

[Back to the repository README](../../../README.md)

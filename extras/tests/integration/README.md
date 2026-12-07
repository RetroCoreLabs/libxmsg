# Integration tests

They need a running nd100x with `--hdlc=1:PORT` and `ND100X_HDLC_HOST` set; without it they report SKIPPED.

| Test | What it checks |
|---|---|
| [`test_nd100x_lapb.c`](test_nd100x_lapb.c) | Brings the link up and holds it. |
| [`test_nd100x_tad.c`](test_nd100x_tad.c) | Logs in through a terminal session, lists files, logs out. |
| [`test_nd100x_fa.c`](test_nd100x_fa.c) | Reads one file with the file client. |
| [`nd100x_line.h`](nd100x_line.h) | What they share. |

[Back to the repository README](../../../README.md)

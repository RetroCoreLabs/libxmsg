# File access (FA)

Both sides of COSMOS file access.

| File | What it does |
|---|---|
| [`fa_client.h`](fa_client.h), [`fa_client.c`](fa_client.c) | The client: read, write, list, statistics, cancel. Runs on a libxmsg node (`cosmos::client`). |
| [`fa_server.h`](fa_server.h), [`fa_server.c`](fa_server.c) | The server: answers a SINTRAN client's reserve, open, read, write, close, file information and directory walk. Knows no carrier and opens no files; the program supplies both (`cosmos::server`). |
| [`fa_server_xmsg.h`](fa_server_xmsg.h), [`fa_server_xmsg.c`](fa_server_xmsg.c) | The server on a libxmsg node: takes the `*FA-SERVER` letters, gives each conversation its own session port, sends the server's messages (`cosmos::server_xmsg`). |
| [`fa_envelope.h`](fa_envelope.h), [`fa_envelope.c`](fa_envelope.c) | The 8-byte head of every message and its counters. |
| [`fa_requests.h`](fa_requests.h), [`fa_requests.c`](fa_requests.c) | Building what a client sends. |
| [`fa_replies.h`](fa_replies.h), [`fa_replies.c`](fa_replies.c) | Reading what a server sends back (the server reads requests with the same parser: they have the same shape). |
| [`fa_text.h`](fa_text.h), [`fa_text.c`](fa_text.c) | File names, access letters and dates as text. |

[Back to the repository README](../../../README.md)

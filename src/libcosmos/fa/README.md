# File access (FA)

The client side of COSMOS file access.

| File | What it does |
|---|---|
| [`fa_client.h`](fa_client.h), [`fa_client.c`](fa_client.c) | The client: read, write, list, statistics, cancel. |
| [`fa_envelope.h`](fa_envelope.h), [`fa_envelope.c`](fa_envelope.c) | The 8-byte head of every message and its counters. |
| [`fa_requests.h`](fa_requests.h), [`fa_requests.c`](fa_requests.c) | Building what a client sends. |
| [`fa_replies.h`](fa_replies.h), [`fa_replies.c`](fa_replies.c) | Reading what a server sends back. |
| [`fa_text.h`](fa_text.h), [`fa_text.c`](fa_text.c) | File names, access letters and dates as text. |

[Back to the repository README](../../../README.md)

# XROUT: names and routes

Reaching a named service on another machine, and reading or answering its name and routing tables.

| File | What it does |
|---|---|
| [`xrout_letter.h`](xrout_letter.h), [`xrout_letter.c`](xrout_letter.c) | The letter to a named service, and its answer. |
| [`xrout_name.h`](xrout_name.h), [`xrout_name.c`](xrout_name.c) | "Get next name": the name table (XSGNI). |
| [`xrout_names_walk.h`](xrout_names_walk.h), [`xrout_names_walk.c`](xrout_names_walk.c) | Reading a remote name table. |
| [`xrout_route.h`](xrout_route.h), [`xrout_route.c`](xrout_route.c) | "Get routing info" (XSGSY): the routing table. |
| [`xrout_walk.h`](xrout_walk.h), [`xrout_walk.c`](xrout_walk.c) | Reading a host's routing table. |

[Back to the repository README](../../../README.md)

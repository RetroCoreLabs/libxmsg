# TAD: terminal sessions

What SINTRAN's CONNECT-TO uses. Open gap: B1 in [Current limitations](../../../README.md#current-limitations).

| File | What it does |
|---|---|
| [`tad_asker.h`](tad_asker.h), [`tad_asker.c`](tad_asker.c) | A session to a SINTRAN host: the side that types. |
| [`tad_responder.h`](tad_responder.h), [`tad_responder.c`](tad_responder.c) | A session from a SINTRAN machine: the side that answers. |
| [`tad_codec.h`](tad_codec.h), [`tad_codec.c`](tad_codec.c) | The chain of TAD messages inside a data frame. |

[Back to the repository README](../../../README.md)

# Tools

Run from the repository root with Python 3.

| File | What it does |
|---|---|
| [`regen.py`](regen.py) | Regenerates `src/libxmsg/gen/`; `--check` is run by CI. |
| [`gen_docs.py`](gen_docs.py) | Writes the documentation site pages. |
| [`check-docs.py`](check-docs.py), [`check-docs.json`](check-docs.json) | The documentation checker and its waivers (none). |
| [`gen_tad_vectors.py`](gen_tad_vectors.py) | Writes the terminal session test data from a capture. |
| [`check_tad_reply_rule.py`](check_tad_reply_rule.py) | Checks the terminal reply rule against captured sessions. |
| [`gen_diagrams.py`](gen_diagrams.py) | Draws the library pictures in `extras/assets`; `--check` fails when a file differs. |
| [`trace_decode.py`](trace_decode.py) | Reads a raw line trace written by the live tests (`ND100X_TRACE_FILE`): `frames` lists the frames, `acks` lists the short acknowledgements. |

[Back to the repository README](../../README.md)

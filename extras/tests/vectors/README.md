# Captured traffic

Messages captured between SINTRAN machines, used by the replay tests.

| File | What it does |
|---|---|
| [`tad_connect_d100_d102.h`](tad_connect_d100_d102.h) | One whole terminal session. |
| [`fa_read_d100_d102.h`](fa_read_d100_d102.h) | One file read. |
| [`fa_write_d100_d102.h`](fa_write_d100_d102.h) | One file write. |
| [`fa_list_d100_d102.h`](fa_list_d100_d102.h) | One file listing. |
| [`fa_stat_d102_d100.h`](fa_stat_d102_d100.h) | One file statistics. |
| [`fa_open_error_d100_d102.h`](fa_open_error_d100_d102.h) | A refused open. |
| [`fa_vector_event.h`](fa_vector_event.h) | The shape of one captured message. |
| [`ndeth_read_d100_d102.h`](ndeth_read_d100_d102.h) | The Ethernet frames of the same file read, whole (made by [`gen_ndeth_read.py`](gen_ndeth_read.py)). |

[Back to the repository README](../../../README.md)

# libhdlc on the ESP32-S2

Sends and receives the synchronous HDLC line with the chip's SPI units. Built only for the ESP32-S2.

| File | What it does |
|---|---|
| [`spi_tx_task.h`](spi_tx_task.h), [`spi_tx_task.c`](spi_tx_task.c) | Transmit half of the line. |
| [`spi_rx_task.h`](spi_rx_task.h), [`spi_rx_task.c`](spi_rx_task.c) | Receive half of the line. |
| [`line_log.h`](line_log.h), [`line_log.c`](line_log.c) | Where the line tasks send their error text. |

[Back to the repository README](../../../README.md)

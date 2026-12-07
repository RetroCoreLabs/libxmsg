/*
 * xmsg_time.h - how long since a moment, on the program's millisecond clock.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Ronny Hansen
 *
 * Every timer in the library takes `now_ms` from the program: a 32-bit millisecond count that
 * wraps after about 49 days. Two things must not break a timer:
 *  - the wrap itself: the difference is taken modulo 2^32, so a timer that runs across it is
 *    still right;
 *  - a time a little OLDER than the one a timer was started with. A program may read its clock
 *    more than once in one pass (one reading for typed input, an earlier one for the tick), so
 *    a tick can come 1 ms "before" the send. Measured 2026-12-07 with host_tad_telnet (repository
 *    new-planc, docs/measurements/tad-del-keys-2026-12-07.md, case F): an unsigned difference
 *    read that as about 49 days and failed a TAD session 11 ms after the frame left.
 * So a difference that is negative as a signed 32-bit number counts as no time passed. The cost:
 * a timer cannot measure more than about 24.8 days, far above any timeout in the library. The
 * node's own timers already worked this way (xmsg_node.c, resync and settle).
 */
#ifndef XMSG_TIME_H
#define XMSG_TIME_H

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/**
 * @brief Milliseconds from `since_ms` to `now_ms`.
 * @param now_ms   The current time.
 * @param since_ms When the timer started.
 * @return The time passed; 0 when `now_ms` is earlier than `since_ms`.
 */
static inline uint32_t xmsg_elapsed_ms(uint32_t now_ms, uint32_t since_ms)
{
    uint32_t diff = now_ms - since_ms;
    return (diff > 0x7FFFFFFFu) ? 0u : diff;
}

#ifdef __cplusplus
}
#endif

#endif /* XMSG_TIME_H */

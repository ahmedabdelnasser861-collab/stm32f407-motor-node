/*
 * Logging front end.
 *
 * Before the scheduler starts (and from fault handlers) lines go straight
 * to SWO. Once tasks run, log_printf() only formats the line and queues
 * it; the low-priority "log" task does the slow SWO output, so logging
 * never delays the motor or CAN tasks. If the queue is full the line is
 * dropped and counted.
 */
#ifndef LOG_H
#define LOG_H

#include <stdint.h>

#define LOG_LINE_MAX   100u  /* characters per line, excluding timestamp */
#define LOG_QUEUE_LEN  24u

void log_init(void);  /* create the queue; call before the scheduler starts */

void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* Synchronous; for boot and fatal paths. Never call from an ISR that can
 * interrupt another log_direct (lines could interleave). */
void log_direct(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

uint32_t log_dropped(void);

void log_task(void *arg);

#endif /* LOG_H */

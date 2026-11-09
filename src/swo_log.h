#ifndef SWO_LOG_H
#define SWO_LOG_H

#include <stdint.h>

/* Configure TPIU/ITM for asynchronous NRZ SWO on PB3, stimulus port 0.
 * Works with or without a debugger attached. */
void swo_init(uint32_t traceclk_hz, uint32_t swo_baud);

/* printf-style line to ITM port 0, prefixed with "[ms] " and ended with "\n". */
void swo_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

#endif /* SWO_LOG_H */

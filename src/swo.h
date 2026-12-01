/* Low-level SWO output (ITM stimulus port 0 over TPIU NRZ on PB3). */
#ifndef SWO_H
#define SWO_H

#include <stddef.h>
#include <stdint.h>

/* Configure TPIU/ITM for asynchronous NRZ SWO. Works with or without a
 * debugger attached. Also enables the DWT cycle counter (TRCENA). */
void swo_init(uint32_t traceclk_hz, uint32_t swo_baud);

/* Blocking write of raw bytes. Safe from any context, including faults. */
void swo_write(const char *s, size_t len);

#endif /* SWO_H */

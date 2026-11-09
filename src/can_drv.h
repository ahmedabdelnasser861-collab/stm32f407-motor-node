/* Thin bxCAN (CAN1) driver around the STM32Cube HAL, polled, no interrupts. */
#ifndef CAN_DRV_H
#define CAN_DRV_H

#include <stdbool.h>
#include <stdint.h>

#include "canproto.h"

typedef struct {
    uint8_t tec;       /* transmit error counter */
    uint8_t rec;       /* receive error counter */
    bool    warning;   /* EWGF */
    bool    passive;   /* EPVF */
    bool    bus_off;   /* BOFF */
    uint8_t lec;       /* last error code 0..7 */
} can_drv_status_t;

/* (Re)initialise CAN1 with the given timing and start it.
 * silent_loopback = true: internal loopback, nothing driven on the bus. */
bool can_drv_open(const canp_bit_timing_t *bt, bool silent_loopback);

/* Must be called in silent loopback mode: send a test frame and check it
 * comes back unchanged within timeout_ms. */
bool can_drv_selftest(uint32_t timeout_ms);

bool can_drv_send(const canp_frame_t *f);  /* false = no free mailbox */
bool can_drv_recv(canp_frame_t *f);        /* false = FIFO0 empty */

void can_drv_status(can_drv_status_t *st);

#endif /* CAN_DRV_H */

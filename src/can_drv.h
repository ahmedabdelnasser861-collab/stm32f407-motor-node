/*
 * Thin bxCAN (CAN1) driver around the STM32Cube HAL.
 *
 * Boot (before the scheduler): polled, used for the loopback self-test.
 * Runtime: can_drv_start_irq() enables the RX FIFO0 and TX-mailbox-empty
 * interrupts. Every received frame is pushed into rx_queue from the ISR;
 * every freed TX mailbox sends a task notification to tx_task.
 */
#ifndef CAN_DRV_H
#define CAN_DRV_H

#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "canproto.h"
#include "queue.h"
#include "task.h"

#define CAN_IRQ_PRIORITY 6u /* must be >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY */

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
bool can_drv_recv(canp_frame_t *f);        /* false = FIFO0 empty (polled mode only) */
bool can_drv_tx_free(void);                /* at least one TX mailbox free */

/* Switch to interrupt-driven operation (call before the scheduler starts;
 * the IRQs stay masked by FreeRTOS until it does). */
bool can_drv_start_irq(QueueHandle_t rx_queue, TaskHandle_t tx_task);

uint32_t can_drv_rx_dropped(void);         /* frames lost because rx_queue was full */
uint32_t can_drv_bus_off_count(void);      /* bus-off entries, counted in the SCE ISR */

void can_drv_status(can_drv_status_t *st);

#endif /* CAN_DRV_H */

/* FreeRTOS application: tasks, shared node state, watchdog supervision. */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>

#include "canproto.h"

/* Task priorities (higher number = more urgent; idle is 0) */
#define PRIO_MOTOR    6
#define PRIO_CAN_RX   5
#define PRIO_CAN_TX   5
#define PRIO_HB       4
#define PRIO_MONITOR  3
#define PRIO_LOOPTEST 2
#define PRIO_LOG      1

/* Watchdog check-in bits: every supervised task must set its bit at least
 * once per WDG_CHECK_MS or the monitor stops refreshing the IWDG. */
#define ALIVE_MOTOR   (1u << 0)
#define ALIVE_CAN_RX  (1u << 1)
#define ALIVE_CAN_TX  (1u << 2)
#define ALIVE_HB      (1u << 3)
#define ALIVE_LOG     (1u << 4)
#define ALIVE_ALL     (ALIVE_MOTOR | ALIVE_CAN_RX | ALIVE_CAN_TX | ALIVE_HB | ALIVE_LOG)

#define MOTOR_ACCEL_RPM_PER_S 2000

/* Fault injection for on-board tests, written by the debugger:
 *   1 = heartbeat task stops checking in (simulated deadlock) -> IWDG reset
 *   2 = configASSERT failure in the heartbeat task            -> IWDG reset */
extern volatile uint32_t g_debug_fault;

void app_checkin(uint32_t bit);

/* Create queues, mutex and tasks, start the watchdog and the scheduler.
 * CAN must already be open (normal or loopback mode). selftest_ok = false
 * starts the node in FAULT. Never returns. */
void app_start(bool selftest_ok) __attribute__((noreturn));

/* For the loopback test task */
bool app_send(const canp_frame_t *f);
void app_inject_err(uint8_t flags);

#endif /* APP_H */

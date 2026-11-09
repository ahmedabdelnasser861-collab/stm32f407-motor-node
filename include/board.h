/*
 * STM32F407G-DISC1 (MB997) board definitions.
 * Pin choices checked against UM1472 Table 5 (MCU pin vs. board function):
 *   PD0  CAN1_RX (AF9)  free I/O on header P2
 *   PD1  CAN1_TX (AF9)  free I/O on header P2
 *   PB3  TRACESWO       to ST-LINK CN2 pin 6 via SB12 (closed by default)
 *   PD12..PD15 user LEDs green/orange/red/blue
 * PB8/PB9 were not used for CAN: PB9 is the CS43L22 audio codec I2C SDA.
 */
#ifndef BOARD_H
#define BOARD_H

#include "stm32f4xx_hal.h"

#define FW_VERSION "0.1.0-stage1"

#ifndef NODE_ID
#define NODE_ID 1
#endif

#ifndef CAN_BITRATE
#define CAN_BITRATE 500000u
#endif

/* Target sample point for bit timing search, 0.1 % units. */
#define CAN_SAMPLE_POINT_PERMILLE 875u

/* SWO (NRZ) bit rate. Must match SWO_BAUD in tools/swo_capture.sh.
 * 168 MHz / 2 MHz = 84, so the TPIU prescaler divides exactly. */
#define SWO_BAUD 2000000u

/* CAN1 on PD0 / PD1 */
#define CAN_GPIO_PORT   GPIOD
#define CAN_RX_PIN      GPIO_PIN_0
#define CAN_TX_PIN      GPIO_PIN_1
#define CAN_GPIO_AF     GPIO_AF9_CAN1

/* LEDs */
#define LED_PORT        GPIOD
#define LED_GREEN       GPIO_PIN_12  /* heartbeat blink 1 Hz        */
#define LED_ORANGE      GPIO_PIN_13  /* toggles on each command     */
#define LED_RED         GPIO_PIN_14  /* fault / error flags          */
#define LED_BLUE        GPIO_PIN_15  /* speed setpoint != 0          */

#endif /* BOARD_H */

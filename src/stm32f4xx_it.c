/*
 * Core exception handlers.
 * SysTick, SVC and PendSV belong to FreeRTOS (mapped in FreeRTOSConfig.h).
 * TIM6 (HAL tick) is in rtos_port.c, CAN1 IRQs in can_drv.c.
 */
#include "board.h"
#include "swo.h"

void NMI_Handler(void)
{
    for (;;) {
    }
}

/* Fixed-text message only: the stack may be corrupt, so no printf here.
 * Red LED on, then wait for the watchdog (if running) to reset the chip. */
static void fault_halt(const char *msg, unsigned len) __attribute__((noreturn));
static void fault_halt(const char *msg, unsigned len)
{
    __disable_irq();
    swo_write(msg, len);
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIODEN;
    LED_PORT->MODER = (LED_PORT->MODER & ~(3u << (14u * 2u))) | (1u << (14u * 2u));
    LED_PORT->BSRR = LED_RED;
    for (;;) {
    }
}

#define HALT(s) fault_halt(s, sizeof(s) - 1u)

void HardFault_Handler(void) { HALT("FATAL HardFault\n"); }
void MemManage_Handler(void) { HALT("FATAL MemManage fault\n"); }
void BusFault_Handler(void) { HALT("FATAL BusFault\n"); }
void UsageFault_Handler(void) { HALT("FATAL UsageFault\n"); }

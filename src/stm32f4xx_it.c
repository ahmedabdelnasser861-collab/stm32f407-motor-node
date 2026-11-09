#include "board.h"

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void NMI_Handler(void)
{
    for (;;) {
    }
}

/* Solid red LED on any fault; attach the debugger to inspect. */
static void fault_halt(void)
{
    __disable_irq();
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIODEN;
    LED_PORT->MODER = (LED_PORT->MODER & ~(3u << (14u * 2u))) | (1u << (14u * 2u));
    LED_PORT->BSRR = LED_RED;
    for (;;) {
    }
}

void HardFault_Handler(void) { fault_halt(); }
void MemManage_Handler(void) { fault_halt(); }
void BusFault_Handler(void) { fault_halt(); }
void UsageFault_Handler(void) { fault_halt(); }

/*
 * Glue between FreeRTOS, the HAL and the hardware:
 *  - HAL time base on TIM6 (SysTick belongs to FreeRTOS)
 *  - DWT cycle counter for FreeRTOS run-time statistics
 *  - assert / stack overflow / malloc-failed hooks
 */
#include <stdbool.h>

#include "FreeRTOS.h"
#include "board.h"
#include "log.h"
#include "task.h"

/* ---- HAL tick on TIM6 --------------------------------------------------- */
/* Overrides the weak HAL_InitTick (which would use SysTick). Called by
 * HAL_Init() and again by HAL_RCC_ClockConfig() after the clock change.
 * Priority 0: TIM6 never calls FreeRTOS, so it may sit above
 * configMAX_SYSCALL_INTERRUPT_PRIORITY and keep HAL_GetTick() running even
 * inside FreeRTOS critical sections and before the scheduler starts. */
HAL_StatusTypeDef HAL_InitTick(uint32_t TickPriority)
{
    (void)TickPriority;
    const uint32_t prio = 0u;

    __HAL_RCC_TIM6_CLK_ENABLE();
    const uint32_t pclk1 = HAL_RCC_GetPCLK1Freq();
    /* timer clock is 2 x PCLK1 when the APB1 prescaler is not 1 */
    const uint32_t timclk =
        ((RCC->CFGR & RCC_CFGR_PPRE1) == RCC_CFGR_PPRE1_DIV1) ? pclk1 : 2u * pclk1;

    TIM6->CR1 = 0u;
    TIM6->PSC = (timclk / 1000000u) - 1u; /* 1 MHz */
    TIM6->ARR = 1000u - 1u;               /* 1 kHz update */
    TIM6->EGR = TIM_EGR_UG;
    TIM6->SR = 0u;
    TIM6->DIER = TIM_DIER_UIE;
    TIM6->CR1 = TIM_CR1_CEN;

    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, prio, 0u);
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
    uwTickPrio = prio;
    return HAL_OK;
}

void HAL_SuspendTick(void) { TIM6->DIER &= ~TIM_DIER_UIE; }
void HAL_ResumeTick(void) { TIM6->DIER |= TIM_DIER_UIE; }

void TIM6_DAC_IRQHandler(void)
{
    if (TIM6->SR & TIM_SR_UIF) {
        TIM6->SR = ~TIM_SR_UIF;
        HAL_IncTick();
    }
}

/* ---- run-time stats ----------------------------------------------------- */
void rtos_stats_timer_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t rtos_stats_now(void)
{
    return DWT->CYCCNT;
}

/* ---- fatal paths -------------------------------------------------------- */
/* Log, light the red LED and spin with interrupts off. If the independent
 * watchdog is running it resets the chip within ~0.5 s; the next boot logs
 * "reset cause: IWDG". */
static void fatal(void) __attribute__((noreturn));
static void fatal(void)
{
    __disable_irq();
    LED_PORT->BSRR = LED_RED;
    for (;;) {
    }
}

void rtos_assert_failed(const char *file, int line)
{
    __disable_irq();
    log_direct("FATAL assert failed %s:%d", file, line);
    fatal();
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    __disable_irq();
    log_direct("FATAL stack overflow in task '%s'", name);
    fatal();
}

void vApplicationMallocFailedHook(void)
{
    __disable_irq();
    log_direct("FATAL FreeRTOS heap exhausted (free=%u)", (unsigned)xPortGetFreeHeapSize());
    fatal();
}

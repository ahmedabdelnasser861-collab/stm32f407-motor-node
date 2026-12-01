/*
 * stm32f407-motor-node — Stage 1.5: CAN node on FreeRTOS
 *
 * Boot (single-threaded, before the scheduler):
 *   clocks 168 MHz -> SWO -> CAN bit timing -> silent-loopback self-test
 *   -> open CAN (normal mode, or silent loopback in the looptest build)
 * Then app_start() creates the tasks (see app.c) and starts FreeRTOS.
 */
#include <stdbool.h>
#include <stdint.h>

#include "FreeRTOS.h"
#include "app.h"
#include "board.h"
#include "can_drv.h"
#include "canproto.h"
#include "log.h"
#include "swo.h"
#include "task.h"

#if (NODE_ID < 1) || (NODE_ID > 127)
#error "NODE_ID must be 1..127"
#endif

#ifndef LOOPBACK_TEST
#define LOOPBACK_TEST 0
#endif

#define SELFTEST_TIMEOUT_MS 10u

static void fatal_blink(void) __attribute__((noreturn));
static void fatal_blink(void)
{
    __disable_irq();
    for (;;) {
        LED_PORT->ODR ^= LED_RED;
        for (volatile uint32_t i = 0; i < 2000000u; i++) {
        }
    }
}

/* 168 MHz from HSE 8 MHz; falls back to HSI 16 MHz if HSE does not start.
 * APB1 = 42 MHz (CAN clock), APB2 = 84 MHz. Returns true if HSE is used. */
static bool clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    bool hse = true;
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM = 8;
    osc.PLL.PLLN = 336;
    osc.PLL.PLLP = RCC_PLLP_DIV2;
    osc.PLL.PLLQ = 7;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        hse = false;
        osc.OscillatorType = RCC_OSCILLATORTYPE_HSI;
        osc.HSEState = RCC_HSE_OFF;
        osc.HSIState = RCC_HSI_ON;
        osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
        osc.PLL.PLLSource = RCC_PLLSOURCE_HSI;
        osc.PLL.PLLM = 16;
        if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
            fatal_blink();
        }
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 |
                    RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV4;
    clk.APB2CLKDivider = RCC_HCLK_DIV2;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5) != HAL_OK) {
        fatal_blink();
    }
    return hse;
}

static void leds_init(void)
{
    __HAL_RCC_GPIOD_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin = LED_GREEN | LED_ORANGE | LED_RED | LED_BLUE;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LED_PORT, &g);
    HAL_GPIO_WritePin(LED_PORT, g.Pin, GPIO_PIN_RESET);
}

static void log_reset_cause(void)
{
    const uint32_t csr = RCC->CSR;
    log_direct("reset cause:%s%s%s%s%s%s%s", (csr & RCC_CSR_PORRSTF) ? " POR" : "",
               (csr & RCC_CSR_BORRSTF) ? " BOR" : "", (csr & RCC_CSR_PINRSTF) ? " PIN" : "",
               (csr & RCC_CSR_SFTRSTF) ? " SW" : "", (csr & RCC_CSR_IWDGRSTF) ? " IWDG" : "",
               (csr & RCC_CSR_WWDGRSTF) ? " WWDG" : "", (csr & RCC_CSR_LPWRRSTF) ? " LPWR" : "");
    RCC->CSR |= RCC_CSR_RMVF;
}

int main(void)
{
    HAL_Init(); /* HAL tick on TIM6, see rtos_port.c */
    const bool hse = clock_init();
    leds_init();
    swo_init(HAL_RCC_GetHCLKFreq(), SWO_BAUD);

    log_direct("motor-node fw %s node=%u FreeRTOS %s%s", FW_VERSION, (unsigned)NODE_ID,
               tskKERNEL_VERSION_NUMBER, LOOPBACK_TEST ? " [LOOPBACK TEST BUILD]" : "");
    log_reset_cause();
    log_direct("clock: src=%s sysclk=%lu pclk1=%lu fpu=%s", hse ? "HSE" : "HSI(fallback)",
               (unsigned long)HAL_RCC_GetSysClockFreq(), (unsigned long)HAL_RCC_GetPCLK1Freq(),
               (SCB->CPACR & (0xFu << 20)) ? "on" : "off");

    canp_bit_timing_t bt;
    if (!canp_bit_timing(HAL_RCC_GetPCLK1Freq(), CAN_BITRATE, CAN_SAMPLE_POINT_PERMILLE, &bt)) {
        log_direct("can: no exact bit timing for %lu bit/s -> FATAL", (unsigned long)CAN_BITRATE);
        fatal_blink();
    }
    log_direct("can: %lu bit/s presc=%u bs1=%u bs2=%u sjw=%u sp=%u.%u%%",
               (unsigned long)CAN_BITRATE, bt.prescaler, bt.bs1, bt.bs2, bt.sjw,
               bt.sample_permille / 10u, bt.sample_permille % 10u);

    const bool ok = can_drv_open(&bt, true) && can_drv_selftest(SELFTEST_TIMEOUT_MS);
    log_direct("can: selftest (silent loopback) %s", ok ? "PASS" : "FAIL");

    /* the looptest build stays in silent loopback; the normal build goes on the bus */
    if (!can_drv_open(&bt, LOOPBACK_TEST != 0)) {
        log_direct("can: start FAILED (CANRX held dominant?)");
        fatal_blink();
    }
    log_direct("can: %s mode, node %u, heartbeat 0x%03lx + status 0x%03lx every %u ms",
               LOOPBACK_TEST ? "silent-loopback" : "normal", (unsigned)NODE_ID,
               (unsigned long)(CANP_BASE_HEARTBEAT + NODE_ID),
               (unsigned long)(CANP_BASE_STATUS + NODE_ID), (unsigned)CANP_HEARTBEAT_PERIOD_MS);

    app_start(ok);
}

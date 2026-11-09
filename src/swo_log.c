#include "swo_log.h"

#include <stdarg.h>
#include <stdio.h>

#include "stm32f4xx_hal.h"

void swo_init(uint32_t traceclk_hz, uint32_t swo_baud)
{
    /* PB3 = TRACESWO (AF0) */
    __HAL_RCC_GPIOB_CLK_ENABLE();
    GPIO_InitTypeDef g = {0};
    g.Pin = GPIO_PIN_3;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF0_TRACE;
    HAL_GPIO_Init(GPIOB, &g);

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DBGMCU->CR = (DBGMCU->CR & ~DBGMCU_CR_TRACE_MODE) | DBGMCU_CR_TRACE_IOEN; /* async */

    TPI->CSPSR = 1u;                           /* port size 1 bit */
    TPI->ACPR = (traceclk_hz / swo_baud) - 1u; /* SWO prescaler */
    TPI->SPPR = 2u;                            /* NRZ / UART encoding */
    TPI->FFCR = 0x100u;                        /* formatter off, TrigIn on */

    ITM->LAR = 0xC5ACCE55u;                    /* unlock */
    ITM->TCR = ITM_TCR_ITMENA_Msk | ITM_TCR_SYNCENA_Msk | (1u << ITM_TCR_TraceBusID_Pos);
    ITM->TPR = 0u;                             /* ports usable unprivileged */
    ITM->TER = 1u;                             /* stimulus port 0 only */
}

static void swo_write(const char *s, int len)
{
    for (int i = 0; i < len; i++) {
        (void)ITM_SendChar((uint32_t)(uint8_t)s[i]);
    }
}

void swo_log(const char *fmt, ...)
{
    char buf[192];
    int n = snprintf(buf, sizeof(buf), "[%8lu] ", (unsigned long)HAL_GetTick());
    if (n < 0) {
        return;
    }

    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof(buf) - (size_t)n - 1u, fmt, ap);
    va_end(ap);
    if (m < 0) {
        m = 0;
    }

    int len = n + m;
    if (len > (int)sizeof(buf) - 2) {
        len = (int)sizeof(buf) - 2; /* truncated */
    }
    buf[len++] = '\n';
    swo_write(buf, len);
}

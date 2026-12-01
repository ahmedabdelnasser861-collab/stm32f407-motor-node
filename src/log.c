#include "log.h"

#include <stdarg.h>
#include <stdio.h>

#include "FreeRTOS.h"
#include "app.h"
#include "queue.h"
#include "stm32f4xx_hal.h"
#include "swo.h"
#include "task.h"

typedef struct {
    uint32_t t_ms;
    char text[LOG_LINE_MAX];
} log_msg_t;

static QueueHandle_t log_q;
static volatile uint32_t dropped;

void log_init(void)
{
    log_q = xQueueCreate(LOG_QUEUE_LEN, sizeof(log_msg_t));
    configASSERT(log_q != NULL);
    vQueueAddToRegistry(log_q, "log");
}

static void emit(uint32_t t_ms, const char *text)
{
    char buf[LOG_LINE_MAX + 16];
    int n = snprintf(buf, sizeof(buf), "[%8lu] %s\n", (unsigned long)t_ms, text);
    if (n < 0) {
        return;
    }
    if ((size_t)n >= sizeof(buf)) {
        n = (int)sizeof(buf) - 1;
        buf[n - 1] = '\n';
    }
    swo_write(buf, (size_t)n);
}

static void vformat(char *dst, size_t size, const char *fmt, va_list ap)
{
    int n = vsnprintf(dst, size, fmt, ap);
    if (n < 0) {
        dst[0] = '\0';
    }
}

void log_direct(const char *fmt, ...)
{
    char text[LOG_LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    vformat(text, sizeof(text), fmt, ap);
    va_end(ap);
    emit(HAL_GetTick(), text);
}

void log_printf(const char *fmt, ...)
{
    log_msg_t msg;
    msg.t_ms = HAL_GetTick();
    va_list ap;
    va_start(ap, fmt);
    vformat(msg.text, sizeof(msg.text), fmt, ap);
    va_end(ap);

    if (log_q == NULL || xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) {
        emit(msg.t_ms, msg.text);
        return;
    }
    if (xQueueSend(log_q, &msg, 0) != pdTRUE) {
        taskENTER_CRITICAL();
        dropped++;
        taskEXIT_CRITICAL();
    }
}

uint32_t log_dropped(void)
{
    return dropped;
}

void log_task(void *arg)
{
    (void)arg;
    uint32_t reported_dropped = 0;
    log_msg_t msg;

    for (;;) {
        if (xQueueReceive(log_q, &msg, pdMS_TO_TICKS(100)) == pdTRUE) {
            emit(msg.t_ms, msg.text);
        }
        const uint32_t d = dropped;
        if (d != reported_dropped) {
            char text[48];
            snprintf(text, sizeof(text), "log: %lu line(s) dropped (queue full)",
                     (unsigned long)(d - reported_dropped));
            emit(HAL_GetTick(), text);
            reported_dropped = d;
        }
        app_checkin(ALIVE_LOG);
    }
}

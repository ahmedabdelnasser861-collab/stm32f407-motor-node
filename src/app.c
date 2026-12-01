/*
 * FreeRTOS tasks of the motor node.
 *
 *   motor     prio 6  1 kHz: simulated motor follows the setpoint
 *   can_rx    prio 5  waits on the RX queue (filled by the CAN ISR),
 *                     handles commands, queues the replies
 *   can_tx    prio 5  only task that touches the TX mailboxes
 *   heartbeat prio 4  every 100 ms: HEARTBEAT + STATUS frames
 *   monitor   prio 3  every 10 ms: bus errors, LEDs, watchdog supervision,
 *                     5 s report (status, per-task stack and CPU, heap)
 *   looptest  prio 2  (LOOPBACK_TEST builds only) scripted self-test
 *   log       prio 1  drains the log queue to SWO
 *
 * Shared state: `node` (canproto) is protected by node_mtx. The actual
 * motor speed is a single aligned 32-bit word written only by the motor
 * task, so reads are atomic.
 */
#include "app.h"

#include <string.h>

#include "FreeRTOS.h"
#include "board.h"
#include "can_drv.h"
#include "event_groups.h"
#include "log.h"
#include "motorsim.h"
#include "queue.h"
#include "semphr.h"
#include "task.h"

#define RX_QUEUE_LEN      16u
#define TX_QUEUE_LEN      16u
#define TASK_IDLE_WAIT_MS 100u /* blocking tasks wake at least this often */
#define MONITOR_PERIOD_MS 10u
#define WDG_CHECK_MS      200u
#define REPORT_PERIOD_MS  5000u
#define BLINK_PERIOD_MS   500u
#define BUS_LOG_MIN_INTERVAL_MS 1000u
#define TX_MAILBOX_WAIT_MS 10u
#define MAX_TASKS         10u

volatile uint32_t g_debug_fault;

static canp_node_t node;
static SemaphoreHandle_t node_mtx;
static QueueHandle_t q_rx, q_tx;
static EventGroupHandle_t eg_alive;
static TaskHandle_t h_tx;
static volatile int32_t motor_actual_rpm;

static volatile uint32_t bus_off_events, tx_dropped, tx_queue_full;

/* heartbeat period statistics, guarded by a critical section */
static uint32_t hb_min_us = UINT32_MAX, hb_max_us;

#if LOOPBACK_TEST
void looptest_task(void *arg);
QueueHandle_t g_sniff_q;
#endif

/* ---- helpers ------------------------------------------------------------ */
#define LOCK()   xSemaphoreTake(node_mtx, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(node_mtx)

void app_checkin(uint32_t bit)
{
    if (eg_alive != NULL) {
        xEventGroupSetBits(eg_alive, (EventBits_t)bit);
    }
}

static const char *op_name(uint8_t op)
{
    switch (op) {
    case CANP_OP_PING: return "PING";
    case CANP_OP_SET_SPEED: return "SET_SPEED";
    case CANP_OP_STOP: return "STOP";
    case CANP_OP_CLEAR_FAULT: return "CLEAR_FAULT";
    default: return "?";
    }
}

static const char *st_name(uint8_t st)
{
    switch (st) {
    case CANP_ST_OK: return "OK";
    case CANP_ST_BAD_DLC: return "BAD_DLC";
    case CANP_ST_BAD_OPCODE: return "BAD_OPCODE";
    case CANP_ST_OUT_OF_RANGE: return "OUT_OF_RANGE";
    case CANP_ST_FAULT: return "FAULT";
    default: return "?";
    }
}

static const char *state_name(uint8_t s)
{
    switch (s) {
    case CANP_STATE_INIT: return "INIT";
    case CANP_STATE_READY: return "READY";
    case CANP_STATE_RUNNING: return "RUNNING";
    case CANP_STATE_FAULT: return "FAULT";
    default: return "?";
    }
}

/* Queue a frame for can_tx without blocking the caller. */
bool app_send(const canp_frame_t *f)
{
    if (xQueueSend(q_tx, f, 0) == pdTRUE) {
        return true;
    }
    taskENTER_CRITICAL();
    tx_queue_full++;
    taskEXIT_CRITICAL();
    LOCK();
    canp_node_set_err(&node, CANP_ERR_TX_OVERFLOW);
    UNLOCK();
    return false;
}

void app_inject_err(uint8_t flags)
{
    LOCK();
    canp_node_set_err(&node, flags);
    UNLOCK();
}

/* ---- motor -------------------------------------------------------------- */
static void motor_task(void *arg)
{
    (void)arg;
    motorsim_t m;
    motorsim_init(&m, MOTOR_ACCEL_RPM_PER_S);
    TickType_t last = xTaskGetTickCount();

    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1));
        LOCK();
        const int32_t setpoint = node.speed_rpm;
        UNLOCK();
        motor_actual_rpm = motorsim_step(&m, setpoint, 1u);
        app_checkin(ALIVE_MOTOR);
    }
}

/* ---- CAN receive -------------------------------------------------------- */
static void can_rx_task(void *arg)
{
    (void)arg;
    canp_frame_t rx, reply;

    for (;;) {
        if (xQueueReceive(q_rx, &rx, pdMS_TO_TICKS(TASK_IDLE_WAIT_MS)) == pdTRUE) {
#if LOOPBACK_TEST
            (void)xQueueSend(g_sniff_q, &rx, 0); /* test task sees every frame */
#endif
            LOCK();
            const bool answer = canp_node_handle(&node, &rx, &reply);
            const int32_t speed = node.speed_rpm;
            const uint8_t state = node.state;
            UNLOCK();

            if (answer) {
                app_send(&reply);
                HAL_GPIO_TogglePin(LED_PORT, LED_ORANGE);
                log_printf("cmd %s(0x%02X) arg=%ld -> %s value=%ld set=%ld state=%s",
                           op_name(rx.data[0]), rx.data[0],
                           rx.dlc == CANP_DLC_CMD ? (long)(int32_t)canp_get_u32(&rx.data[2]) : 0L,
                           st_name(reply.data[1]), (long)(int32_t)canp_get_u32(&reply.data[2]),
                           (long)speed, state_name(state));
            }
        }
        app_checkin(ALIVE_CAN_RX);
    }
}

/* ---- CAN transmit ------------------------------------------------------- */
static void can_tx_task(void *arg)
{
    (void)arg;
    canp_frame_t f;

    for (;;) {
        if (xQueueReceive(q_tx, &f, pdMS_TO_TICKS(TASK_IDLE_WAIT_MS)) == pdTRUE) {
            /* wait (sleeping) for a mailbox; the TX ISR notifies us */
            while (!can_drv_tx_free()) {
                if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TX_MAILBOX_WAIT_MS)) == 0u) {
                    break; /* timed out */
                }
            }
            if (!can_drv_send(&f)) {
                tx_dropped++;
                LOCK();
                const bool first = !(node.err_flags & CANP_ERR_TX_OVERFLOW);
                canp_node_set_err(&node, CANP_ERR_TX_OVERFLOW);
                UNLOCK();
                if (first) {
                    log_printf("can: tx mailboxes full (no ACK on bus?), dropping id=0x%03lx",
                               (unsigned long)f.id);
                }
            }
        }
        app_checkin(ALIVE_CAN_TX);
    }
}

/* ---- heartbeat ---------------------------------------------------------- */
static void heartbeat_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    uint32_t prev_cyc = 0;
    bool have_prev = false;
    const uint32_t cyc_per_us = SystemCoreClock / 1000000u;

    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(CANP_HEARTBEAT_PERIOD_MS));

        const uint32_t cyc = DWT->CYCCNT;
        if (have_prev) {
            const uint32_t us = (cyc - prev_cyc) / cyc_per_us;
            taskENTER_CRITICAL();
            if (us < hb_min_us) hb_min_us = us;
            if (us > hb_max_us) hb_max_us = us;
            taskEXIT_CRITICAL();
        }
        prev_cyc = cyc;
        have_prev = true;

        if (g_debug_fault == 1u) {
            log_printf("debug: fault 1 -> heartbeat task stops checking in (simulated hang)");
            for (;;) {
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        }
        if (g_debug_fault == 2u) {
            log_printf("debug: fault 2 -> configASSERT(0) in heartbeat task");
            vTaskDelay(pdMS_TO_TICKS(20)); /* let the log task print it */
            configASSERT(0);
        }

        canp_frame_t hb, st;
        LOCK();
        canp_node_heartbeat(&node, HAL_GetTick(), &hb);
        canp_node_status(&node, motor_actual_rpm, &st);
        UNLOCK();
        app_send(&hb);
        app_send(&st);
        app_checkin(ALIVE_HB);
    }
}

/* ---- monitor: bus errors, LEDs, watchdog, reports ----------------------- */
typedef struct {
    uint32_t t_last;
    bool armed;
} log_limit_t;

static bool log_allowed(log_limit_t *l, uint32_t now)
{
    if (l->armed && (now - l->t_last) < BUS_LOG_MIN_INTERVAL_MS) {
        return false;
    }
    l->armed = true;
    l->t_last = now;
    return true;
}

static void poll_bus_errors(void)
{
    static bool was_passive;
    static uint32_t logged_boff;
    static log_limit_t lim_passive, lim_boff;
    can_drv_status_t st;
    can_drv_status(&st);
    const uint32_t now = HAL_GetTick();

    const uint32_t boff = can_drv_bus_off_count(); /* exact, from the ISR */
    if (boff != bus_off_events) {
        bus_off_events = boff;
        LOCK();
        canp_node_set_err(&node, CANP_ERR_BUS_OFF); /* latched until CLEAR_FAULT */
        UNLOCK();
    }
    if (boff != logged_boff && log_allowed(&lim_boff, now)) {
        log_printf("can: bus-off +%lu (total %lu) -> FAULT", (unsigned long)(boff - logged_boff),
                   (unsigned long)boff);
        logged_boff = boff;
    }
    if (st.passive != was_passive) {
        if (!st.bus_off && log_allowed(&lim_passive, now)) {
            log_printf("can: error-passive %s (tec=%u rec=%u)", st.passive ? "ENTER" : "leave",
                       st.tec, st.rec);
        }
        LOCK();
        if (st.passive) {
            canp_node_set_err(&node, CANP_ERR_PASSIVE);
        } else {
            canp_node_clear_err(&node, CANP_ERR_PASSIVE);
        }
        UNLOCK();
        was_passive = st.passive;
    }
}

/* IWDG: LSI ~32 kHz / 32 = ~1 kHz, reload 500 -> ~0.5 s (0.34..0.94 s over
 * the LSI tolerance). Frozen while the core is halted by a debugger. */
static void iwdg_start(void)
{
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;
    IWDG->KR = 0xCCCCu;
    IWDG->KR = 0x5555u;
    IWDG->PR = 3u;
    IWDG->RLR = 499u;
    while (IWDG->SR != 0u) {
    }
    IWDG->KR = 0xAAAAu;
}

static void iwdg_kick(void)
{
    IWDG->KR = 0xAAAAu;
}

static void watchdog_check(void)
{
    static bool reported;
    const EventBits_t bits = xEventGroupGetBits(eg_alive) & ALIVE_ALL;
    if (bits == ALIVE_ALL) {
        xEventGroupClearBits(eg_alive, ALIVE_ALL);
        iwdg_kick();
        reported = false;
        return;
    }
    if (!reported) {
        const EventBits_t miss = ALIVE_ALL & ~bits;
        /* direct: the log task itself might be the one that is stuck */
        log_direct("watchdog: no check-in from%s%s%s%s%s -> stop refreshing IWDG, reset follows",
                   (miss & ALIVE_MOTOR) ? " motor" : "", (miss & ALIVE_CAN_RX) ? " can_rx" : "",
                   (miss & ALIVE_CAN_TX) ? " can_tx" : "", (miss & ALIVE_HB) ? " heartbeat" : "",
                   (miss & ALIVE_LOG) ? " log" : "");
        reported = true;
    }
}

/* registry of stack sizes, filled by spawn() */
static struct {
    TaskHandle_t h;
    uint16_t words;
} stack_sizes[MAX_TASKS];
static unsigned n_stack_sizes;

static TaskHandle_t spawn(TaskFunction_t fn, const char *name, uint16_t words, UBaseType_t prio)
{
    TaskHandle_t h = NULL;
    const BaseType_t ok = xTaskCreate(fn, name, words, NULL, prio, &h);
    configASSERT(ok == pdPASS);
    if (n_stack_sizes < MAX_TASKS) {
        stack_sizes[n_stack_sizes].h = h;
        stack_sizes[n_stack_sizes].words = words;
        n_stack_sizes++;
    }
    return h;
}

static uint16_t stack_size_of(TaskHandle_t h)
{
    for (unsigned i = 0; i < n_stack_sizes; i++) {
        if (stack_sizes[i].h == h) {
            return stack_sizes[i].words;
        }
    }
    return configMINIMAL_STACK_SIZE; /* IDLE */
}

static char state_char(eTaskState s)
{
    switch (s) {
    case eRunning: return 'X';
    case eReady: return 'R';
    case eBlocked: return 'B';
    case eSuspended: return 'S';
    default: return 'D';
    }
}

static void report(void)
{
    static TaskStatus_t ts[MAX_TASKS];
    static struct {
        TaskHandle_t h;
        uint32_t rt;
    } prev[MAX_TASKS];
    static unsigned n_prev;

    /* node + CAN status */
    LOCK();
    const canp_node_t n = node;
    UNLOCK();
    can_drv_status_t cs;
    can_drv_status(&cs);
    log_printf("status state=%s set=%ld act=%ld err=0x%02x hb_seq=%u cmds=%lu bad=%lu",
               state_name(n.state), (long)n.speed_rpm, (long)motor_actual_rpm, n.err_flags,
               n.hb_seq, (unsigned long)n.rx_cmds, (unsigned long)n.rx_bad);
    log_printf("can tec=%u rec=%u lec=%u boff=%lu txdrop=%lu txqfull=%lu rxdrop=%lu logdrop=%lu",
               cs.tec, cs.rec, cs.lec, (unsigned long)bus_off_events, (unsigned long)tx_dropped,
               (unsigned long)tx_queue_full, (unsigned long)can_drv_rx_dropped(),
               (unsigned long)log_dropped());

    /* per-task CPU over the last window, from run-time counter deltas */
    uint32_t unused;
    const UBaseType_t cnt = uxTaskGetSystemState(ts, MAX_TASKS, &unused);
    uint32_t delta[MAX_TASKS];
    uint64_t sum = 0;
    for (UBaseType_t i = 0; i < cnt; i++) {
        uint32_t base = 0;
        for (unsigned j = 0; j < n_prev; j++) {
            if (prev[j].h == ts[i].xHandle) {
                base = prev[j].rt;
                break;
            }
        }
        delta[i] = ts[i].ulRunTimeCounter - base;
        sum += delta[i];
    }
    n_prev = 0;
    for (UBaseType_t i = 0; i < cnt && n_prev < MAX_TASKS; i++) {
        prev[n_prev].h = ts[i].xHandle;
        prev[n_prev].rt = ts[i].ulRunTimeCounter;
        n_prev++;
    }

    /* print by priority, highest first */
    uint32_t idle_pm = 0;
    for (int prio = configMAX_PRIORITIES - 1; prio >= 0; prio--) {
        for (UBaseType_t i = 0; i < cnt; i++) {
            if ((int)ts[i].uxCurrentPriority != prio) {
                continue;
            }
            const uint32_t pm = sum ? (uint32_t)(((uint64_t)delta[i] * 1000u) / sum) : 0u;
            if (ts[i].xHandle == xTaskGetIdleTaskHandle()) {
                idle_pm = pm;
            }
            log_printf("task %-9s prio=%lu %c stack_free=%3u/%u words cpu=%3lu.%lu%%",
                       ts[i].pcTaskName, (unsigned long)ts[i].uxCurrentPriority,
                       state_char(ts[i].eCurrentState), (unsigned)ts[i].usStackHighWaterMark,
                       (unsigned)stack_size_of(ts[i].xHandle), (unsigned long)(pm / 10u),
                       (unsigned long)(pm % 10u));
        }
    }

    taskENTER_CRITICAL();
    const uint32_t mn = hb_min_us, mx = hb_max_us;
    hb_min_us = UINT32_MAX;
    hb_max_us = 0;
    taskEXIT_CRITICAL();
    const uint32_t load = 1000u - idle_pm;
    log_printf("rtos cpu_load=%lu.%lu%% heap_free=%u heap_min=%u hb_period=%lu..%lu us",
               (unsigned long)(load / 10u), (unsigned long)(load % 10u),
               (unsigned)xPortGetFreeHeapSize(), (unsigned)xPortGetMinimumEverFreeHeapSize(),
               (unsigned long)(mn == UINT32_MAX ? 0u : mn), (unsigned long)mx);
}

static void monitor_task(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    uint32_t t = 0;

    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(MONITOR_PERIOD_MS));
        t += MONITOR_PERIOD_MS;

        poll_bus_errors();

        LOCK();
        const uint8_t state = node.state, err = node.err_flags;
        UNLOCK();
        HAL_GPIO_WritePin(LED_PORT, LED_RED,
                          (state == CANP_STATE_FAULT || err) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        HAL_GPIO_WritePin(LED_PORT, LED_BLUE, motor_actual_rpm != 0 ? GPIO_PIN_SET : GPIO_PIN_RESET);
        if (t % BLINK_PERIOD_MS == 0u) {
            HAL_GPIO_TogglePin(LED_PORT, LED_GREEN);
        }
        if (t % WDG_CHECK_MS == 0u) {
            watchdog_check();
        }
        if (t % REPORT_PERIOD_MS == 0u) {
            report();
        }
    }
}

/* ---- start -------------------------------------------------------------- */
void app_start(bool selftest_ok)
{
    (void)canp_node_init(&node, NODE_ID);
    if (!selftest_ok) {
        canp_node_set_err(&node, CANP_ERR_SELFTEST);
    }

    node_mtx = xSemaphoreCreateMutex();
    q_rx = xQueueCreate(RX_QUEUE_LEN, sizeof(canp_frame_t));
    q_tx = xQueueCreate(TX_QUEUE_LEN, sizeof(canp_frame_t));
    eg_alive = xEventGroupCreate();
    configASSERT(node_mtx && q_rx && q_tx && eg_alive);
    vQueueAddToRegistry(q_rx, "can_rx");
    vQueueAddToRegistry(q_tx, "can_tx");
    log_init();

    (void)spawn(motor_task, "motor", 256, PRIO_MOTOR);
    (void)spawn(can_rx_task, "can_rx", 384, PRIO_CAN_RX);
    h_tx = spawn(can_tx_task, "can_tx", 384, PRIO_CAN_TX);
    (void)spawn(heartbeat_task, "heartbeat", 384, PRIO_HB);
    (void)spawn(monitor_task, "monitor", 640, PRIO_MONITOR);
    (void)spawn(log_task, "log", 384, PRIO_LOG);
#if LOOPBACK_TEST
    g_sniff_q = xQueueCreate(32, sizeof(canp_frame_t));
    configASSERT(g_sniff_q);
    (void)spawn(looptest_task, "looptest", 512, PRIO_LOOPTEST);
#endif

    if (!can_drv_start_irq(q_rx, h_tx)) {
        log_direct("can: enabling interrupts FAILED");
        canp_node_set_err(&node, CANP_ERR_SELFTEST);
    }
    canp_node_start(&node);

    log_direct("rtos: %u tasks created, heap free %u of %u bytes, starting scheduler",
               n_stack_sizes, (unsigned)xPortGetFreeHeapSize(), (unsigned)configTOTAL_HEAP_SIZE);
    iwdg_start();
    vTaskStartScheduler();

    /* only reached if the idle task could not be created */
    log_direct("FATAL vTaskStartScheduler returned");
    for (;;) {
    }
}

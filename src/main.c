/*
 * stm32f407-motor-node — Stage 1: CAN node
 *
 * Boot: clocks (168 MHz) -> SWO log -> CAN bit timing -> silent-loopback
 * self-test -> normal mode. Main loop polls CAN, answers commands
 * (canproto), sends a heartbeat every 100 ms and logs status every 5 s.
 */
#include <stdbool.h>
#include <stdint.h>

#include "board.h"
#include "can_drv.h"
#include "canproto.h"
#include "swo_log.h"

#if (NODE_ID < 1) || (NODE_ID > 127)
#error "NODE_ID must be 1..127"
#endif

#define STATUS_PERIOD_MS 5000u
#define BLINK_PERIOD_MS  500u
#define SELFTEST_TIMEOUT_MS 10u

#define BUS_LOG_MIN_INTERVAL_MS 1000u

static canp_node_t node;
static uint32_t bus_off_events;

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
    swo_log("reset cause:%s%s%s%s%s%s%s",
            (csr & RCC_CSR_PORRSTF) ? " POR" : "",
            (csr & RCC_CSR_BORRSTF) ? " BOR" : "",
            (csr & RCC_CSR_PINRSTF) ? " PIN" : "",
            (csr & RCC_CSR_SFTRSTF) ? " SW" : "",
            (csr & RCC_CSR_IWDGRSTF) ? " IWDG" : "",
            (csr & RCC_CSR_WWDGRSTF) ? " WWDG" : "",
            (csr & RCC_CSR_LPWRRSTF) ? " LPWR" : "");
    RCC->CSR |= RCC_CSR_RMVF;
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

static void update_leds(void)
{
    HAL_GPIO_WritePin(LED_PORT, LED_RED,
                      (node.state == CANP_STATE_FAULT || node.err_flags != 0u) ? GPIO_PIN_SET
                                                                              : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(LED_PORT, LED_BLUE,
                      node.state == CANP_STATE_RUNNING ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* Rate limiter: true at most once per BUS_LOG_MIN_INTERVAL_MS per event type. */
typedef struct {
    uint32_t t_last;
    bool     armed; /* false until the first log */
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

/* Map live controller state onto node error flags. Each event type has its
 * own log rate limit: without a transceiver the controller cycles bus-off ->
 * auto-recovery every few ms. Error-passive edges are not logged while
 * bus-off, because bxCAN then reuses REC to count the recovery sequence
 * (it reads 255). */
static void poll_bus_errors(void)
{
    static bool was_passive = false;
    static bool was_bus_off = false;
    static log_limit_t lim_passive, lim_boff;
    can_drv_status_t st;
    can_drv_status(&st);

    const uint32_t now = HAL_GetTick();

    if (st.bus_off != was_bus_off) {
        if (st.bus_off) {
            bus_off_events++;
            canp_node_set_err(&node, CANP_ERR_BUS_OFF); /* latched until CLEAR_FAULT */
        }
        if (log_allowed(&lim_boff, now)) {
            swo_log("can: bus-off %s (events=%lu)", st.bus_off ? "ENTER -> FAULT" : "recovered",
                    (unsigned long)bus_off_events);
        }
        was_bus_off = st.bus_off;
    }
    if (st.passive != was_passive) {
        if (!st.bus_off && log_allowed(&lim_passive, now)) {
            swo_log("can: error-passive %s (tec=%u rec=%u)", st.passive ? "ENTER" : "leave",
                    st.tec, st.rec);
        }
        if (st.passive) {
            canp_node_set_err(&node, CANP_ERR_PASSIVE);
        } else {
            canp_node_clear_err(&node, CANP_ERR_PASSIVE);
        }
        was_passive = st.passive;
    }
}

static void send_frame(const canp_frame_t *f)
{
    if (!can_drv_send(f)) {
        if (!(node.err_flags & CANP_ERR_TX_OVERFLOW)) { /* log first drop only */
            swo_log("can: tx mailboxes full (no ACK on bus?), dropping id=0x%03lx",
                    (unsigned long)f->id);
        }
        canp_node_set_err(&node, CANP_ERR_TX_OVERFLOW);
    }
}

int main(void)
{
    HAL_Init();
    const bool hse = clock_init();
    leds_init();
    swo_init(HAL_RCC_GetHCLKFreq(), SWO_BAUD);

    swo_log("motor-node fw %s node=%u built %s %s", FW_VERSION, (unsigned)NODE_ID, __DATE__,
            __TIME__);
    log_reset_cause();
    swo_log("clock: src=%s sysclk=%lu pclk1=%lu", hse ? "HSE" : "HSI(fallback)",
            (unsigned long)HAL_RCC_GetSysClockFreq(), (unsigned long)HAL_RCC_GetPCLK1Freq());

    (void)canp_node_init(&node, NODE_ID);

    canp_bit_timing_t bt;
    if (!canp_bit_timing(HAL_RCC_GetPCLK1Freq(), CAN_BITRATE, CAN_SAMPLE_POINT_PERMILLE, &bt)) {
        swo_log("can: no exact bit timing for %lu bit/s -> FATAL", (unsigned long)CAN_BITRATE);
        fatal_blink();
    }
    swo_log("can: %lu bit/s presc=%u bs1=%u bs2=%u sjw=%u sp=%u.%u%%",
            (unsigned long)CAN_BITRATE, bt.prescaler, bt.bs1, bt.bs2, bt.sjw,
            bt.sample_permille / 10u, bt.sample_permille % 10u);

    bool ok = can_drv_open(&bt, true) && can_drv_selftest(SELFTEST_TIMEOUT_MS);
    swo_log("can: selftest (silent loopback) %s", ok ? "PASS" : "FAIL");
    if (!ok) {
        canp_node_set_err(&node, CANP_ERR_SELFTEST);
    }

    if (!can_drv_open(&bt, false)) {
        swo_log("can: start in normal mode FAILED (CANRX held dominant?)");
        canp_node_set_err(&node, CANP_ERR_SELFTEST);
        update_leds();
        fatal_blink();
    }
    canp_node_start(&node);
    swo_log("can: normal mode, node %u, state %s, heartbeat 0x%03lx every %u ms",
            (unsigned)NODE_ID, state_name(node.state),
            (unsigned long)canp_make_id(CANP_BASE_HEARTBEAT, node.node_id),
            (unsigned)CANP_HEARTBEAT_PERIOD_MS);

    uint32_t t_hb = HAL_GetTick();
    uint32_t t_blink = t_hb;
    uint32_t t_status = t_hb;

    for (;;) {
        canp_frame_t rx, reply;
        while (can_drv_recv(&rx)) {
            if (canp_node_handle(&node, &rx, &reply)) {
                send_frame(&reply);
                HAL_GPIO_TogglePin(LED_PORT, LED_ORANGE);
                swo_log("cmd %s arg=%ld -> %s value=%ld speed=%ld state=%s",
                        op_name(rx.data[0]),
                        rx.dlc == CANP_DLC_CMD ? (long)(int32_t)canp_get_u32(&rx.data[2]) : 0L,
                        st_name(reply.data[1]), (long)(int32_t)canp_get_u32(&reply.data[2]),
                        (long)node.speed_rpm, state_name(node.state));
            }
        }

        poll_bus_errors();

        const uint32_t now = HAL_GetTick();
        if ((now - t_hb) >= CANP_HEARTBEAT_PERIOD_MS) {
            t_hb += CANP_HEARTBEAT_PERIOD_MS;
            canp_frame_t hb;
            canp_node_heartbeat(&node, now, &hb);
            send_frame(&hb);
        }
        if ((now - t_blink) >= BLINK_PERIOD_MS) {
            t_blink += BLINK_PERIOD_MS;
            HAL_GPIO_TogglePin(LED_PORT, LED_GREEN);
        }
        if ((now - t_status) >= STATUS_PERIOD_MS) {
            t_status += STATUS_PERIOD_MS;
            can_drv_status_t st;
            can_drv_status(&st);
            swo_log("status state=%s speed=%ld err=0x%02x hb_seq=%u cmds=%lu bad=%lu "
                    "tec=%u rec=%u lec=%u boff=%lu",
                    state_name(node.state), (long)node.speed_rpm, node.err_flags, node.hb_seq,
                    (unsigned long)node.rx_cmds, (unsigned long)node.rx_bad, st.tec, st.rec,
                    st.lec, (unsigned long)bus_off_events);
        }
        update_leds();
    }
}

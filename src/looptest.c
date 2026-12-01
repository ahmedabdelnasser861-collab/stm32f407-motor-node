/*
 * On-board loopback test (build env disco_f407vg_looptest, -DLOOPBACK_TEST=1).
 *
 * CAN runs in silent loopback: every frame the node transmits is received
 * by the node itself and nothing is driven onto the bus. This task plays
 * the host: it queues command frames through the normal TX path, and
 * can_rx forwards every received frame (commands, ACKs, heartbeats,
 * STATUS) to g_sniff_q so the replies can be checked byte for byte.
 * Results are logged as "looptest L-xx ... PASS/FAIL" (see docs/TESTS.md).
 */
#if LOOPBACK_TEST

#include <stdio.h>
#include <string.h>

#include "FreeRTOS.h"
#include "app.h"
#include "board.h"
#include "log.h"
#include "queue.h"
#include "task.h"

extern QueueHandle_t g_sniff_q;

static const uint32_t ID_CMD = CANP_BASE_CMD + NODE_ID;
static const uint32_t ID_ACK = CANP_BASE_ACK + NODE_ID;
static const uint32_t ID_HB = CANP_BASE_HEARTBEAT + NODE_ID;
static const uint32_t ID_STATUS = CANP_BASE_STATUS + NODE_ID;

static unsigned n_pass, n_total;

static void drain(void)
{
    canp_frame_t f;
    while (xQueueReceive(g_sniff_q, &f, 0) == pdTRUE) {
    }
}

/* Wait for the next frame with this id; other frames are discarded. */
static bool wait_id(uint32_t id, canp_frame_t *out, uint32_t timeout_ms)
{
    const TickType_t t0 = xTaskGetTickCount();
    const TickType_t limit = pdMS_TO_TICKS(timeout_ms);
    for (;;) {
        const TickType_t used = xTaskGetTickCount() - t0;
        if (used >= limit) {
            return false;
        }
        if (xQueueReceive(g_sniff_q, out, limit - used) != pdTRUE) {
            return false;
        }
        if (out->id == id && !out->ext) {
            return true;
        }
    }
}

static void send_cmd(uint32_t id, uint8_t dlc, uint8_t op, int32_t arg)
{
    canp_frame_t f;
    memset(&f, 0, sizeof(f));
    f.id = id;
    f.dlc = dlc;
    f.data[0] = op;
    canp_put_u32(&f.data[2], (uint32_t)arg);
    (void)app_send(&f);
}

static void hex6(const uint8_t *d, char *out, size_t size)
{
    snprintf(out, size, "%02X %02X %02X %02X %02X %02X", d[0], d[1], d[2], d[3], d[4], d[5]);
}

static void result(const char *id, const char *what, bool ok, const char *detail)
{
    n_total++;
    if (ok) {
        n_pass++;
    }
    log_printf("looptest %s %s: %s%s%s", id, what, ok ? "PASS" : "FAIL", detail[0] ? " " : "",
               detail);
}

/* send a command and compare the 6 ACK bytes */
static void expect_ack(const char *tid, const char *what, uint8_t dlc, uint8_t op, int32_t arg,
                       const uint8_t exp[6])
{
    canp_frame_t f;
    char got[24], want[24], detail[64];
    drain();
    send_cmd(ID_CMD, dlc, op, arg);
    const bool rx = wait_id(ID_ACK, &f, 100);
    hex6(exp, want, sizeof(want));
    if (!rx) {
        snprintf(detail, sizeof(detail), "(no ACK in 100 ms, want [%s])", want);
        result(tid, what, false, detail);
        return;
    }
    hex6(f.data, got, sizeof(got));
    const bool ok = f.dlc == 6 && memcmp(f.data, exp, 6) == 0;
    snprintf(detail, sizeof(detail), "0x%03lX [%s]%s%s%s", (unsigned long)f.id, got,
             ok ? "" : " want [", ok ? "" : want, ok ? "" : "]");
    result(tid, what, ok, detail);
}

/* follow STATUS frames until actual == target; report time since t0 */
static bool follow_status(int32_t target, uint32_t timeout_ms, uint32_t *t_reach,
                          bool *saw_between, int32_t from)
{
    const TickType_t t0 = xTaskGetTickCount();
    canp_frame_t f;
    *saw_between = false;
    while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(timeout_ms)) {
        if (!wait_id(ID_STATUS, &f, 200)) {
            return false;
        }
        const int32_t act = (int32_t)canp_get_u32(&f.data[4]);
        const int32_t lo = from < target ? from : target;
        const int32_t hi = from < target ? target : from;
        if (act > lo && act < hi) {
            *saw_between = true;
        }
        if (act == target) {
            *t_reach = (uint32_t)(xTaskGetTickCount() - t0);
            return true;
        }
    }
    return false;
}

void looptest_task(void *arg)
{
    (void)arg;
    char detail[80];
    canp_frame_t f;

    vTaskDelay(pdMS_TO_TICKS(300)); /* let the boot log drain first */
    log_printf("looptest: start (CAN silent loopback, node %u)", (unsigned)NODE_ID);

    /* L-01 */
    const uint8_t a1[6] = {0x01, 0x00, 0x78, 0x56, 0x34, 0x12};
    expect_ack("L-01", "PING echo", 6, CANP_OP_PING, 0x12345678, a1);

    /* L-02 */
    const uint8_t a2[6] = {0x02, 0x00, 0xDC, 0x05, 0x00, 0x00};
    expect_ack("L-02", "SET_SPEED 1500", 6, CANP_OP_SET_SPEED, 1500, a2);

    /* L-03 motor ramp 0 -> 1500 at 2000 rpm/s = 750 ms (STATUS every 100 ms) */
    {
        uint32_t t = 0;
        bool between = false;
        const bool reached = follow_status(1500, 2000, &t, &between, 0);
        const bool ok = reached && between && t >= 650u && t <= 950u;
        snprintf(detail, sizeof(detail), "(reached=%d after %lu ms, ramp seen=%d; want 650..950)",
                 reached, (unsigned long)t, between);
        result("L-03", "motor ramp up", ok, detail);
    }

    /* L-04 */
    const uint8_t a4[6] = {0x02, 0x03, 0xDC, 0x05, 0x00, 0x00};
    expect_ack("L-04", "SET_SPEED 7000 rejected", 6, CANP_OP_SET_SPEED, 7000, a4);

    /* L-05 STOP and ramp down */
    const uint8_t a5[6] = {0x03, 0x00, 0x00, 0x00, 0x00, 0x00};
    expect_ack("L-05", "STOP", 6, CANP_OP_STOP, 0, a5);
    {
        uint32_t t = 0;
        bool between = false;
        const bool reached = follow_status(0, 2000, &t, &between, 1500);
        const bool ok = reached && between && t >= 650u && t <= 950u;
        snprintf(detail, sizeof(detail), "(reached 0 after %lu ms, ramp seen=%d)",
                 (unsigned long)t, between);
        result("L-06", "motor ramp down", ok, detail);
    }

    /* L-07 heartbeat content and timing over 1 s */
    {
        drain();
        unsigned count = 0, bad = 0;
        uint16_t prev_seq = 0;
        uint32_t prev_up = 0, dmin = UINT32_MAX, dmax = 0;
        const TickType_t t0 = xTaskGetTickCount();
        while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(1000)) {
            if (!wait_id(ID_HB, &f, 200)) {
                break;
            }
            const uint16_t seq = canp_get_u16(&f.data[2]);
            const uint32_t up = canp_get_u32(&f.data[4]);
            if (f.dlc != 8 || f.data[0] != CANP_STATE_READY || f.data[1] != 0) {
                bad++;
            }
            if (count > 0) {
                if ((uint16_t)(prev_seq + 1u) != seq) {
                    bad++;
                }
                const uint32_t d = up - prev_up;
                if (d < dmin) dmin = d;
                if (d > dmax) dmax = d;
            }
            prev_seq = seq;
            prev_up = up;
            count++;
        }
        const bool ok = count >= 9 && count <= 11 && bad == 0 && dmin >= 99 && dmax <= 101;
        snprintf(detail, sizeof(detail), "(%u frames, %u bad, uptime step %lu..%lu ms, last seq %u)",
                 count, bad, (unsigned long)(dmin == UINT32_MAX ? 0 : dmin), (unsigned long)dmax,
                 prev_seq);
        result("L-07", "heartbeat 0x701", ok, detail);
    }

    /* L-08 malformed commands */
    const uint8_t a8a[6] = {0x01, 0x01, 0x00, 0x00, 0x00, 0x00};
    expect_ack("L-08", "wrong DLC -> BAD_DLC", 2, CANP_OP_PING, 0, a8a);
    const uint8_t a8b[6] = {0x7E, 0x02, 0x00, 0x00, 0x00, 0x00};
    expect_ack("L-09", "unknown opcode -> BAD_OPCODE", 6, 0x7E, 0, a8b);

    /* L-10 command for another node is ignored */
    {
        drain();
        send_cmd(ID_CMD + 1u, 6, CANP_OP_PING, 1);
        const bool got = wait_id(ID_ACK, &f, 150) || wait_id(ID_ACK + 1u, &f, 1);
        result("L-10", "other node id ignored", !got, got ? "(unexpected ACK)" : "");
    }

    /* L-11 fault path: simulated bus-off -> FAULT -> refuse -> CLEAR_FAULT */
    {
        drain();
        app_inject_err(CANP_ERR_BUS_OFF);
        const bool hb1 = wait_id(ID_HB, &f, 250);
        const bool fault_hb = hb1 && f.data[0] == CANP_STATE_FAULT && (f.data[1] & CANP_ERR_BUS_OFF);
        snprintf(detail, sizeof(detail), "(heartbeat [0]=%02X [1]=%02X)", hb1 ? f.data[0] : 0xFF,
                 hb1 ? f.data[1] : 0xFF);
        result("L-11", "injected bus-off -> FAULT in heartbeat", fault_hb, detail);
    }
    const uint8_t a12[6] = {0x02, 0x04, 0x00, 0x00, 0x00, 0x00};
    expect_ack("L-12", "SET_SPEED refused in FAULT", 6, CANP_OP_SET_SPEED, 100, a12);
    const uint8_t a13[6] = {0x04, 0x00, 0x00, 0x00, 0x00, 0x00};
    expect_ack("L-13", "CLEAR_FAULT", 6, CANP_OP_CLEAR_FAULT, 0, a13);
    {
        drain();
        const bool hb2 = wait_id(ID_HB, &f, 250);
        const bool ok = hb2 && f.data[0] == CANP_STATE_READY && f.data[1] == 0;
        snprintf(detail, sizeof(detail), "(heartbeat [0]=%02X [1]=%02X)", hb2 ? f.data[0] : 0xFF,
                 hb2 ? f.data[1] : 0xFF);
        result("L-14", "READY again after CLEAR_FAULT", ok, detail);
    }

    log_printf("looptest: done, %u/%u PASS", n_pass, n_total);
    for (;;) {
        /* keep draining so later frames are not silently dropped by can_rx */
        drain();
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

#endif /* LOOPBACK_TEST */

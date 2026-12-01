#include "canproto.h"

#include <stddef.h>
#include <string.h>

/* ---- id helpers --------------------------------------------------------- */
bool canp_node_id_valid(uint8_t node_id)
{
    return node_id >= CANP_NODE_ID_MIN && node_id <= CANP_NODE_ID_MAX;
}

uint32_t canp_make_id(uint32_t base, uint8_t node_id)
{
    return base + node_id;
}

/* ---- little-endian helpers ---------------------------------------------- */
void canp_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

void canp_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)(v >> 24);
}

uint16_t canp_get_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

uint32_t canp_get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* ---- node logic --------------------------------------------------------- */
#define LATCHED_FAULTS (CANP_ERR_SELFTEST | CANP_ERR_BUS_OFF)

bool canp_node_init(canp_node_t *n, uint8_t node_id)
{
    if (n == NULL || !canp_node_id_valid(node_id)) {
        return false;
    }
    memset(n, 0, sizeof(*n));
    n->node_id = node_id;
    n->state = CANP_STATE_INIT;
    return true;
}

void canp_node_start(canp_node_t *n)
{
    if (n->state == CANP_STATE_INIT) {
        n->state = CANP_STATE_READY;
    }
}

void canp_node_set_err(canp_node_t *n, uint8_t flags)
{
    n->err_flags |= flags;
    if (flags & LATCHED_FAULTS) {
        n->state = CANP_STATE_FAULT;
        n->speed_rpm = 0;
    }
}

void canp_node_clear_err(canp_node_t *n, uint8_t flags)
{
    n->err_flags &= (uint8_t)~flags;
}

static void build_ack(const canp_node_t *n, uint8_t opcode, canp_status_t st,
                      int32_t value, canp_frame_t *reply)
{
    memset(reply, 0, sizeof(*reply));
    reply->id = canp_make_id(CANP_BASE_ACK, n->node_id);
    reply->dlc = CANP_DLC_ACK;
    reply->data[0] = opcode;
    reply->data[1] = (uint8_t)st;
    canp_put_u32(&reply->data[2], (uint32_t)value);
}

bool canp_node_handle(canp_node_t *n, const canp_frame_t *rx, canp_frame_t *reply)
{
    if (n == NULL || rx == NULL || reply == NULL) {
        return false;
    }
    if (rx->ext || rx->rtr || rx->id != canp_make_id(CANP_BASE_CMD, n->node_id)) {
        return false;
    }

    n->rx_cmds++;

    if (rx->dlc != CANP_DLC_CMD) {
        n->rx_bad++;
        build_ack(n, rx->dlc >= 1 ? rx->data[0] : 0u, CANP_ST_BAD_DLC, 0, reply);
        return true;
    }

    const uint8_t op = rx->data[0];
    const int32_t arg = (int32_t)canp_get_u32(&rx->data[2]);
    canp_status_t st = CANP_ST_OK;
    int32_t value = 0;

    switch (op) {
    case CANP_OP_PING:
        value = arg;
        break;

    case CANP_OP_SET_SPEED:
        if (n->state == CANP_STATE_FAULT) {
            st = CANP_ST_FAULT;
        } else if (arg < -CANP_SPEED_LIMIT_RPM || arg > CANP_SPEED_LIMIT_RPM) {
            st = CANP_ST_OUT_OF_RANGE;
        } else {
            n->speed_rpm = arg;
            n->state = (arg != 0) ? CANP_STATE_RUNNING : CANP_STATE_READY;
        }
        value = n->speed_rpm;
        break;

    case CANP_OP_STOP:
        n->speed_rpm = 0;
        if (n->state == CANP_STATE_RUNNING) {
            n->state = CANP_STATE_READY;
        }
        value = 0;
        break;

    case CANP_OP_CLEAR_FAULT:
        canp_node_clear_err(n, LATCHED_FAULTS | CANP_ERR_TX_OVERFLOW);
        if (n->state == CANP_STATE_FAULT) {
            n->state = CANP_STATE_READY;
        }
        n->speed_rpm = 0;
        value = 0;
        break;

    default:
        st = CANP_ST_BAD_OPCODE;
        break;
    }

    if (st != CANP_ST_OK) {
        n->rx_bad++;
    }
    build_ack(n, op, st, value, reply);
    return true;
}

void canp_node_heartbeat(canp_node_t *n, uint32_t uptime_ms, canp_frame_t *out)
{
    memset(out, 0, sizeof(*out));
    out->id = canp_make_id(CANP_BASE_HEARTBEAT, n->node_id);
    out->dlc = CANP_DLC_HEARTBEAT;
    out->data[0] = n->state;
    out->data[1] = n->err_flags;
    canp_put_u16(&out->data[2], n->hb_seq);
    canp_put_u32(&out->data[4], uptime_ms);
    n->hb_seq++;
}

void canp_node_status(const canp_node_t *n, int32_t actual_rpm, canp_frame_t *out)
{
    memset(out, 0, sizeof(*out));
    out->id = canp_make_id(CANP_BASE_STATUS, n->node_id);
    out->dlc = CANP_DLC_STATUS;
    canp_put_u32(&out->data[0], (uint32_t)n->speed_rpm);
    canp_put_u32(&out->data[4], (uint32_t)actual_rpm);
}

/* ---- bxCAN bit timing --------------------------------------------------- */
bool canp_bit_timing(uint32_t pclk_hz, uint32_t bitrate, uint16_t target_permille,
                     canp_bit_timing_t *out)
{
    if (out == NULL || pclk_hz == 0u || bitrate == 0u) {
        return false;
    }

    bool found = false;
    unsigned best_diff = 0xFFFFu;

    /* bxCAN: 1 sync tq + BS1 (1..16) + BS2 (1..8) => 3..25 tq; use >= 8 */
    for (unsigned ntq = 25u; ntq >= 8u; ntq--) {
        const uint64_t div = (uint64_t)bitrate * ntq;
        if ((uint64_t)pclk_hz % div != 0u) {
            continue;
        }
        const uint64_t presc = (uint64_t)pclk_hz / div;
        if (presc < 1u || presc > 1024u) {
            continue;
        }
        for (unsigned bs2 = 1u; bs2 <= 8u; bs2++) {
            const unsigned bs1 = ntq - 1u - bs2;
            if (bs1 < 1u || bs1 > 16u) {
                continue;
            }
            const unsigned sp = ((1u + bs1) * 1000u + ntq / 2u) / ntq;
            const unsigned diff = sp > target_permille ? sp - target_permille
                                                       : target_permille - sp;
            if (diff < best_diff) {
                best_diff = diff;
                found = true;
                out->prescaler = (uint16_t)presc;
                out->bs1 = (uint8_t)bs1;
                out->bs2 = (uint8_t)bs2;
                out->sjw = 1u;
                out->sample_permille = (uint16_t)sp;
            }
        }
    }
    return found;
}

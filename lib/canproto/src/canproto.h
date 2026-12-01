/*
 * canproto — Stage 1 CAN protocol for the motor node.
 *
 * Hardware-independent: no HAL includes, so it builds and runs in the
 * native (host) unit tests as well as on the STM32F407.
 *
 * Identifiers (11-bit standard, CANopen-style base + node id):
 *   0x200 + node  CMD        host -> node   DLC 6
 *   0x180 + node  ACK        node -> host   DLC 6
 *   0x700 + node  HEARTBEAT  node -> host   DLC 8, every CANP_HEARTBEAT_PERIOD_MS
 *   0x280 + node  STATUS     node -> host   DLC 8, with every heartbeat:
 *                 [0..3] setpoint rpm (int32), [4..7] actual rpm (int32)
 *
 * All multi-byte fields are little-endian.
 */
#ifndef CANPROTO_H
#define CANPROTO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- identifiers ------------------------------------------------------ */
#define CANP_BASE_CMD        0x200u
#define CANP_BASE_ACK        0x180u
#define CANP_BASE_HEARTBEAT  0x700u
#define CANP_BASE_STATUS     0x280u

#define CANP_NODE_ID_MIN     1u
#define CANP_NODE_ID_MAX     127u

#define CANP_HEARTBEAT_PERIOD_MS 100u

#define CANP_DLC_CMD         6u
#define CANP_DLC_ACK         6u
#define CANP_DLC_HEARTBEAT   8u
#define CANP_DLC_STATUS      8u

/* Stage 1 only stores the setpoint; the limit is enforced here already. */
#define CANP_SPEED_LIMIT_RPM 6000

/* ---- frame -------------------------------------------------------------- */
typedef struct {
    uint32_t id;      /* 11-bit or 29-bit identifier */
    bool     ext;     /* true = 29-bit extended id */
    bool     rtr;     /* remote frame */
    uint8_t  dlc;     /* 0..8 */
    uint8_t  data[8];
} canp_frame_t;

/* ---- commands / status -------------------------------------------------- */
typedef enum {
    CANP_OP_PING      = 0x01, /* arg echoed back */
    CANP_OP_SET_SPEED = 0x02, /* arg = setpoint in rpm, |arg| <= limit */
    CANP_OP_STOP      = 0x03, /* setpoint = 0 */
    CANP_OP_CLEAR_FAULT = 0x04
} canp_opcode_t;

typedef enum {
    CANP_ST_OK           = 0x00,
    CANP_ST_BAD_DLC      = 0x01,
    CANP_ST_BAD_OPCODE   = 0x02,
    CANP_ST_OUT_OF_RANGE = 0x03,
    CANP_ST_FAULT        = 0x04  /* node is in FAULT, command refused */
} canp_status_t;

typedef enum {
    CANP_STATE_INIT    = 0,
    CANP_STATE_READY   = 1,
    CANP_STATE_RUNNING = 2, /* setpoint != 0 */
    CANP_STATE_FAULT   = 3
} canp_state_t;

/* error flags reported in the heartbeat */
#define CANP_ERR_SELFTEST     0x01u /* loopback self-test at boot failed */
#define CANP_ERR_PASSIVE      0x02u /* bxCAN error-passive */
#define CANP_ERR_BUS_OFF      0x04u /* bxCAN bus-off (seen since last clear) */
#define CANP_ERR_TX_OVERFLOW  0x08u /* no free TX mailbox when sending */

typedef struct {
    uint8_t  node_id;
    uint8_t  state;          /* canp_state_t */
    uint8_t  err_flags;      /* CANP_ERR_* */
    uint16_t hb_seq;         /* heartbeat sequence counter, wraps */
    int32_t  speed_rpm;      /* current setpoint */
    uint32_t rx_cmds;        /* commands addressed to us */
    uint32_t rx_bad;         /* commands rejected */
} canp_node_t;

/* ---- id helpers --------------------------------------------------------- */
bool     canp_node_id_valid(uint8_t node_id);
uint32_t canp_make_id(uint32_t base, uint8_t node_id);

/* ---- little-endian helpers (exposed for tests) -------------------------- */
void     canp_put_u16(uint8_t *p, uint16_t v);
void     canp_put_u32(uint8_t *p, uint32_t v);
uint16_t canp_get_u16(const uint8_t *p);
uint32_t canp_get_u32(const uint8_t *p);

/* ---- node logic --------------------------------------------------------- */
/* Returns false if node_id is invalid. State starts as INIT. */
bool canp_node_init(canp_node_t *n, uint8_t node_id);

/* Call once CAN is running: INIT -> READY (a FAULT state is kept). */
void canp_node_start(canp_node_t *n);

/* Raise / clear error flags. SELFTEST and BUS_OFF force state FAULT. */
void canp_node_set_err(canp_node_t *n, uint8_t flags);
void canp_node_clear_err(canp_node_t *n, uint8_t flags);

/*
 * Feed one received frame. Returns true and fills *reply when an ACK must
 * be sent. Frames not addressed to this node (other ids, extended ids,
 * remote frames) are ignored and return false.
 */
bool canp_node_handle(canp_node_t *n, const canp_frame_t *rx, canp_frame_t *reply);

/* Build the next heartbeat frame and advance hb_seq. */
void canp_node_heartbeat(canp_node_t *n, uint32_t uptime_ms, canp_frame_t *out);

/* Build the STATUS frame: setpoint from the node, actual speed from the motor. */
void canp_node_status(const canp_node_t *n, int32_t actual_rpm, canp_frame_t *out);

/* ---- bxCAN bit timing --------------------------------------------------- */
typedef struct {
    uint16_t prescaler;   /* 1..1024 */
    uint8_t  bs1;         /* time segment 1 in tq, 1..16 */
    uint8_t  bs2;         /* time segment 2 in tq, 1..8 */
    uint8_t  sjw;         /* resync jump width in tq, 1..4 */
    uint16_t sample_permille; /* (1 + bs1) / (1 + bs1 + bs2), in 0.1 % */
} canp_bit_timing_t;

/*
 * Find bxCAN bit timing for an exact bitrate from the APB1 clock, choosing
 * the sample point closest to target_permille (875 = 87.5 %). Ties prefer
 * more time quanta per bit. Returns false if no exact setting exists.
 */
bool canp_bit_timing(uint32_t pclk_hz, uint32_t bitrate, uint16_t target_permille,
                     canp_bit_timing_t *out);

#ifdef __cplusplus
}
#endif

#endif /* CANPROTO_H */

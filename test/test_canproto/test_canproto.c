/*
 * Native unit tests for lib/canproto. Run with:  pio test -e native
 * Test ids (U-xx) are referenced from docs/TESTS.md.
 */
#include <string.h>
#include <unity.h>

#include "canproto.h"

static canp_node_t node;
static canp_frame_t reply;

void setUp(void)
{
    TEST_ASSERT_TRUE(canp_node_init(&node, 1));
    canp_node_start(&node);
    memset(&reply, 0xA5, sizeof(reply));
}

void tearDown(void) {}

static canp_frame_t cmd(uint8_t node_id, uint8_t op, int32_t arg)
{
    canp_frame_t f;
    memset(&f, 0, sizeof(f));
    f.id = canp_make_id(CANP_BASE_CMD, node_id);
    f.dlc = CANP_DLC_CMD;
    f.data[0] = op;
    canp_put_u32(&f.data[2], (uint32_t)arg);
    return f;
}

static void assert_ack(uint8_t op, canp_status_t st, int32_t value)
{
    TEST_ASSERT_EQUAL_HEX32(0x181, reply.id);
    TEST_ASSERT_FALSE(reply.ext);
    TEST_ASSERT_EQUAL_UINT8(CANP_DLC_ACK, reply.dlc);
    TEST_ASSERT_EQUAL_HEX8(op, reply.data[0]);
    TEST_ASSERT_EQUAL_HEX8(st, reply.data[1]);
    TEST_ASSERT_EQUAL_INT32(value, (int32_t)canp_get_u32(&reply.data[2]));
}

/* U-01 node id range and identifier layout */
static void test_u01_ids(void)
{
    canp_node_t n;
    TEST_ASSERT_FALSE(canp_node_init(&n, 0));
    TEST_ASSERT_FALSE(canp_node_init(&n, 128));
    TEST_ASSERT_TRUE(canp_node_init(&n, 127));
    TEST_ASSERT_EQUAL_HEX32(0x201, canp_make_id(CANP_BASE_CMD, 1));
    TEST_ASSERT_EQUAL_HEX32(0x181, canp_make_id(CANP_BASE_ACK, 1));
    TEST_ASSERT_EQUAL_HEX32(0x77F, canp_make_id(CANP_BASE_HEARTBEAT, 127));
}

/* U-02 little-endian packing round trip */
static void test_u02_le(void)
{
    uint8_t b[4];
    canp_put_u32(b, 0x12345678u);
    TEST_ASSERT_EQUAL_HEX8(0x78, b[0]);
    TEST_ASSERT_EQUAL_HEX8(0x12, b[3]);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, canp_get_u32(b));
    canp_put_u16(b, 0xBEEF);
    TEST_ASSERT_EQUAL_HEX8(0xEF, b[0]);
    TEST_ASSERT_EQUAL_HEX16(0xBEEF, canp_get_u16(b));
}

/* U-03 heartbeat layout and sequence wrap */
static void test_u03_heartbeat(void)
{
    canp_frame_t hb;
    node.hb_seq = 0xFFFF;
    canp_node_set_err(&node, CANP_ERR_PASSIVE);
    canp_node_heartbeat(&node, 0x01020304u, &hb);
    TEST_ASSERT_EQUAL_HEX32(0x701, hb.id);
    TEST_ASSERT_EQUAL_UINT8(8, hb.dlc);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_READY, hb.data[0]);
    TEST_ASSERT_EQUAL_HEX8(CANP_ERR_PASSIVE, hb.data[1]);
    TEST_ASSERT_EQUAL_HEX16(0xFFFF, canp_get_u16(&hb.data[2]));
    TEST_ASSERT_EQUAL_HEX32(0x01020304u, canp_get_u32(&hb.data[4]));
    canp_node_heartbeat(&node, 0, &hb);
    TEST_ASSERT_EQUAL_HEX16(0x0000, canp_get_u16(&hb.data[2]));
}

/* U-04 PING echoes its argument */
static void test_u04_ping(void)
{
    canp_frame_t f = cmd(1, CANP_OP_PING, -123456);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_PING, CANP_ST_OK, -123456);
    TEST_ASSERT_EQUAL_UINT32(1, node.rx_cmds);
    TEST_ASSERT_EQUAL_UINT32(0, node.rx_bad);
}

/* U-05 SET_SPEED within limits -> RUNNING, STOP -> READY */
static void test_u05_set_speed_stop(void)
{
    canp_frame_t f = cmd(1, CANP_OP_SET_SPEED, 1500);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_SET_SPEED, CANP_ST_OK, 1500);
    TEST_ASSERT_EQUAL_INT32(1500, node.speed_rpm);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_RUNNING, node.state);

    f = cmd(1, CANP_OP_SET_SPEED, -CANP_SPEED_LIMIT_RPM);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_SET_SPEED, CANP_ST_OK, -CANP_SPEED_LIMIT_RPM);

    f = cmd(1, CANP_OP_STOP, 0);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_STOP, CANP_ST_OK, 0);
    TEST_ASSERT_EQUAL_INT32(0, node.speed_rpm);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_READY, node.state);
}

/* U-06 SET_SPEED out of range is rejected and setpoint is kept */
static void test_u06_out_of_range(void)
{
    canp_frame_t f = cmd(1, CANP_OP_SET_SPEED, 1000);
    canp_node_handle(&node, &f, &reply);
    f = cmd(1, CANP_OP_SET_SPEED, CANP_SPEED_LIMIT_RPM + 1);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_SET_SPEED, CANP_ST_OUT_OF_RANGE, 1000);
    TEST_ASSERT_EQUAL_INT32(1000, node.speed_rpm);
    TEST_ASSERT_EQUAL_UINT32(1, node.rx_bad);
}

/* U-07 wrong DLC and unknown opcode are NACKed */
static void test_u07_bad_dlc_opcode(void)
{
    canp_frame_t f = cmd(1, CANP_OP_PING, 0);
    f.dlc = 2;
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_PING, CANP_ST_BAD_DLC, 0);

    f.dlc = 0;
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(0, CANP_ST_BAD_DLC, 0);

    f = cmd(1, 0x7E, 0);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(0x7E, CANP_ST_BAD_OPCODE, 0);
    TEST_ASSERT_EQUAL_UINT32(3, node.rx_bad);
}

/* U-08 frames not addressed to this node are ignored */
static void test_u08_ignore_foreign(void)
{
    canp_frame_t f = cmd(2, CANP_OP_SET_SPEED, 100);
    TEST_ASSERT_FALSE(canp_node_handle(&node, &f, &reply));

    f = cmd(1, CANP_OP_SET_SPEED, 100);
    f.ext = true;
    TEST_ASSERT_FALSE(canp_node_handle(&node, &f, &reply));

    f = cmd(1, CANP_OP_SET_SPEED, 100);
    f.rtr = true;
    TEST_ASSERT_FALSE(canp_node_handle(&node, &f, &reply));

    f = cmd(1, CANP_OP_SET_SPEED, 100);
    f.id = canp_make_id(CANP_BASE_HEARTBEAT, 1);
    TEST_ASSERT_FALSE(canp_node_handle(&node, &f, &reply));

    TEST_ASSERT_EQUAL_INT32(0, node.speed_rpm);
    TEST_ASSERT_EQUAL_UINT32(0, node.rx_cmds);
}

/* U-09 latched fault blocks SET_SPEED until CLEAR_FAULT */
static void test_u09_fault(void)
{
    canp_frame_t f = cmd(1, CANP_OP_SET_SPEED, 2000);
    canp_node_handle(&node, &f, &reply);

    canp_node_set_err(&node, CANP_ERR_BUS_OFF);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_FAULT, node.state);
    TEST_ASSERT_EQUAL_INT32(0, node.speed_rpm);

    f = cmd(1, CANP_OP_SET_SPEED, 2000);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_SET_SPEED, CANP_ST_FAULT, 0);

    /* PASSIVE is live status, not cleared by CLEAR_FAULT */
    canp_node_set_err(&node, CANP_ERR_PASSIVE);
    f = cmd(1, CANP_OP_CLEAR_FAULT, 0);
    TEST_ASSERT_TRUE(canp_node_handle(&node, &f, &reply));
    assert_ack(CANP_OP_CLEAR_FAULT, CANP_ST_OK, 0);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_READY, node.state);
    TEST_ASSERT_EQUAL_HEX8(CANP_ERR_PASSIVE, node.err_flags);

    f = cmd(1, CANP_OP_SET_SPEED, 2000);
    canp_node_handle(&node, &f, &reply);
    assert_ack(CANP_OP_SET_SPEED, CANP_ST_OK, 2000);
}

/* U-10 start keeps a FAULT raised before CAN came up */
static void test_u10_start_keeps_fault(void)
{
    canp_node_t n;
    canp_node_init(&n, 5);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_INIT, n.state);
    canp_node_set_err(&n, CANP_ERR_SELFTEST);
    canp_node_start(&n);
    TEST_ASSERT_EQUAL_UINT8(CANP_STATE_FAULT, n.state);
}

/* U-11 bit timing for the DISC1 APB1 clock (42 MHz) */
static void test_u11_bit_timing(void)
{
    canp_bit_timing_t bt;

    TEST_ASSERT_TRUE(canp_bit_timing(42000000u, 500000u, 875, &bt));
    TEST_ASSERT_EQUAL_UINT16(6, bt.prescaler);
    TEST_ASSERT_EQUAL_UINT8(11, bt.bs1);
    TEST_ASSERT_EQUAL_UINT8(2, bt.bs2);
    TEST_ASSERT_EQUAL_UINT8(1, bt.sjw);
    TEST_ASSERT_EQUAL_UINT16(857, bt.sample_permille);

    TEST_ASSERT_TRUE(canp_bit_timing(42000000u, 1000000u, 875, &bt));
    TEST_ASSERT_EQUAL_UINT16(3, bt.prescaler);
    TEST_ASSERT_EQUAL_UINT8(11, bt.bs1);
    TEST_ASSERT_EQUAL_UINT8(2, bt.bs2);

    TEST_ASSERT_TRUE(canp_bit_timing(42000000u, 250000u, 875, &bt));
    TEST_ASSERT_EQUAL_UINT16(21, bt.prescaler);
    TEST_ASSERT_EQUAL_UINT8(6, bt.bs1);
    TEST_ASSERT_EQUAL_UINT8(1, bt.bs2);
    TEST_ASSERT_EQUAL_UINT16(875, bt.sample_permille);

    /* exact 87.5 % with 16 tq preferred over 8 tq */
    TEST_ASSERT_TRUE(canp_bit_timing(42000000u, 125000u, 875, &bt));
    TEST_ASSERT_EQUAL_UINT16(21, bt.prescaler);
    TEST_ASSERT_EQUAL_UINT8(13, bt.bs1);
    TEST_ASSERT_EQUAL_UINT8(2, bt.bs2);

    /* every bitrate must reproduce exactly */
    const uint32_t rates[] = {125000u, 250000u, 500000u, 1000000u};
    for (unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        TEST_ASSERT_TRUE(canp_bit_timing(42000000u, rates[i], 875, &bt));
        TEST_ASSERT_EQUAL_UINT32(rates[i],
                                 42000000u / ((uint32_t)bt.prescaler * (1u + bt.bs1 + bt.bs2)));
    }
}

/* U-12 impossible bit timings are rejected */
static void test_u12_bit_timing_invalid(void)
{
    canp_bit_timing_t bt;
    TEST_ASSERT_FALSE(canp_bit_timing(42000000u, 1100000u, 875, &bt)); /* not exact */
    TEST_ASSERT_FALSE(canp_bit_timing(42000000u, 1000u, 875, &bt));    /* prescaler > 1024 */
    TEST_ASSERT_FALSE(canp_bit_timing(0u, 500000u, 875, &bt));
    TEST_ASSERT_FALSE(canp_bit_timing(42000000u, 0u, 875, &bt));
    TEST_ASSERT_FALSE(canp_bit_timing(42000000u, 500000u, 875, NULL));
}

/* U-13 STATUS frame carries setpoint and actual speed (signed, LE) */
static void test_u13_status(void)
{
    canp_frame_t f = cmd(1, CANP_OP_SET_SPEED, -1500);
    canp_node_handle(&node, &f, &reply);

    canp_frame_t st;
    canp_node_status(&node, -742, &st);
    TEST_ASSERT_EQUAL_HEX32(0x281, st.id);
    TEST_ASSERT_EQUAL_UINT8(CANP_DLC_STATUS, st.dlc);
    TEST_ASSERT_EQUAL_INT32(-1500, (int32_t)canp_get_u32(&st.data[0]));
    TEST_ASSERT_EQUAL_INT32(-742, (int32_t)canp_get_u32(&st.data[4]));
    TEST_ASSERT_EQUAL_HEX8(0x24, st.data[0]); /* -1500 = 0xFFFFFA24 */
    TEST_ASSERT_EQUAL_HEX8(0xFF, st.data[3]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_u01_ids);
    RUN_TEST(test_u02_le);
    RUN_TEST(test_u03_heartbeat);
    RUN_TEST(test_u04_ping);
    RUN_TEST(test_u05_set_speed_stop);
    RUN_TEST(test_u06_out_of_range);
    RUN_TEST(test_u07_bad_dlc_opcode);
    RUN_TEST(test_u08_ignore_foreign);
    RUN_TEST(test_u09_fault);
    RUN_TEST(test_u10_start_keeps_fault);
    RUN_TEST(test_u11_bit_timing);
    RUN_TEST(test_u12_bit_timing_invalid);
    RUN_TEST(test_u13_status);
    return UNITY_END();
}

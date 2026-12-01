/*
 * Native unit tests for lib/motorsim (M-xx in docs/TESTS.md).
 * Run with:  pio test -e native
 */
#include <unity.h>

#include "motorsim.h"

#define ACCEL 2000 /* rpm/s, same as the firmware */

static motorsim_t m;

void setUp(void) { motorsim_init(&m, ACCEL); }
void tearDown(void) {}

/* M-01 starts at rest and stays there with setpoint 0 */
static void test_m01_rest(void)
{
    TEST_ASSERT_EQUAL_INT32(0, motorsim_rpm(&m));
    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_EQUAL_INT32(0, motorsim_step(&m, 0, 1));
    }
}

/* M-02 0 -> 1500 rpm at 2000 rpm/s takes exactly 750 ms, then holds */
static void test_m02_ramp_up(void)
{
    int32_t rpm = 0;
    for (int i = 0; i < 749; i++) {
        rpm = motorsim_step(&m, 1500, 1);
    }
    TEST_ASSERT_EQUAL_INT32(1498, rpm);
    TEST_ASSERT_EQUAL_INT32(1500, motorsim_step(&m, 1500, 1));
    for (int i = 0; i < 100; i++) {
        TEST_ASSERT_EQUAL_INT32(1500, motorsim_step(&m, 1500, 1));
    }
}

/* M-03 reversal 1500 -> -1500 takes 1500 ms and passes through 0 */
static void test_m03_reverse(void)
{
    motorsim_step(&m, 1500, 750);
    TEST_ASSERT_EQUAL_INT32(1500, motorsim_rpm(&m));
    TEST_ASSERT_EQUAL_INT32(0, motorsim_step(&m, -1500, 750));
    TEST_ASSERT_EQUAL_INT32(-1498, motorsim_step(&m, -1500, 749));
    TEST_ASSERT_EQUAL_INT32(-1500, motorsim_step(&m, -1500, 1));
}

/* M-04 big steps land exactly on target, dt = 0 changes nothing */
static void test_m04_big_and_zero_steps(void)
{
    TEST_ASSERT_EQUAL_INT32(0, motorsim_step(&m, 6000, 0));
    TEST_ASSERT_EQUAL_INT32(6000, motorsim_step(&m, 6000, 0xFFFFFFFFu)); /* no overflow */
    TEST_ASSERT_EQUAL_INT32(6000, motorsim_step(&m, 6000, 10));
}

/* M-05 sub-rpm accelerations accumulate instead of being lost */
static void test_m05_precision(void)
{
    motorsim_init(&m, 100); /* 0.1 rpm per ms */
    for (int i = 0; i < 9; i++) {
        TEST_ASSERT_EQUAL_INT32(0, motorsim_step(&m, 50, 1));
    }
    TEST_ASSERT_EQUAL_INT32(1, motorsim_step(&m, 50, 1));
    motorsim_init(&m, -5); /* clamped to 1 rpm/s */
    TEST_ASSERT_EQUAL_INT32(1, motorsim_step(&m, 10, 1000));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_m01_rest);
    RUN_TEST(test_m02_ramp_up);
    RUN_TEST(test_m03_reverse);
    RUN_TEST(test_m04_big_and_zero_steps);
    RUN_TEST(test_m05_precision);
    return UNITY_END();
}

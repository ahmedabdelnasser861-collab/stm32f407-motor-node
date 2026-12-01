#include "motorsim.h"

#include <stddef.h>

void motorsim_init(motorsim_t *m, int32_t accel_rpm_per_s)
{
    m->actual_mrpm = 0;
    m->accel_rpm_per_s = accel_rpm_per_s > 0 ? accel_rpm_per_s : 1;
}

int32_t motorsim_rpm(const motorsim_t *m)
{
    return (int32_t)(m->actual_mrpm / 1000);
}

int32_t motorsim_step(motorsim_t *m, int32_t setpoint_rpm, uint32_t dt_ms)
{
    /* rpm/s * ms = milli-rpm */
    const int64_t max_delta = (int64_t)m->accel_rpm_per_s * (int64_t)dt_ms;
    const int64_t target = (int64_t)setpoint_rpm * 1000;
    const int64_t err = target - m->actual_mrpm;

    if (err > max_delta) {
        m->actual_mrpm += max_delta;
    } else if (err < -max_delta) {
        m->actual_mrpm -= max_delta;
    } else {
        m->actual_mrpm = target;
    }
    return motorsim_rpm(m);
}

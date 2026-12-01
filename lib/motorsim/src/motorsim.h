/*
 * motorsim — stand-in for a real motor until Stage 2.
 *
 * Models the actual speed following the setpoint with a constant
 * acceleration limit (no overshoot). Internally in milli-rpm so small
 * time steps do not lose precision. Hardware independent; unit tested
 * on the host.
 */
#ifndef MOTORSIM_H
#define MOTORSIM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int64_t actual_mrpm;      /* actual speed, milli-rpm */
    int32_t accel_rpm_per_s;  /* acceleration limit, > 0 */
} motorsim_t;

/* accel_rpm_per_s <= 0 is clamped to 1. */
void motorsim_init(motorsim_t *m, int32_t accel_rpm_per_s);

/* Advance by dt_ms towards setpoint_rpm; returns the new actual speed (rpm,
 * truncated toward zero). */
int32_t motorsim_step(motorsim_t *m, int32_t setpoint_rpm, uint32_t dt_ms);

int32_t motorsim_rpm(const motorsim_t *m);

#ifdef __cplusplus
}
#endif

#endif /* MOTORSIM_H */

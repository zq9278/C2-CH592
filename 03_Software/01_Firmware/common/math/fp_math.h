#ifndef C2_FP_MATH_H
#define C2_FP_MATH_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Fast math utilities tuned for QingKe V4C (RV32IMAC, 60 MHz, no hardware FPU).
 * Provides both Q16 fixed-point primitives and fast single-precision approximations
 * so the 800 Hz IMU/AHRS/PID loop stays well under 180 us.
 */

#define C2_PI_F          3.14159265f
#define C2_DEG_TO_RAD_F  0.0174532925f
#define C2_RAD_TO_DEG_F  57.2957795f

/* Q16.16 fixed-point helpers */
typedef int32_t q16_t;
#define Q16_SHIFT        16
#define Q16_ONE          (1 << Q16_SHIFT)
#define Q16_FROM_INT(x)  ((q16_t)(x) << Q16_SHIFT)
#define Q16_TO_INT(x)    ((x) >> Q16_SHIFT)
#define Q16_MUL(a, b)    ((q16_t)(((int64_t)(a) * (int64_t)(b)) >> Q16_SHIFT))

/* Fast integer/Q16 trigonometry: angle in decidegrees (0..3599 -> 0..359.9 deg) */
q16_t c2_sin_q16(int32_t deg10);
q16_t c2_cos_q16(int32_t deg10);

/* Fast inverse square root (Quake III + 2 Newton steps, ~15 cycles vs ~180 for sqrtf) */
float c2_fast_inv_sqrt(float x);

/* Fast atan2f approximation (max error < 0.005 rad = 0.28 deg, zero libm call) */
float c2_fast_atan2f(float y, float x);

/* Fast asinf approximation (max error < 0.005 rad) */
float c2_fast_asinf(float x);

/* Float clamp */
static inline float c2_clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

/* Integer linear mapping with output clamping */
int32_t c2_map_i32(int32_t x, int32_t in_min, int32_t in_max, int32_t out_min, int32_t out_max);

/* Symmetric deadband around 0 for stick input (-1000..+1000) */
int16_t c2_apply_deadband_i16(int16_t val, int16_t deadband);

/* Cubic Expo curve for RC sticks: val in [-1000..+1000], expo in [0..100] (%) */
int16_t c2_apply_expo_i16(int16_t val, uint8_t expo_pct);

/* Rotate 3D vector from sensor frame to FRD body frame (+X=WS2812 Nose, +Y=Right, +Z=Down) */
void c2_align_sensor_i16(const vec3_i16_t *in, vec3_i16_t *out, c2_sensor_align_t align);

/* CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF) */
uint16_t c2_crc16_ccitt(const uint8_t *data, size_t len);

/* CRC-32 (IEEE 802.3, used by DataFlash KV store) */
uint32_t c2_crc32(const uint8_t *data, size_t len);

/* CRC-8 DVB-S2 (poly 0xD5, used by ELRS CRSF protocol) */
uint8_t c2_crc8_dvb_s2(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* C2_FP_MATH_H */

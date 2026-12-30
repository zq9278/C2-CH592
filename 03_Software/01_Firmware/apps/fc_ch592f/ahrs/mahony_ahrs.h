#ifndef C2_MAHONY_AHRS_H
#define C2_MAHONY_AHRS_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int32_t q0, q1, q2, q3; /* unit quaternion, Q28 */
    int32_t ex_int, ey_int, ez_int; /* Q28 rad/s */
    int32_t kp;
    int32_t ki;
    /* Derived Euler angles in FRD body frame (degrees) */
    float roll_deg;    /* +Right wing down */
    float pitch_deg;   /* +Nose up (WS2812 up) */
    float yaw_deg;     /* +CW / Nose right, [-180..+180] */
    float headless_ref_yaw_deg;
} mahony_ahrs_t;

void mahony_init(mahony_ahrs_t *a, float kp, float ki);
void mahony_update(mahony_ahrs_t *a, const vec3_f_t *gyro_dps, const vec3_f_t *acc_g, float dt_s);
void mahony_lock_headless_ref(mahony_ahrs_t *a);
float mahony_get_headless_delta_deg(const mahony_ahrs_t *a);

#ifdef __cplusplus
}
#endif

#endif /* C2_MAHONY_AHRS_H */

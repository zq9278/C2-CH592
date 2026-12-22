#include "ahrs/mahony_ahrs.h"
#include "math/fp_math.h"

void mahony_init(mahony_ahrs_t *a, float kp, float ki) {
    a->q0 = 1.0f; a->q1 = 0.0f; a->q2 = 0.0f; a->q3 = 0.0f;
    a->ex_int = 0.0f; a->ey_int = 0.0f; a->ez_int = 0.0f;
    a->kp = kp;
    a->ki = ki;
    a->roll_deg  = 0.0f;
    a->pitch_deg = 0.0f;
    a->yaw_deg   = 0.0f;
    a->headless_ref_yaw_deg = 0.0f;
}

void mahony_update(mahony_ahrs_t *a, const vec3_f_t *gyro_dps, const vec3_f_t *acc_g, float dt_s) {
    float gx = gyro_dps->x * C2_DEG_TO_RAD_F;
    float gy = gyro_dps->y * C2_DEG_TO_RAD_F;
    float gz = gyro_dps->z * C2_DEG_TO_RAD_F;

    float ax = acc_g->x;
    float ay = acc_g->y;
    float az = acc_g->z;

    /* Gate accel correction when acceleration norm deviates heavily from 1g */
    float norm_sq = ax * ax + ay * ay + az * az;
    if (norm_sq > 0.36f && norm_sq < 2.25f) {
        float inv_norm = c2_fast_inv_sqrt(norm_sq);
        ax *= inv_norm;
        ay *= inv_norm;
        az *= inv_norm;

        /* Estimated upward proper-accel vector [0, 0, -1] rotated into FRD body frame */
        float vx = -2.0f * (a->q1 * a->q3 - a->q0 * a->q2);
        float vy = -2.0f * (a->q0 * a->q1 + a->q2 * a->q3);
        float vz = -(a->q0 * a->q0 - a->q1 * a->q1 - a->q2 * a->q2 + a->q3 * a->q3);

        /* Cross product error: e = a x v */
        float ex = (ay * vz - az * vy);
        float ey = (az * vx - ax * vz);
        float ez = (ax * vy - ay * vx);

        if (a->ki > 0.0f) {
            a->ex_int = c2_clampf(a->ex_int + a->ki * ex * dt_s, -0.25f, 0.25f);
            a->ey_int = c2_clampf(a->ey_int + a->ki * ey * dt_s, -0.25f, 0.25f);
            a->ez_int = c2_clampf(a->ez_int + a->ki * ez * dt_s, -0.25f, 0.25f);
            gx += a->ex_int;
            gy += a->ey_int;
            gz += a->ez_int;
        }
        gx += a->kp * ex;
        gy += a->kp * ey;
        gz += a->kp * ez;
    }

    /* Integrate quaternion rate */
    float half_dt = 0.5f * dt_s;
    float q0 = a->q0, q1 = a->q1, q2 = a->q2, q3 = a->q3;
    a->q0 += (-q1 * gx - q2 * gy - q3 * gz) * half_dt;
    a->q1 += ( q0 * gx + q2 * gz - q3 * gy) * half_dt;
    a->q2 += ( q0 * gy - q1 * gz + q3 * gx) * half_dt;
    a->q3 += ( q0 * gz + q1 * gy - q2 * gx) * half_dt;

    /* Normalize quaternion */
    float q_inv = c2_fast_inv_sqrt(a->q0 * a->q0 + a->q1 * a->q1 + a->q2 * a->q2 + a->q3 * a->q3);
    a->q0 *= q_inv;
    a->q1 *= q_inv;
    a->q2 *= q_inv;
    a->q3 *= q_inv;

    /* Compute FRD Euler angles using fast approximations */
    float sinr_cosp = 2.0f * (a->q0 * a->q1 + a->q2 * a->q3);
    float cosr_cosp = 1.0f - 2.0f * (a->q1 * a->q1 + a->q2 * a->q2);
    a->roll_deg     = c2_fast_atan2f(sinr_cosp, cosr_cosp) * C2_RAD_TO_DEG_F;

    float sinp      = 2.0f * (a->q0 * a->q2 - a->q3 * a->q1);
    a->pitch_deg    = c2_fast_asinf(sinp) * C2_RAD_TO_DEG_F;

    float siny_cosp = 2.0f * (a->q0 * a->q3 + a->q1 * a->q2);
    float cosy_cosp = 1.0f - 2.0f * (a->q2 * a->q2 + a->q3 * a->q3);
    a->yaw_deg      = c2_fast_atan2f(siny_cosp, cosy_cosp) * C2_RAD_TO_DEG_F;
}

void mahony_lock_headless_ref(mahony_ahrs_t *a) {
    a->headless_ref_yaw_deg = a->yaw_deg;
}

float mahony_get_headless_delta_deg(const mahony_ahrs_t *a) {
    float d = a->yaw_deg - a->headless_ref_yaw_deg;
    while (d >  180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

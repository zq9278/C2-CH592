#ifndef C2_FLIGHT_CTRL_H
#define C2_FLIGHT_CTRL_H

#include "c2_types.h"
#include "ahrs/mahony_ahrs.h"
#include "protocol/rf_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    float out_roll;
    float out_pitch;
    float out_yaw;
    uint16_t motor_duty[4]; /* Physical motor output duties [M1..M4], 0..2000 */
} fc_ctrl_out_t;

void flight_ctrl_init(float loop_hz);
void flight_ctrl_reset_integrators(void);
void flight_ctrl_update(const c2_rc_cmd_t *rc,
                        const vec3_f_t *gyro_dps,
                        const mahony_ahrs_t *ahrs,
                        uint16_t vbat_mv,
                        float dt_s,
                        bool armed,
                        bool failsafe,
                        fc_ctrl_out_t *out);

#ifdef __cplusplus
}
#endif

#endif /* C2_FLIGHT_CTRL_H */

#ifndef C2_FC_STATE_H
#define C2_FC_STATE_H

#include "c2_types.h"
#include "ahrs/mahony_ahrs.h"
#include "link/rx_manager.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    c2_fc_state_t state;
    uint8_t       fault_mask;
    uint32_t      failsafe_enter_ms;
    uint32_t      crash_tilt_ms;
    bool          prev_arm_switch;
    bool          estop_latched;
    /* Prop-off WebSerial bench motor test override (only active while DISARMED) */
    bool          motor_test_active;
    uint32_t      motor_test_expire_ms;
    uint16_t      motor_test_duty[4];
} fc_state_ctx_t;

void fc_state_init(fc_state_ctx_t *ctx, bool imu_ok);
void fc_state_update(fc_state_ctx_t *ctx,
                     uint32_t now_ms,
                     const rx_status_t *rx,
                     mahony_ahrs_t *ahrs,
                     uint16_t vbat_mv);
bool fc_state_set_motor_test(fc_state_ctx_t *ctx, uint8_t motor_1_to_4, uint16_t permille, uint32_t now_ms);
void fc_state_emergency_stop(fc_state_ctx_t *ctx);
void fc_state_stop_motor_test(fc_state_ctx_t *ctx);

#ifdef __cplusplus
}
#endif

#endif /* C2_FC_STATE_H */

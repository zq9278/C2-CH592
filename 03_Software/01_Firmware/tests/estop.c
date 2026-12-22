#include "state/fc_state.h"
#include "fc_config.h"
#include "imu/imu_hal.h"
#include <assert.h>
#include <stdio.h>

fc_config_t g_fc_cfg;
void imu_mgr_start_level_cal(void) {}
imu_type_t imu_mgr_get_type(void) { return IMU_TYPE_BMI270; }
bool imu_mgr_is_gyro_calibrated(void) { return true; }
bool imu_mgr_is_calibrating(void) { return false; }
void mahony_lock_headless_ref(mahony_ahrs_t *a) { (void)a; }

int main(void) {
    fc_state_ctx_t fc = {0};
    rx_status_t rx = {0};
    mahony_ahrs_t attitude = {0};
    for (int state = C2_FC_STATE_ARMED; state <= C2_FC_STATE_FAILSAFE; ++state) {
        fc.state = state;
        fc_state_emergency_stop(&fc);
        assert(fc.state == C2_FC_STATE_DISARMED);
        assert(!fc_state_set_motor_test(&fc, 1, 120, 0));
        rx.link_alive = false;
        fc_state_update(&fc, 100, &rx, &attitude, 8100);
        rx.link_alive = true;
        rx.raw.arm = true;
        fc_state_update(&fc, 200, &rx, &attitude, 8100);
        assert(fc.estop_latched && fc.state == C2_FC_STATE_DISARMED);
        rx.raw.arm = false;
        rx.raw.throttle = 500;
        fc_state_update(&fc, 300, &rx, &attitude, 8100);
        assert(fc.estop_latched);
        rx.raw.throttle = 0;
        fc_state_update(&fc, 400, &rx, &attitude, 8100);
        assert(!fc.estop_latched && fc.state == C2_FC_STATE_DISARMED);
        rx.raw.arm = true;
        fc_state_update(&fc, 500, &rx, &attitude, 8100);
        assert(fc.state == C2_FC_STATE_ARMED);
    }
    fc.state = C2_FC_STATE_DISARMED;
    assert(fc_state_set_motor_test(&fc, 1, 120, 0));
    fc_state_emergency_stop(&fc);
    assert(!fc.motor_test_active && !fc.motor_test_duty[0]);
    puts("PASS: explicit stop, RF loss, throttle, re-arm edge, bench stop");
}

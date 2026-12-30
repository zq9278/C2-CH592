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
    for (int throttle = 0; throttle <= 50; throttle += 50) {
        fc.state = C2_FC_STATE_ARMED;
        rx.link_alive = false;
        rx.raw.throttle = throttle;
        fc_state_update(&fc, 600, &rx, &attitude, 8100);
        assert(fc.state == C2_FC_STATE_DISARMED && fc.estop_latched);
        rx.link_alive = true;
        rx.raw.arm = true;
        fc_state_update(&fc, 700, &rx, &attitude, 8100);
        assert(fc.state == C2_FC_STATE_DISARMED && fc.estop_latched);
        rx.raw.arm = false;
        fc_state_update(&fc, 800, &rx, &attitude, 8100);
        assert(!fc.estop_latched);
        rx.raw.arm = true;
        fc_state_update(&fc, 900, &rx, &attitude, 8100);
        assert(fc.state == C2_FC_STATE_ARMED);
    }
    rx.raw.throttle = 200;
    rx.link_alive = false;
    fc_state_update(&fc, 1000, &rx, &attitude, 8100);
    assert(fc.state == C2_FC_STATE_FAILSAFE);
    rx.link_alive = true;
    rx.raw.arm = false;
    fc_state_update(&fc, 1010, &rx, &attitude, 8100);
    assert(fc.state == C2_FC_STATE_DISARMED);
    fc.state = C2_FC_STATE_ARMED;
    rx.raw.arm = true;
    rx.link_alive = false;
    fc_state_update(&fc, 1100, &rx, &attitude, 8100);
    fc_state_update(&fc, 2600, &rx, &attitude, 8100);
    assert(fc.state == C2_FC_STATE_DISARMED && fc.estop_latched);
    rx.link_alive = true;
    fc_state_update(&fc, 2700, &rx, &attitude, 8100);
    assert(fc.state == C2_FC_STATE_DISARMED && fc.estop_latched);
    rx.raw.arm = false;
    rx.raw.throttle = 0;
    fc_state_update(&fc, 2800, &rx, &attitude, 8100);
    assert(!fc.estop_latched);
    assert(fc_state_set_motor_test(&fc, 1, 120, 0));
    fc_state_emergency_stop(&fc);
    assert(!fc.motor_test_active && !fc.motor_test_duty[0]);
    /* Losing the link while locked must not create a new ARM edge. */
    rx.link_alive = false;
    fc_state_update(&fc, 3000, &rx, &attitude, 8100);
    rx.link_alive = true;
    rx.raw.arm = true;
    fc_state_update(&fc, 3010, &rx, &attitude, 8100);
    assert(fc.state == C2_FC_STATE_DISARMED);
    rx.raw.arm = false;
    fc_state_update(&fc, 3020, &rx, &attitude, 8100);
    rx.raw.arm = true;
    fc_state_update(&fc, 3030, &rx, &attitude, 8100);
    assert(fc.state == C2_FC_STATE_ARMED);
    fc_state_emergency_stop(&fc);
    rx.raw.arm = false;
    fc_state_update(&fc, 3040, &rx, &attitude, 8100);
    assert(fc_state_set_motor_test(&fc, 1, 20, UINT32_MAX - 4000u));
    fc_state_update(&fc, 998, &rx, &attitude, 8100);
    assert(fc.motor_test_active);
    fc_state_update(&fc, 999, &rx, &attitude, 8100);
    assert(!fc.motor_test_active);
    puts("PASS: explicit stop, RF loss, throttle, re-arm edge, bench stop");
}

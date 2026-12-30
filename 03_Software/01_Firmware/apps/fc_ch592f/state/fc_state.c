#include "state/fc_state.h"
#include "fc_config.h"
#include "board_fc_v2.h"
#include "imu/imu_hal.h"
#include <string.h>

#define FC_ARM_MAX_TILT_DEG        25.0f
#define FC_ARM_MAX_THROTTLE        50u     /* 5% */
#define FC_CRASH_TILT_DEG          80.0f
#define FC_CRASH_HOLD_MS           300u
#define FC_FAILSAFE_LAND_MS        1500u
#define FC_MOTOR_TEST_TIMEOUT_MS   5000u

static float abs_f(float v) { return (v < 0.0f) ? -v : v; }

void fc_state_init(fc_state_ctx_t *ctx, bool imu_ok) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->prev_arm_switch = true; /* Require ARM switch LOW before first arming edge */
    if (!imu_ok) {
        ctx->state      = C2_FC_STATE_FAULT;
        ctx->fault_mask = C2_FAULT_IMU_FAIL;
    } else {
        ctx->state      = C2_FC_STATE_CALIB;
        ctx->fault_mask = C2_FAULT_GYRO_UNCAL;
    }
}

void fc_state_update(fc_state_ctx_t *ctx,
                     uint32_t now_ms,
                     const rx_status_t *rx,
                     mahony_ahrs_t *ahrs,
                     uint16_t vbat_mv) {
    /* Update live battery & link fault indicators */
    uint8_t faults = 0;
    if (imu_mgr_get_type() == IMU_TYPE_NONE) faults |= C2_FAULT_IMU_FAIL;
    if (!imu_mgr_is_gyro_calibrated())       faults |= C2_FAULT_GYRO_UNCAL;
    if (!rx->link_alive)                     faults |= C2_FAULT_NO_RX;
    if (vbat_mv > 4500u && vbat_mv < g_fc_cfg.vbat_warn_mv) faults |= C2_FAULT_VBAT_LOW;
    if (vbat_mv > 4500u && vbat_mv < g_fc_cfg.vbat_crit_mv) faults |= C2_FAULT_VBAT_CRIT;
    if (abs_f(ahrs->roll_deg) > FC_ARM_MAX_TILT_DEG || abs_f(ahrs->pitch_deg) > FC_ARM_MAX_TILT_DEG) {
        faults |= C2_FAULT_TILT_HIGH;
    }
    if (rx->raw.throttle > FC_ARM_MAX_THROTTLE) {
        faults |= C2_FAULT_THR_NOT_ZERO;
    }
    if (ctx->state == C2_FC_STATE_CRASH_LOCK) {
        faults |= C2_FAULT_CRASH_FLIP;
    }
    ctx->fault_mask = faults;

    /* Expire prop-off motor test safely */
    if (ctx->motor_test_active && (int32_t)(now_ms - ctx->motor_test_expire_ms) >= 0) {
        fc_state_stop_motor_test(ctx);
    }

    if (ctx->state == C2_FC_STATE_FAULT) {
        return;
    }

    if (ctx->state == C2_FC_STATE_CALIB) {
        if (!imu_mgr_is_calibrating() && imu_mgr_is_gyro_calibrated()) {
            ctx->state = C2_FC_STATE_DISARMED;
        }
        return;
    }

    // Never treat RF loss or a calibration status packet as an ARM-low edge.
    if (ctx->estop_latched) {
        if (!rx->link_alive || rx->raw.arm || rx->raw.throttle > FC_ARM_MAX_THROTTLE) return;
        ctx->estop_latched = false;
        ctx->prev_arm_switch = false;
        return;
    }
    /* A gap in reception is not a physical switch transition. */
    bool arm_sw      = rx->link_alive && rx->raw.arm;
    bool arm_rising  = arm_sw && !ctx->prev_arm_switch;
    if (rx->link_alive) ctx->prev_arm_switch = arm_sw;
    else if (ctx->state == C2_FC_STATE_DISARMED) ctx->prev_arm_switch = true;

    switch (ctx->state) {
        case C2_FC_STATE_DISARMED:
            if (rx->link_alive && rx->raw.cal_level_req && !imu_mgr_is_calibrating()) {
                fc_state_stop_motor_test(ctx);
                imu_mgr_start_level_cal();
                ctx->state = C2_FC_STATE_CALIB;
                break;
            }
            if (arm_rising) {
                /* 5-Gate Arming Interlock */
                bool vbat_ok = (vbat_mv < 4500u) || (vbat_mv >= g_fc_cfg.vbat_crit_mv); /* Allow bench USB/3V3 test <4.5V */
                bool can_arm = imu_mgr_is_gyro_calibrated() &&
                               rx->link_alive && rx->radio.stage < 2u &&
                               (rx->raw.throttle <= FC_ARM_MAX_THROTTLE) &&
                               !(faults & C2_FAULT_TILT_HIGH) &&
                               vbat_ok &&
                               !ctx->motor_test_active;
                if (can_arm) {
                    mahony_lock_headless_ref(ahrs);
                    ctx->crash_tilt_ms = 0;
                    ctx->state = C2_FC_STATE_ARMED;
                }
            }
            break;

        case C2_FC_STATE_ARMED:
            if (!rx->link_alive) {
                /* Idle on the last valid frame: cut output and require a
                 * fresh low-throttle ARM-off frame before the next edge. */
                if (rx->raw.throttle <= FC_ARM_MAX_THROTTLE) {
                    fc_state_emergency_stop(ctx);
                    break;
                }
                ctx->failsafe_enter_ms = now_ms;
                ctx->state = C2_FC_STATE_FAILSAFE;
                break;
            }
            if (!rx->raw.arm) {
                ctx->state = C2_FC_STATE_DISARMED;
                break;
            }
            /* Crash / Flip-Over Auto-Disarm (protects brushed motors & SE2060 MOSFETs) */
            if (abs_f(ahrs->roll_deg) > FC_CRASH_TILT_DEG || abs_f(ahrs->pitch_deg) > FC_CRASH_TILT_DEG) {
                if (ctx->crash_tilt_ms == 0u) {
                    ctx->crash_tilt_ms = now_ms;
                } else if ((now_ms - ctx->crash_tilt_ms) >= FC_CRASH_HOLD_MS) {
                    ctx->state = C2_FC_STATE_CRASH_LOCK;
                }
            } else {
                ctx->crash_tilt_ms = 0u;
            }
            break;

        case C2_FC_STATE_FAILSAFE:
            if ((now_ms - ctx->failsafe_enter_ms) >= FC_FAILSAFE_LAND_MS) {
                fc_state_emergency_stop(ctx);
            } else if (rx->link_alive && !rx->raw.arm) {
                ctx->state = C2_FC_STATE_DISARMED;
            } else if (rx->link_alive) {
                ctx->state = C2_FC_STATE_ARMED;
            }
            break;

        case C2_FC_STATE_CRASH_LOCK:
            if (rx->link_alive && !arm_sw) {
                ctx->state = C2_FC_STATE_DISARMED;
            }
            break;

        default:
            ctx->state = C2_FC_STATE_DISARMED;
            break;
    }
}

bool fc_state_set_motor_test(fc_state_ctx_t *ctx, uint8_t motor_1_to_4, uint16_t permille, uint32_t now_ms) {
    if (ctx->state != C2_FC_STATE_DISARMED || ctx->estop_latched) return false;
    if (motor_1_to_4 < 1u || motor_1_to_4 > 4u) return false;
    if (permille > 500u) permille = 500u; /* Safety cap at 50% duty during bench test */

    uint16_t duty = (uint16_t)(((uint32_t)permille * FC_MOTOR_PWM_PERIOD) / 1000u);
    ctx->motor_test_duty[motor_1_to_4 - 1u] = duty;
    ctx->motor_test_active = (ctx->motor_test_duty[0] | ctx->motor_test_duty[1] |
                              ctx->motor_test_duty[2] | ctx->motor_test_duty[3]) != 0u;
    ctx->motor_test_expire_ms = now_ms + FC_MOTOR_TEST_TIMEOUT_MS;
    return true;
}

void fc_state_stop_motor_test(fc_state_ctx_t *ctx) {
    ctx->motor_test_active = false;
    for (int i = 0; i < 4; i++) ctx->motor_test_duty[i] = 0u;
}

void fc_state_emergency_stop(fc_state_ctx_t *ctx) {
    fc_state_stop_motor_test(ctx);
    if (ctx->state == C2_FC_STATE_ARMED || ctx->state == C2_FC_STATE_FAILSAFE) {
        ctx->state = C2_FC_STATE_DISARMED;
        ctx->estop_latched = true;
        ctx->prev_arm_switch = true;
    }
}

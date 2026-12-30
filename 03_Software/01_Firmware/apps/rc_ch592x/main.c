#include "ch592_core.h"
#include "board_rc_v2.h"
#include "hal_rc_periph.h"
#include "rc_config.h"
#include "input/stick_input.h"
#include "input/switch_key.h"
#include "link/tx_rf_phy.h"
#include "hmi/buzzer_melody.h"
#include "hmi/led_pattern.h"
#include "core/scheduler.h"
#include "math/filter.h"
#include <string.h>

#define RC_IDLE_SLEEP_TIMEOUT_MS  (25u * 60u * 1000u) /* Disarmed idle timeout */
#define RC_1S_LOW_MV              3450u
#define RC_TRIM_STEP_D10          5       /* 0.5 deg per click */
#define RC_TRIM_LIMIT_D10         120     /* +/- 12.0 deg */

static c2_scheduler_t   s_sched;
static rc_stick_state_t s_sticks;
static rc_keys_event_t  s_keys;
static c2_rc_cmd_t      s_cmd;
static pt1_filter_t     s_vbat_lpf;

static uint16_t s_rc_vbat_mv        = 4000u;
static uint32_t s_last_activity_ms  = 0;
static uint32_t s_last_alarm_ms     = 0;
static uint32_t s_cal_level_until   = 0;
static bool     s_calib_wizard_mode = false;
static bool     s_cal_saved = false;
static bool     s_cal_keys_released = false;
static uint32_t s_saved_us = 0;
static bool     s_trim_dirty        = false;
static bool     s_prev_arm_sent     = false;

static void do_soft_shutdown(void) {
    if (s_trim_dirty) {
        rc_config_save();
        s_trim_dirty = false;
    }
    hal_rc_led_rf(false);
    hal_rc_led_md_pwm(0);
    rc_buzzer_play(BUZZ_POWER_OFF);
    uint32_t t0 = c2_millis();
    while (rc_buzzer_is_busy() && (c2_millis() - t0) < 600u) {
        rc_buzzer_update_50hz(c2_millis());
        c2_delay_ms(20);
    }
    hal_rc_enter_shutdown();
}

static void adjust_trim(int8_t *trim, int8_t delta) {
    int16_t next = (int16_t)(*trim) + delta;
    if (next > RC_TRIM_LIMIT_D10) {
        *trim = RC_TRIM_LIMIT_D10;
        rc_buzzer_play(BUZZ_TRIM_LIMIT);
    } else if (next < -RC_TRIM_LIMIT_D10) {
        *trim = -RC_TRIM_LIMIT_D10;
        rc_buzzer_play(BUZZ_TRIM_LIMIT);
    } else {
        *trim = (int8_t)next;
        s_trim_dirty = true;
        rc_buzzer_play((*trim == 0) ? BUZZ_TRIM_CENTER : BUZZ_TRIM_STEP);
    }
}

/* ---------------- 200 Hz Input & RF Transmit Task ---------------- */
static void task_tx_200hz(uint32_t now_us) {
    C2_UNUSED(now_us);
    uint32_t now_ms = c2_millis();

    if (s_calib_wizard_mode) {
        const c2_cal_pkt_t *status = rc_stick_cal_sample((hal_rc_read_buttons_raw() & RC_BTN_ARM) != 0);
        if (g_rc_cfg.rf_bound) rc_rf_send_cal(status);
        return;
    }

    rc_stick_update_200hz(&s_sticks);
    if (s_sticks.moved) s_last_activity_ms = now_ms;

    s_cmd.roll           = s_sticks.roll;
    s_cmd.pitch          = s_sticks.pitch;
    s_cmd.yaw            = s_sticks.yaw;
    s_cmd.throttle       = s_sticks.throttle;
    s_cmd.trim_roll_d10  = g_rc_cfg.trim_roll_d10;
    s_cmd.trim_pitch_d10 = g_rc_cfg.trim_pitch_d10;
    s_cmd.cal_level_req = s_cal_level_until && ((int32_t)(s_cal_level_until - now_ms) > 0);
    if (!s_cmd.cal_level_req) s_cal_level_until = 0;

    rc_rf_send_200hz(&s_cmd, s_rc_vbat_mv, now_ms);
    if (rc_rf_get_status()->power_restart && !s_cmd.arm && s_cmd.throttle <= 50u &&
        !(hal_rc_read_buttons_raw() & (RC_BTN_ARM | RC_BTN_KEY_LED | RC_BTN_KEY_PWR | RC_BTN_TRIM_OK))) {
        /* Only a reboot can restore the HAL boost path after a lower setting.
         * Preserve unsaved trims and never interpret a held key as a boot combo. */
        if (s_trim_dirty && !rc_config_save()) return;
        RF_Shut();
        SYS_ResetExecute();
    }
}

/* ---------------- 50 Hz HMI (Keys, Buzzer, LEDs) Task ---------------- */
static void task_hmi_50hz(uint32_t now_us) {
    uint32_t now_ms = c2_millis();
    rc_keys_update_50hz(now_ms, s_sticks.throttle, &s_keys);

    if (s_keys.short_click || s_keys.long_press || s_keys.repeat_tick) {
        s_last_activity_ms = now_ms;
    }

    /* A power hold must also work while waiting for the calibration keys to
     * release or the saved calibration to exit. Boot holds are consumed above. */
    if (s_calib_wizard_mode && (s_keys.long_press & RC_BTN_KEY_PWR)) do_soft_shutdown();

    /* Handle On-Board Stick Calibration Wizard mode */
    if (s_calib_wizard_mode) {
        const uint16_t confirm = RC_BTN_TRIM_OK | RC_BTN_KEY_LED;
        if (s_cal_saved) {
            // Repeat saved status before resuming normal control. Require SW2 down
            // and freshly sampled zero throttle even if controls moved after save.
            rc_stick_update_200hz(&s_sticks);
            if (now_us - s_saved_us >= 1500000u && !s_sticks.throttle &&
                !((s_keys.stable_mask | hal_rc_read_buttons_raw()) & RC_BTN_ARM)) {
                rc_keys_init();
                rc_rf_init(false);
                s_last_activity_ms = now_ms;
                s_calib_wizard_mode = false;
            }
        } else if (!s_cal_keys_released) {
            // Releasing the boot combination must never count as a save.
            s_cal_keys_released = !(s_keys.stable_mask & (confirm | RC_BTN_KEY_PWR));
        } else if (s_keys.short_click & confirm) {
            if (!((s_keys.stable_mask | hal_rc_read_buttons_raw()) & RC_BTN_ARM) &&
                rc_stick_cal_finish_and_save()) {
                s_cal_saved = true;
                s_saved_us = now_us;
                rc_stick_init();
                rc_buzzer_play(BUZZ_BIND_OK);
            } else {
                rc_buzzer_play(BUZZ_WARN_INTERLOCK);
            }
        }
        rc_buzzer_update_50hz(now_ms);
        rc_led_update_50hz(now_ms, false, false, true, false, s_cmd.mode, false);
        return;
    }

    /* 1. Shoulder toggles (ARM with power-on interlock, HEADLESS) */
    bool want_arm = (s_keys.stable_mask & RC_BTN_ARM) != 0u;
    s_cmd.arm      = want_arm && !s_keys.arm_interlocked;
    s_cmd.headless = (s_keys.stable_mask & RC_BTN_HEADLESS) != 0u;

    if (s_cmd.arm != s_prev_arm_sent) {
        s_prev_arm_sent = s_cmd.arm;
        rc_buzzer_play(s_cmd.arm ? BUZZ_ARM : BUZZ_DISARM);
    }

    /* 2. SW4 (PWR/MODE): short click cycles flight mode; long press shuts down (if disarmed) */
    if (s_keys.short_click & RC_BTN_KEY_PWR) {
        s_cmd.mode = (c2_flight_mode_t)((s_cmd.mode + 1u) % C2_MODE_COUNT);
        if      (s_cmd.mode == C2_MODE_ANGLE_LOW)  rc_buzzer_play(BUZZ_MODE_1);
        else if (s_cmd.mode == C2_MODE_ANGLE_HIGH) rc_buzzer_play(BUZZ_MODE_2);
        else                                       rc_buzzer_play(BUZZ_MODE_3);
    }
    /* Keep sending the ARM-off frames after a switch transition. Never
     * drop the transmitter while the aircraft still reports flight. */
    const rc_rf_status_t *rf = rc_rf_get_status();
    static uint32_t last_arm_ms;
    bool flight = s_cmd.arm || (rf->linked && (rf->telem.fc_state == C2_FC_STATE_ARMED ||
                                                rf->telem.fc_state == C2_FC_STATE_FAILSAFE));
    rc_rf_flight(flight);
    if (flight) last_arm_ms = now_ms;
    if (s_keys.long_press & RC_BTN_KEY_PWR) {
        if (!flight && now_ms - last_arm_ms >= 250u) do_soft_shutdown();
        else rc_buzzer_play(BUZZ_POWER_DENIED);
    }

    /* 3. SW5 (LED): short click cycles FC RGB effect; long press requests FC level cal (when disarmed) */
    if (s_keys.short_click & RC_BTN_KEY_LED) {
        s_cmd.led_mode = (c2_led_mode_t)((s_cmd.led_mode + 1u) % C2_LED_MODE_COUNT);
        rc_buzzer_play(BUZZ_CLICK);
    }
    if ((s_keys.long_press & RC_BTN_KEY_LED) && !s_cmd.arm) {
        s_cal_level_until = now_ms + 300u; /* Send flag for 300 ms */
        rc_buzzer_play(BUZZ_TRIM_CENTER);
    }

    /* 4. SW1 (5-Way Trim): U/D = Pitch trim, L/R = Roll trim, OK long = Reset trims */
    uint16_t trim_act = (uint16_t)(s_keys.short_click | s_keys.repeat_tick);
    if (trim_act & RC_BTN_TRIM_U) adjust_trim(&g_rc_cfg.trim_pitch_d10, +RC_TRIM_STEP_D10);
    if (trim_act & RC_BTN_TRIM_D) adjust_trim(&g_rc_cfg.trim_pitch_d10, -RC_TRIM_STEP_D10);
    if (trim_act & RC_BTN_TRIM_R) adjust_trim(&g_rc_cfg.trim_roll_d10,  +RC_TRIM_STEP_D10);
    if (trim_act & RC_BTN_TRIM_L) adjust_trim(&g_rc_cfg.trim_roll_d10,  -RC_TRIM_STEP_D10);
    if (s_keys.long_press & RC_BTN_TRIM_OK) {
        g_rc_cfg.trim_roll_d10  = 0;
        g_rc_cfg.trim_pitch_d10 = 0;
        s_trim_dirty = true;
        rc_buzzer_play(BUZZ_TRIM_CENTER);
    }

    /* 5. Periodic Audio Alarms (Interlock, RC 1S Low, FC 2S Low/Crit, Bind Success) */
    if (rc_rf_take_bind_ok()) {
        rc_buzzer_play(BUZZ_BIND_OK);
    }

    bool rc_low  = (s_rc_vbat_mv > 2500u && s_rc_vbat_mv < RC_1S_LOW_MV);
    bool fc_low  = rf->linked && ((rf->telem.fault_mask & C2_FAULT_VBAT_LOW) != 0u);
    bool fc_crit = rf->linked && ((rf->telem.fault_mask & C2_FAULT_VBAT_CRIT) != 0u);

    if (!rc_buzzer_is_busy()) {
        if (s_keys.arm_interlocked && (now_ms - s_last_alarm_ms) >= 1500u) {
            rc_buzzer_play(BUZZ_WARN_INTERLOCK);
            s_last_alarm_ms = now_ms;
        } else if (fc_crit && (now_ms - s_last_alarm_ms) >= 1000u) {
            rc_buzzer_play(BUZZ_CRIT_BAT_FC);
            s_last_alarm_ms = now_ms;
        } else if (fc_low && (now_ms - s_last_alarm_ms) >= 3000u) {
            rc_buzzer_play(BUZZ_LOW_BAT_FC);
            s_last_alarm_ms = now_ms;
        } else if (rc_low && (now_ms - s_last_alarm_ms) >= 5000u) {
            rc_buzzer_play(BUZZ_LOW_BAT_RC);
            s_last_alarm_ms = now_ms;
        }
    }

    rc_buzzer_update_50hz(now_ms);
    rc_led_update_50hz(now_ms, rf->linked, rf->bind_mode, false,
                       (rc_low || fc_low || fc_crit), s_cmd.mode, s_cmd.headless);
    /* Keep the power-sounds-only setting. Indicate stale acknowledgements
     * with a brief RF LED dropout, leaving the normal loss/bind patterns. */
    static uint32_t warning_ms;
    static bool warning;
    if (rf->linked && now_ms - rf->last_telem_ms >= 30u) {
        warning_ms = now_ms;
        warning = true;
    }
    if (warning && now_ms - warning_ms >= 240u) warning = false;
    if (warning && rf->linked && !rf->bind_mode && !(rc_low || fc_low || fc_crit))
        hal_rc_led_rf(((now_ms / 80u) & 1u) != 0u);
    if (s_keys.power_held_ms >= 400u) {
        hal_rc_led_md_pwm((now_ms / (flight ? 70u : 160u)) & 1u ? 1000u : 0u);
    }
}

/* ---------------- 10 Hz Battery & Auto-Sleep Monitor ---------------- */
static void task_power_10hz(uint32_t now_us) {
    C2_UNUSED(now_us);
    uint32_t now_ms = c2_millis();
    uint16_t raw_mv = hal_rc_vbat_read_mv();
    s_rc_vbat_mv    = (uint16_t)pt1_apply(&s_vbat_lpf, (float)raw_mv);

    /* Auto-shutdown only on sustained inactivity while disarmed */
    const rc_rf_status_t *rf = rc_rf_get_status();
    if (!s_cmd.arm && !s_calib_wizard_mode &&
        !(rf->linked && (rf->telem.fc_state == C2_FC_STATE_ARMED ||
                         rf->telem.fc_state == C2_FC_STATE_FAILSAFE)) &&
        (now_ms - s_last_activity_ms) >= RC_IDLE_SLEEP_TIMEOUT_MS) {
        do_soft_shutdown();
    }
}

int main(void) {
    /* 1. Safe CH592X Core Boot (60 MHz PLL, LDO-only, Internal 32K LSI, SysTick) */
    c2_core_init();
    hal_rc_init();

    /* 2. On a GPIO wake, qualify SW4 before enabling joystick power or TX.
     * A brief contact dropout no longer aborts the entire power-on. */
    if (SYS_GetLastResetSta() == RST_STATUS_GPWSM) {
        rc_wake_filter_t filter = {0};
        for (;;) {
            bool down = (hal_rc_read_buttons_raw() & RC_BTN_KEY_PWR) != 0;
            rc_wake_result_t result = rc_wake_sample(&filter, down);
            if (filter.pressed == 20u) hal_rc_led_md_pwm(250);
            if (result == RC_WAKE_ACCEPT) {
                hal_rc_led_md_pwm(1000);
                break;
            }
            if (result == RC_WAKE_CANCEL) hal_rc_enter_shutdown();
            c2_delay_ms(5);
        }
    }

    /* 3. Power up dual J16 5k joysticks via Q2 AO3401A and let V3V3_SW settle */
    hal_rc_joystick_pwr(true);
    c2_delay_ms(5);

    /* 4. Load persistent calibration/bind/trim settings from 32 KB DataFlash */
    rc_config_load();

    /* 5. Check power-on combo keys before main startup */
    uint16_t boot_btns = hal_rc_read_buttons_raw();
    bool enter_bind    = (boot_btns & RC_BTN_KEY_LED) != 0u;
    s_calib_wizard_mode = (boot_btns & RC_BTN_TRIM_OK) != 0u;

    /* 6. Initialize subsystems */
    memset(&s_cmd, 0, sizeof(s_cmd));
    s_cmd.mode     = (c2_flight_mode_t)g_rc_cfg.default_mode;
    s_cmd.led_mode = (c2_led_mode_t)g_rc_cfg.default_led_mode;

    rc_buzzer_init();
    rc_stick_init();
    rc_keys_init();

    pt1_init(&s_vbat_lpf, 1.5f, 0.1f);
    s_rc_vbat_mv = hal_rc_vbat_read_mv();
    pt1_reset(&s_vbat_lpf, (float)s_rc_vbat_mv);

    if (s_calib_wizard_mode) {
        if (g_rc_cfg.rf_bound) rc_rf_init(false);
        rc_stick_cal_begin();
        rc_buzzer_play(BUZZ_MODE_3);
    } else {
        rc_rf_init(enter_bind);
        rc_buzzer_play(BUZZ_POWER_ON);
    }

    s_last_activity_ms = c2_millis();

    /* 7. Register cooperative scheduler tasks */
    c2_sched_init(&s_sched);
    int tx = c2_sched_add(&s_sched, "tx", task_tx_200hz, C2_RF_PERIOD_US);   /* 200 Hz */
    c2_sched_add(&s_sched, "hmi",   task_hmi_50hz,  20000u);   /* 50 Hz */
    c2_sched_add(&s_sched, "power", task_power_10hz,100000u);  /* 10 Hz */

    while (1) {
        c2_core_poll_tmos();
        uint32_t now_us = c2_micros();
        if (!s_calib_wizard_mode || g_rc_cfg.rf_bound) rc_rf_poll(c2_millis());
        if (tx >= 0 && !s_calib_wizard_mode)
            rc_rf_sync_slots(now_us, &s_sched.tasks[tx].last_run_us);
        c2_sched_run(&s_sched, now_us);
    }
}

#include "ch592_core.h"
#include "board_fc_v2.h"
#include "hal_motor_fc.h"
#include "hal_fc_periph.h"
#include "fc_config.h"
#include "imu/imu_hal.h"
#include "ahrs/mahony_ahrs.h"
#include "control/flight_ctrl.h"
#include "link/rx_manager.h"
#include "led/ws2812_effects.h"
#include "state/fc_state.h"
#include "core/scheduler.h"
#include "protocol/msp_cli.h"
#include "math/fp_math.h"
#include "math/filter.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static mahony_ahrs_t  s_ahrs;
static fc_state_ctx_t s_fc_state;
static fc_ctrl_out_t  s_ctrl_out;
static c2_scheduler_t s_sched;
static c2_cli_t       s_cli;
static pt1_filter_t   s_vbat_lpf;

static uint16_t s_vbat_mv       = 7400u;
static bool     s_stream_en     = true;   /* WebSerial 25 Hz JSON telemetry stream */
static uint32_t s_loop_exec_us  = 0;
static uint32_t s_loop_dt_us    = 1250u;
static uint32_t s_last_imu_us   = 0;

/* ---------------- WebSerial CLI Command Handler ---------------- */
static void cli_send_pid_json(c2_cli_write_fn w) {
    c2_cli_printf(w,
        "$P,{\"rp\":%.2f,\"ri\":%.2f,\"rd\":%.3f,\"pp\":%.2f,\"pi\":%.2f,\"pd\":%.3f,"
        "\"yp\":%.2f,\"yi\":%.2f,\"akp\":%.2f,\"align\":%u,\"idle\":%u,\"vcomp\":%u,\"props_out\":%u,\"glpf\":%u}\n",
        g_fc_cfg.rate_roll.kp, g_fc_cfg.rate_roll.ki, g_fc_cfg.rate_roll.kd,
        g_fc_cfg.rate_pitch.kp, g_fc_cfg.rate_pitch.ki, g_fc_cfg.rate_pitch.kd,
        g_fc_cfg.rate_yaw.kp, g_fc_cfg.rate_yaw.ki, g_fc_cfg.angle_kp,
        g_fc_cfg.imu_align, g_fc_cfg.motor_idle_duty, g_fc_cfg.vbat_comp_en,
        g_fc_cfg.yaw_props_out, g_fc_cfg.gyro_lpf_hz);
}

static void fc_cli_exec(const char *line, c2_cli_write_fn w) {
    if (strcmp(line, "help") == 0) {
        c2_cli_printf(w,
            "# C2-FC20-CH592 V2.0 (BMI220/260/270, WS2812=NOSE, M1=FL M2=RL M3=FR M4=RR)\n"
            "# Cmds: status | get | set <key> <val> | motor <1..4> <0..500> | stop | estop | cal_gyro | cal_level | bind | save | defaults | stream <0|1> | reboot\n");
    } else if (strcmp(line, "get") == 0) {
        cli_send_pid_json(w);
    } else if (strcmp(line, "status") == 0) {
        const rx_status_t *rx = rx_mgr_get();
        c2_cli_printf(w, "# state=%u faults=0x%02X imu=%u(id=0x%02X,st=0x%02X) vbat=%umV lq=%u%% loop=%uus/%uus\n",
                      s_fc_state.state, s_fc_state.fault_mask, imu_mgr_get_type(),
                      bmi270_get_chip_id(), bmi270_get_internal_status(),
                      s_vbat_mv, rx->lq_pct, (unsigned)s_loop_exec_us, (unsigned)s_loop_dt_us);
    } else if (strncmp(line, "stream ", 7) == 0) {
        s_stream_en = (atoi(line + 7) != 0);
        c2_cli_printf(w, "# stream=%u\n", s_stream_en ? 1u : 0u);
    } else if (strcmp(line, "cal_gyro") == 0) {
        if (s_fc_state.state == C2_FC_STATE_DISARMED) {
            imu_mgr_start_gyro_cal();
            s_fc_state.state = C2_FC_STATE_CALIB;
            c2_cli_printf(w, "# OK cal_gyro started\n");
        } else {
            c2_cli_printf(w, "# ERR must be disarmed\n");
        }
    } else if (strcmp(line, "cal_level") == 0) {
        if (s_fc_state.state == C2_FC_STATE_DISARMED) {
            imu_mgr_start_level_cal();
            s_fc_state.state = C2_FC_STATE_CALIB;
            c2_cli_printf(w, "# OK cal_level started (keep flat)\n");
        } else {
            c2_cli_printf(w, "# ERR must be disarmed\n");
        }
    } else if (strcmp(line, "bind") == 0) {
        if (s_fc_state.state != C2_FC_STATE_ARMED) {
            rx_mgr_start_bind();
            c2_cli_printf(w, "# OK RF bind mode active\n");
        } else {
            c2_cli_printf(w, "# ERR disarm before bind\n");
        }
    } else if (strcmp(line, "estop") == 0) {
        fc_state_emergency_stop(&s_fc_state);
        hal_motor_disarm_all();
        c2_cli_printf(w, "# OK estop\n");
    } else if (strcmp(line, "stop") == 0) {
        fc_state_stop_motor_test(&s_fc_state);
        hal_motor_disarm_all();
        c2_cli_printf(w, "# OK motors stopped\n");
    } else if (strncmp(line, "motor ", 6) == 0) {
        int m = 0, pm = 0;
        if (sscanf(line + 6, "%d %d", &m, &pm) == 2) {
            if (fc_state_set_motor_test(&s_fc_state, (uint8_t)m, (uint16_t)C2_CLAMP(pm, 0, 500), c2_millis())) {
                c2_cli_printf(w, "# OK motor M%d=%d/1000 (5s timeout)\n", m, pm);
            } else {
                c2_cli_printf(w, "# ERR motor test denied (disarm first)\n");
            }
        }
    } else if (strncmp(line, "set ", 4) == 0) {
        char key[24] = {0};
        float val = 0.0f;
        if (sscanf(line + 4, "%23s %f", key, &val) == 2) {
            bool ok = true;
            if      (strcmp(key, "rp") == 0)        g_fc_cfg.rate_roll.kp  = val;
            else if (strcmp(key, "ri") == 0)        g_fc_cfg.rate_roll.ki  = val;
            else if (strcmp(key, "rd") == 0)        g_fc_cfg.rate_roll.kd  = val;
            else if (strcmp(key, "pp") == 0)        g_fc_cfg.rate_pitch.kp = val;
            else if (strcmp(key, "pi") == 0)        g_fc_cfg.rate_pitch.ki = val;
            else if (strcmp(key, "pd") == 0)        g_fc_cfg.rate_pitch.kd = val;
            else if (strcmp(key, "yp") == 0)        g_fc_cfg.rate_yaw.kp   = val;
            else if (strcmp(key, "yi") == 0)        g_fc_cfg.rate_yaw.ki   = val;
            else if (strcmp(key, "akp") == 0)       g_fc_cfg.angle_kp      = val;
            else if (strcmp(key, "align") == 0)     g_fc_cfg.imu_align     = (uint8_t)C2_CLAMP((int)val, 0, 7);
            else if (strcmp(key, "idle") == 0)      g_fc_cfg.motor_idle_duty = (uint16_t)C2_CLAMP((int)val, 0, 400);
            else if (strcmp(key, "vcomp") == 0)     g_fc_cfg.vbat_comp_en  = (val > 0.5f) ? 1u : 0u;
            else if (strcmp(key, "props_out") == 0) g_fc_cfg.yaw_props_out = (val > 0.5f) ? 1u : 0u;
            else if (strcmp(key, "glpf") == 0) {
                g_fc_cfg.gyro_lpf_hz = (uint16_t)C2_CLAMP((int)val, 30, 250);
                imu_mgr_reconfig_filters();
            } else {
                ok = false;
            }
            if (ok) {
                c2_cli_printf(w, "# OK set %s=%.3f\n", key, val);
                cli_send_pid_json(w);
            } else {
                c2_cli_printf(w, "# ERR unknown key '%s'\n", key);
            }
        }
    } else if (strcmp(line, "save") == 0) {
        if (s_fc_state.state == C2_FC_STATE_DISARMED) {
            bool ok = fc_config_save();
            c2_cli_printf(w, ok ? "# OK saved to DataFlash\n" : "# ERR save failed\n");
        } else {
            c2_cli_printf(w, "# ERR disarm before save\n");
        }
    } else if (strcmp(line, "defaults") == 0) {
        if (s_fc_state.state == C2_FC_STATE_DISARMED) {
            fc_config_set_defaults(&g_fc_cfg);
            imu_mgr_reconfig_filters();
            flight_ctrl_init((float)imu_mgr_get_odr_hz());
            c2_cli_printf(w, "# OK defaults restored (run 'save' to persist)\n");
            cli_send_pid_json(w);
        }
    } else if (strcmp(line, "reboot") == 0) {
        hal_motor_disarm_all();
        c2_cli_printf(w, "# Rebooting...\n");
        c2_delay_ms(20);
        SYS_ResetExecute();
    } else {
        c2_cli_printf(w, "# ERR unknown cmd (type 'help')\n");
    }
}

/* ---------------- Cooperative Background Tasks ---------------- */
static void task_safety_100hz(uint32_t now_us) {
    uint32_t now_ms = now_us / 1000u;
    const rx_status_t *rx = rx_mgr_get();
    fc_state_update(&s_fc_state, now_ms, rx, &s_ahrs, s_vbat_mv);

    /* Apply prop-off bench motor test or hard-cut when disarmed */
    if (s_fc_state.state != C2_FC_STATE_ARMED && s_fc_state.state != C2_FC_STATE_FAILSAFE) {
        if (s_fc_state.motor_test_active) {
            hal_motor_set_all(s_fc_state.motor_test_duty);
        } else {
            hal_motor_disarm_all();
        }
    }
}

static void task_vbat_50hz(uint32_t now_us) {
    C2_UNUSED(now_us);
    uint16_t raw_mv = hal_fc_vbat_read_mv();
    uint32_t scaled = ((uint32_t)raw_mv * g_fc_cfg.vbat_scale_pm) / 1000u;
    s_vbat_mv = (uint16_t)pt1_apply(&s_vbat_lpf, (float)scaled);

    /* Keep RF Telemetry ACK payload fresh at 50 Hz */
    const rx_status_t *rx = rx_mgr_get();
    uint8_t active_mode = (uint8_t)(((uint8_t)rx->raw.mode & 0x0Fu) | (((uint8_t)rx->raw.led_mode & 0x0Fu) << 4));
    rx_mgr_update_telemetry(s_vbat_mv,
                            s_fc_state.state,
                            s_fc_state.fault_mask,
                            (int8_t)c2_clampf(s_ahrs.roll_deg,  -90.0f, 90.0f),
                            (int8_t)c2_clampf(s_ahrs.pitch_deg, -90.0f, 90.0f),
                            active_mode);
}

static void task_led_30hz(uint32_t now_us) {
    const rx_status_t *rx = rx_mgr_get();
    ws2812_fx_update(now_us / 1000u,
                     s_fc_state.state,
                     s_fc_state.fault_mask,
                     rx->raw.led_mode,
                     rx->bind_mode,
                     s_vbat_mv);
}

static int32_t float_to_fixed_round(float v, float scale) {
    if (!(v == v)) return 0;
    float s = v * scale;
    if (s >  999999.0f) s =  999999.0f;
    if (s < -999999.0f) s = -999999.0f;
    return (s >= 0.0f) ? (int32_t)(s + 0.5f) : (int32_t)(s - 0.5f);
}

static char *append_str(char *p, const char *s) {
    while (*s) *p++ = *s++;
    return p;
}

static char *append_u32(char *p, uint32_t v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    while (n--) *p++ = tmp[n];
    return p;
}

static char *append_i32(char *p, int32_t v) {
    if (v < 0) {
        *p++ = '-';
        return append_u32(p, (uint32_t)(-(int64_t)v));
    }
    return append_u32(p, (uint32_t)v);
}

static char *append_fixed1(char *p, float v) {
    int32_t d10 = float_to_fixed_round(v, 10.0f);
    if (d10 < 0) {
        *p++ = '-';
        d10 = -d10;
    }
    p = append_u32(p, (uint32_t)(d10 / 10));
    *p++ = '.';
    *p++ = (char)('0' + (d10 % 10));
    return p;
}

static char *append_fixed2(char *p, float v) {
    int32_t d100 = float_to_fixed_round(v, 100.0f);
    if (d100 < 0) {
        *p++ = '-';
        d100 = -d100;
    }
    uint32_t u = (uint32_t)d100;
    uint32_t frac = u % 100u;
    p = append_u32(p, u / 100u);
    *p++ = '.';
    *p++ = (char)('0' + (frac / 10u));
    *p++ = (char)('0' + (frac % 10u));
    return p;
}

static void task_webserial_50hz(uint32_t now_us) {
    const rx_status_t *rx = rx_mgr_get();
    if (rx->using_crsf) return; /* UART1 owned by external ELRS */

    /* Drain incoming CLI commands from WebSerial Studio */
    uint8_t b;
    while (hal_fc_uart1_pop_byte(&b)) {
        c2_cli_feed_byte(&s_cli, b);
    }

    if (!s_stream_en) return;
    static uint32_t last_cal_report;
    if (rx->last_cal_us && now_us - rx->last_cal_us < 150000u &&
        now_us - last_cal_report >= 80000u) {
        last_cal_report = now_us;
        const c2_cal_pkt_t *c = &rx->calibration;
        c2_cli_printf(hal_fc_uart1_write_str,
            "$C,[%u,%u,%u,%u,[%u,%u,%u,%u],[%u,%u,%u,%u],[%u,%u,%u,%u]]\n",
            c->phase, c->complete_mask, c->center_count, c->arm_switch,
            c->raw[0], c->raw[1], c->raw[2], c->raw[3],
            c->low[0], c->low[1], c->low[2], c->low[3],
            c->high[0], c->high[1], c->high[2], c->high[3]);
    }
    const imu_data_t *imu = imu_mgr_get_latest();
    /* Fast zero-printf_float JSON telemetry (~120 us vs 6200 us vsnprintf) */
    static char txbuf[256];
    char *p = txbuf;
    p = append_str(p, "$T,{\"t\":");   p = append_u32(p, now_us / 1000u);
    p = append_str(p, ",\"st\":");     p = append_u32(p, (uint32_t)s_fc_state.state);
    p = append_str(p, ",\"flt\":");    p = append_u32(p, (uint32_t)s_fc_state.fault_mask);
    p = append_str(p, ",\"vb\":");     p = append_u32(p, (uint32_t)s_vbat_mv);
    p = append_str(p, ",\"lq\":");     p = append_u32(p, (uint32_t)rx->lq_pct);
    p = append_str(p, ",\"r\":");      p = append_fixed1(p, s_ahrs.roll_deg);
    p = append_str(p, ",\"p\":");      p = append_fixed1(p, s_ahrs.pitch_deg);
    p = append_str(p, ",\"y\":");      p = append_fixed1(p, s_ahrs.yaw_deg);
    p = append_str(p, ",\"gx\":");     p = append_fixed1(p, imu->gyro_dps.x);
    p = append_str(p, ",\"gy\":");     p = append_fixed1(p, imu->gyro_dps.y);
    p = append_str(p, ",\"gz\":");     p = append_fixed1(p, imu->gyro_dps.z);
    p = append_str(p, ",\"ax\":");     p = append_fixed2(p, imu->acc_g.x);
    p = append_str(p, ",\"ay\":");     p = append_fixed2(p, imu->acc_g.y);
    p = append_str(p, ",\"az\":");     p = append_fixed2(p, imu->acc_g.z);
    p = append_str(p, ",\"rc\":[");    p = append_i32(p, rx->raw.roll);
    *p++ = ',';                        p = append_i32(p, rx->raw.pitch);
    *p++ = ',';                        p = append_i32(p, rx->raw.yaw);
    *p++ = ',';                        p = append_u32(p, rx->raw.throttle);
    p = append_str(p, "],\"m\":[");    p = append_u32(p, hal_motor_get_raw(0));
    *p++ = ',';                        p = append_u32(p, hal_motor_get_raw(1));
    *p++ = ',';                        p = append_u32(p, hal_motor_get_raw(2));
    *p++ = ',';                        p = append_u32(p, hal_motor_get_raw(3));
    p = append_str(p, "],\"dt\":");    p = append_u32(p, s_loop_exec_us);
    p = append_str(p, "}\n");
    hal_fc_uart1_write_str(txbuf, (size_t)(p - txbuf));
}

/* ---------------- Hard-RT 800 Hz IMU/AHRS/PID/Mixer Step ---------------- */
static void fc_fast_flight_step(uint32_t drdy_us) {
    uint32_t t0 = c2_micros();
    uint32_t dt_us = (s_last_imu_us != 0u) ? (uint32_t)(drdy_us - s_last_imu_us) : 1250u;
    s_last_imu_us = drdy_us;
    if (dt_us < 500u || dt_us > 5000u) dt_us = 1250u;
    s_loop_dt_us = dt_us;
    float dt_s = (float)dt_us * 1e-6f;

    imu_data_t imu;
    if (!imu_mgr_update(drdy_us, &imu)) return;

    mahony_update(&s_ahrs, &imu.gyro_dps, &imu.acc_g, dt_s);
    rx_mgr_smooth_step(dt_s);

    bool is_armed = (s_fc_state.state == C2_FC_STATE_ARMED) || (s_fc_state.state == C2_FC_STATE_FAILSAFE);
    bool is_fs    = (s_fc_state.state == C2_FC_STATE_FAILSAFE);

    if (is_armed) {
        const rx_status_t *rx = rx_mgr_get();
        flight_ctrl_update(&rx->smooth, &imu.gyro_dps, &s_ahrs, s_vbat_mv, dt_s, true, is_fs, &s_ctrl_out);
        hal_motor_set_all(s_ctrl_out.motor_duty);
    } else if (!s_fc_state.motor_test_active) {
        flight_ctrl_reset_integrators();
        hal_motor_disarm_all();
    }

    s_loop_exec_us = c2_micros() - t0;
}

int main(void) {
    /* 1. Safe CH592 Core Boot (60 MHz PLL, LDO-only, Internal 32K LSI, SysTick) */
    c2_core_init();

    /* 2. Immediately clamp all 4 motor MOSFET gates LOW */
    hal_motor_init();

    /* 3. Load persistent configuration from 32 KB DataFlash */
    fc_config_load();

    /* 4. Initialize WS2812 nose LED, 2S VBAT ADC, Receiver (RF_PHY / ELRS) & WebSerial CLI */
    ws2812_fx_init(g_fc_cfg.ws2812_count);
    hal_fc_vbat_init();
    pt1_init(&s_vbat_lpf, 3.0f, 0.02f);
    s_vbat_mv = hal_fc_vbat_read_mv();
    pt1_reset(&s_vbat_lpf, (float)s_vbat_mv);

    rx_mgr_init();
    c2_cli_init(&s_cli, hal_fc_uart1_write_str, fc_cli_exec);

    /* 5. Identify BMI2, load its configuration and enable PA5 INT2 DRDY. */
    bool imu_ok = imu_mgr_init();
    mahony_init(&s_ahrs, 1.5f, 0.05f);
    flight_ctrl_init((float)imu_mgr_get_odr_hz());
    fc_state_init(&s_fc_state, imu_ok);

    if (!rx_mgr_get()->using_crsf) {
        c2_cli_printf(hal_fc_uart1_write_str,
            "\n# C2-FC20-CH592 V2.0 Ready | MCU=CH592F@60MHz(LDO+LSI) | IMU=%s(id=0x%02X,st=0x%02X) | VBAT=%umV\n",
            imu_mgr_name(),
            bmi270_get_chip_id(), bmi270_get_internal_status(), s_vbat_mv);
        cli_send_pid_json(hal_fc_uart1_write_str);
    }

    /* 6. Register cooperative background tasks */
    c2_sched_init(&s_sched);
    c2_sched_add(&s_sched, "safety", task_safety_100hz,  10000u);
    c2_sched_add(&s_sched, "vbat",   task_vbat_50hz,     20000u);
    c2_sched_add(&s_sched, "led",    task_led_30hz,      33000u);
    c2_sched_add(&s_sched, "cli",    task_webserial_50hz,20000u);

    /* 7. Main Super-Loop: Hard-RT IMU DRDY + Fast RF Poll + Cooperative Tasks */
    while (1) {
        c2_core_poll_tmos();

        uint32_t drdy_us = 0;
        if (hal_fc_imu_drdy_consume(&drdy_us)) {
            fc_fast_flight_step(drdy_us);
        }

        uint32_t now_us = c2_micros();
        rx_mgr_poll(now_us);
        hal_fc_uart1_drain_tx();
        c2_sched_run(&s_sched, now_us);
    }
}

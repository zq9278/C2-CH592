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
#include "protocol/rf_power.h"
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
static bool     s_stream_en     = true;   /* WebSerial 50 Hz JSON telemetry stream */
static uint32_t s_loop_exec_us  = 0;
static uint32_t s_loop_dt_us    = 1250u;
static uint32_t s_last_imu_us   = 0;
typedef struct {
    uint32_t count, peak, over, gaps, imu, attitude, control, total, max_dt;
} loop_stats_t;
static loop_stats_t s_perf[2];

/* ---------------- WebSerial CLI Command Handler ---------------- */
/* Use 32-bit scaling for streaming telemetry. Only PID readback needs thousandths. */
static int32_t float_to_fixed_round(float v, uint32_t scale) {
    uint32_t bits;
    memcpy(&bits, &v, sizeof(bits));
    unsigned exponent = (bits >> 23) & 255u;
    if (exponent == 255u || exponent < (scale == 1000u ? 116u : 119u)) return 0;
    uint32_t magnitude = 999999u;
    if (exponent < 150u) {
        unsigned shift = 150u - exponent;
        uint32_t significand = (bits & 0x7fffffu) | 0x800000u;
        if (scale == 1000u) {
            uint64_t scaled = (uint64_t)significand * 1000u;
            magnitude = (uint32_t)((scaled + (1ull << (shift - 1u))) >> shift);
        } else {
            magnitude = (significand * scale + (1u << (shift - 1u))) >> shift;
        }
        if (magnitude > 999999u) magnitude = 999999u;
    }
    return (bits >> 31) ? -(int32_t)magnitude : (int32_t)magnitude;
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
    int32_t d10 = float_to_fixed_round(v, 10u);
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
    int32_t d100 = float_to_fixed_round(v, 100u);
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

static char *append_fixed3(char *p, float v) {
    int32_t d = float_to_fixed_round(v, 1000u);
    if (d < 0) { *p++ = '-'; d = -d; }
    p = append_u32(p, (uint32_t)d / 1000u);
    *p++ = '.';
    *p++ = (char)('0' + d / 100 % 10);
    *p++ = (char)('0' + d / 10 % 10);
    *p++ = (char)('0' + d % 10);
    return p;
}

static char *append_hex(char *p, uint32_t value, unsigned digits) {
    while (digits) *p++ = "0123456789ABCDEF"[(value >> (4u * --digits)) & 15u];
    return p;
}

/* Synchronous main-loop writer. Avoid stdio conversion and share one buffer
 * between responses. Each line is <256 bytes even with 10-digit counters. */
static char s_reply[320];
static void cli_line(c2_cli_write_fn w, char *p) {
    *p++ = '\n';
    w(s_reply, (size_t)(p - s_reply));
}

static void cli_send_pid_json(c2_cli_write_fn w) {
    char *p = append_fixed2(append_str(s_reply, "$P,{\"rp\":"), g_fc_cfg.rate_roll.kp);
    p = append_fixed2(append_str(p, ",\"ri\":"), g_fc_cfg.rate_roll.ki);
    p = append_fixed3(append_str(p, ",\"rd\":"), g_fc_cfg.rate_roll.kd);
    p = append_fixed2(append_str(p, ",\"pp\":"), g_fc_cfg.rate_pitch.kp);
    p = append_fixed2(append_str(p, ",\"pi\":"), g_fc_cfg.rate_pitch.ki);
    p = append_fixed3(append_str(p, ",\"pd\":"), g_fc_cfg.rate_pitch.kd);
    p = append_fixed2(append_str(p, ",\"yp\":"), g_fc_cfg.rate_yaw.kp);
    p = append_fixed2(append_str(p, ",\"yi\":"), g_fc_cfg.rate_yaw.ki);
    p = append_fixed2(append_str(p, ",\"akp\":"), g_fc_cfg.angle_kp);
    p = append_u32(append_str(p, ",\"align\":"), g_fc_cfg.imu_align);
    p = append_u32(append_str(p, ",\"idle\":"), g_fc_cfg.motor_idle_duty);
    p = append_u32(append_str(p, ",\"vcomp\":"), g_fc_cfg.vbat_comp_en);
    p = append_u32(append_str(p, ",\"props_out\":"), g_fc_cfg.yaw_props_out);
    p = append_u32(append_str(p, ",\"glpf\":"), g_fc_cfg.gyro_lpf_hz);
    *p++ = '}';
    cli_line(w, p);
}

static void cli_send_perf(c2_cli_write_fn w, unsigned i) {
    loop_stats_t *v = &s_perf[i];
    unsigned n = v->count ? v->count : 1;
    char *p = append_u32(append_str(s_reply, "# armed="), i);
    p = append_u32(append_str(p, " n="), v->count);
    p = append_u32(append_str(p, " imu="), v->imu / n);
    p = append_u32(append_str(p, " attitude="), v->attitude / n);
    p = append_u32(append_str(p, " ctrl="), v->control / n);
    p = append_u32(append_str(p, " avg="), v->total / n);
    p = append_u32(append_str(p, " peak="), v->peak);
    p = append_u32(append_str(p, " over="), v->over);
    p = append_u32(append_str(p, " gaps="), v->gaps);
    p = append_u32(append_str(p, " max_dt="), v->max_dt);
    cli_line(w, p);
    memset(v, 0, sizeof(*v));
}

static void cli_send_status(c2_cli_write_fn w, unsigned part) {
    const rx_status_t *rx = rx_mgr_get();
    char *p;
    if (part == 0u) {
        p = append_u32(append_str(s_reply, "# state="), s_fc_state.state);
        p = append_hex(append_str(p, " faults=0x"), s_fc_state.fault_mask, 2);
        p = append_u32(append_str(p, " imu="), imu_mgr_get_type());
        p = append_hex(append_str(p, "(id=0x"), bmi270_get_chip_id(), 2);
        p = append_hex(append_str(p, ",st=0x"), bmi270_get_internal_status(), 2);
        p = append_u32(append_str(p, ") vbat="), s_vbat_mv);
        p = append_u32(append_str(p, "mV lq="), rx->lq_pct);
        p = append_u32(append_str(p, "% loop="), s_loop_exec_us);
        p = append_u32(append_str(p, "us/"), s_loop_dt_us);
        cli_line(w, append_str(p, "us"));
    } else if (part == 1u) {
        p = append_u32(append_str(s_reply, "# rf bound="), g_fc_cfg.rf_bound);
        p = append_u32(append_str(p, " bm="), rx->bind_mode);
        p = append_hex(append_str(p, " aa=0x"), g_fc_cfg.rf_access_addr, 8);
        p = append_hex(append_str(p, " seed=0x"), g_fc_cfg.rf_fhss_seed, 4);
        p = append_i32(append_str(p, " rssi="), rx->rssi_dbm);
        p = append_u32(append_str(p, "dBm cfg="), rx->dbg_cfg_rc);
        p = append_u32(append_str(p, " rx="), rx->dbg_rx_rc);
        p = append_u32(append_str(p, " ok="), rx->dbg_cb_ok);
        p = append_u32(append_str(p, " crc="), rx->dbg_cb_crc);
        p = append_u32(append_str(p, " tx="), rx->dbg_cb_tx);
        p = append_u32(append_str(p, " rsr="), rx->dbg_last_rsr);
        p = append_i32(append_str(p, " lrssi="), rx->dbg_last_rssi);
        p = append_u32(append_str(p, " llen="), rx->dbg_last_len);
        p = append_hex(append_str(p, " lhdr=0x"), rx->dbg_last_hdr, 2);
        cli_line(w, p);
    } else if (part == 2u) {
        p = append_u32(append_str(s_reply, "# rx alive="), rx->link_alive);
        p = append_u32(append_str(p, " arm="), rx->raw.arm);
        p = append_u32(append_str(p, " retry="), rx->rx_start_errors);
        p = append_u32(append_str(p, " ack_timeout="), rx->ack_timeouts);
        p = append_u32(append_str(p, " missed="), rx->missed_slots);
        p = append_u32(append_str(p, " duplicate="), rx->duplicates);
        cli_line(w, p);
    } else {
        p = append_str(s_reply, "# raw");
        for (unsigned i = 0; i < sizeof(rx->dbg_raw); ++i) {
            *p++ = ' ';
            p = append_hex(p, rx->dbg_raw[i], 2);
        }
        cli_line(w, p);
    }
}

/* Drain one diagnostic line per opportunity, away from the 20 ms serial
 * task. Repeated requests coalesce. Motor stop commands stay synchronous. */
/* Split diagnostics so the 115200 baud stream always has room for flight
 * telemetry. One summary and four groups of four physical channel IDs. */
static void cli_send_radio(unsigned part) {
    const rx_status_t *rx = rx_mgr_get();
    const rf_diag_t *d = &rx->radio;
    char *p = append_str(s_reply, part ? "$H,[" : "$W,[");
    if (!part) {
        uint32_t age = c2_micros() - rx->last_rx_us;
        bool live = rx->link_alive && age < C2_RF_LOSS_US;
        const int32_t v[] = {
            live ? rx->rssi_dbm : -128, rx->lq_pct,
            live && d->return_lq != C2_RF_NO_ACK ? d->return_rssi : -128,
            live ? d->return_lq : C2_RF_NO_ACK, d->stage,
            live ? (int32_t)(age/1000u) : -1, d->requested, d->applied
        };
        for (unsigned i=0; i<sizeof(v)/sizeof(v[0]); ++i) {
            if (i) *p++ = ',';
            p = append_i32(p, v[i]);
        }
        const uint32_t counts[] = {
            d->interval_us, d->longest_us, d->retries, d->recovered,
            d->outages, d->changes, rx->dbg_cb_crc, d->warnings, d->levels
        };
        for (unsigned i=0; i<sizeof(counts)/sizeof(counts[0]); ++i) {
            *p++ = ',';
            p = append_u32(p, counts[i]);
        }
    } else {
        unsigned begin = (part-1u)*4u;
        p = append_u32(p, begin);
        for (unsigned i=begin; i<begin+4u; ++i) {
            const rf_channel_t *ch = &d->ch[i];
            *p++ = ','; p = append_u32(p, rx_mgr_channel(i));
            *p++ = ','; p = append_u32(p, ch->ok);
            *p++ = ','; p = append_u32(p, ch->missed);
            *p++ = ','; p = append_u32(p, ch->crc);
        }
    }
    *p++ = ']';
    cli_line(hal_fc_uart1_write_str, p);
}

static uint8_t s_perf_pending, s_status_pending, s_radio_pending;
static uint32_t s_reply_us;
static void cli_drain_diagnostics(uint32_t now_us) {
    if (!(s_perf_pending | s_status_pending | s_radio_pending) || now_us - s_reply_us < 2000u) return;
    uint32_t age = now_us - s_last_imu_us;
    bool armed = s_fc_state.state == C2_FC_STATE_ARMED || s_fc_state.state == C2_FC_STATE_FAILSAFE;
    if (age > (armed ? 1120u : 800u) && age < 2500u) return;
    s_reply_us = now_us;
    if (s_perf_pending) {
        cli_send_perf(hal_fc_uart1_write_str, 2u - s_perf_pending);
        --s_perf_pending;
    } else if (s_status_pending) {
        cli_send_status(hal_fc_uart1_write_str, 4u - s_status_pending);
        --s_status_pending;
    } else {
        cli_send_radio(5u - s_radio_pending);
        --s_radio_pending;
    }
}

static bool settings_safe(void) {
    const rx_status_t *rx = rx_mgr_get();
    return s_fc_state.state == C2_FC_STATE_DISARMED && !s_fc_state.motor_test_active &&
           !rx->bind_mode && !rx->last_cal_us &&
           (!rx->link_alive || (!rx->raw.arm && rx->raw.throttle <= 50u));
}

static void cli_send_power(c2_cli_write_fn w) {
    const rx_status_t *rx = rx_mgr_get();
    char *p = append_str(s_reply, "$R,{\"fc\":");
    p = c2_power_valid(rx->fc_power) ? append_i32(p, c2_power_dbm[rx->fc_power]) : append_str(p, "null");
    p = append_str(p, ",\"rc\":");
    p = rx->link_alive && !rx->bind_mode && !rx->last_cal_us && c2_power_valid(rx->rc_power)
        ? append_i32(p, c2_power_dbm[rx->rc_power]) : append_str(p, "null");
    p = append_i32(append_str(p, ",\"set\":["), c2_power_dbm[g_fc_cfg.fc_power]);
    p = append_i32(append_str(p, ","), c2_power_dbm[g_fc_cfg.rc_power]);
    cli_line(w, append_str(p, "]}"));
}

static void fc_cli_exec(const char *line, c2_cli_write_fn w) {
    if (strcmp(line, "help") == 0) {
        c2_cli_printf(w,
            "# C2-FC20-CH592 V2.0 (BMI220/260/270, WS2812=NOSE, M1=FL M2=RL M3=FR M4=RR)\n"
            "# Cmds: status | perf | rfdiag | power [fc_dBm rc_dBm] | powerboot fc rc | get | set <key> <val> | motor <1..4> <0..500> | stop | estop | cal_gyro | cal_level | bind | save | defaults | stream <0|1> | reboot\n");
    } else if (strcmp(line, "airinfo") == 0) {
        uint32_t t0 = R32_TMR0_COUNT, t2 = R32_TMR2_COUNT;
        c2_cli_printf(w, "# air=%uMbps t0=%u t2=%u delta=%u\n", C2_AIR_MBPS,
                      t0, t2, (t0+FC_MOTOR_PWM_PERIOD-t2)%FC_MOTOR_PWM_PERIOD);
    } else if (strcmp(line, "rfdiag") == 0) {
        if (!s_radio_pending) s_radio_pending = 5;
    } else if (strcmp(line, "get") == 0) {
        cli_send_pid_json(w);
    } else if (strcmp(line, "power") == 0) {
        cli_send_power(w);
    } else if (strncmp(line, "power ", 6) == 0 || strncmp(line, "powerboot ", 10) == 0) {
        bool restart = line[5] == 'b';
        const char *args = line + (restart ? 10 : 6);
        int f, r;
        char tail;
        const rx_status_t *rx = rx_mgr_get();
        if (sscanf(args, "%3d %3d%c", &f, &r, &tail) != 2 ||
            !strchr(args, ' ') || !c2_power_code(f) || !c2_power_code(r)) {
            c2_cli_printf(w, "# ERR power invalid dBm\n");
        } else if (!settings_safe() || rx->using_crsf) {
            c2_cli_printf(w, "# ERR power disarm, idle and exit bind first\n");
        } else if (restart && (!rx->link_alive || !c2_power_valid(rx->rc_power) ||
                               c2_micros() - rx->last_rx_us >= 50000u || (f != 9 && r != 9))) {
            c2_cli_printf(w, "# ERR powerboot needs locked live link and +9 dBm\n");
        } else if (!restart && ((f == 9 && rx->fc_power != C2_PWR_HIGH) ||
                                (r == 9 && rx->rc_power != C2_PWR_HIGH))) {
            c2_cli_printf(w, "# ERR power use powerboot for +9 dBm\n");
        } else if ((!rx->link_alive || !c2_power_valid(rx->rc_power)) &&
                   c2_power_code(r) != g_fc_cfg.rc_power && r != 0) {
            c2_cli_printf(w, "# ERR power remote unavailable\n");
        } else {
            const uint8_t old_f = g_fc_cfg.fc_power, old_r = g_fc_cfg.rc_power;
            g_fc_cfg.fc_power = c2_power_code(f);
            g_fc_cfg.rc_power = c2_power_code(r);
            if (restart) {
                hal_motor_disarm_all();
                if (!fc_config_save()) {
                    g_fc_cfg.fc_power = old_f;
                    g_fc_cfg.rc_power = old_r;
                    c2_cli_printf(w, "# ERR powerboot save failed\n");
                    return;
                }
                c2_cli_printf(w, "# OK powerboot saved, rebooting\n");
                c2_delay_ms(25);
                SYS_ResetExecute();
                return;
            }
            c2_cli_printf(w, "# OK power requested\n");
        }
        cli_send_power(w);
    } else if (strcmp(line, "perf") == 0) {
        if (!s_perf_pending) s_perf_pending = 2;
    } else if (strcmp(line, "status") == 0) {
        if (!s_status_pending) s_status_pending = 4;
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
        if (settings_safe() && !rx_mgr_get()->using_crsf) {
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
            if (!__builtin_isfinite(val)) {
                c2_cli_printf(w, "# ERR invalid value\n");
                return;
            }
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
            else if (strcmp(key, "props_out") == 0) {
                if (!settings_safe() || (val != 0.0f && val != 1.0f)) {
                    c2_cli_printf(w, "# ERR props_out needs 0/1, disarm and idle\n");
                    cli_send_pid_json(w);
                    return;
                }
                g_fc_cfg.yaw_props_out = (uint8_t)val;
            }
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
        if (settings_safe()) {
            bool ok = fc_config_save();
            c2_cli_printf(w, ok ? "# OK saved to DataFlash\n" : "# ERR save failed\n");
        } else {
            c2_cli_printf(w, "# ERR disarm before save\n");
        }
    } else if (strcmp(line, "defaults") == 0) {
        if (settings_safe()) {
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
    C2_UNUSED(now_us);
    uint32_t now_ms = c2_millis();
    const rx_status_t *rx = rx_mgr_get();
    fc_state_update(&s_fc_state, now_ms, rx, &s_ahrs, s_vbat_mv);

    bool flight = s_fc_state.state == C2_FC_STATE_ARMED || s_fc_state.state == C2_FC_STATE_FAILSAFE;
    /* Apply prop-off bench motor test or hard-cut when disarmed */
    if (!flight) {
        if (s_fc_state.motor_test_active) {
            hal_motor_set_all(s_fc_state.motor_test_duty);
        } else {
            hal_motor_disarm_all();
        }
    }
    rx_mgr_set_outputs_active(flight || s_fc_state.motor_test_active);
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
    C2_UNUSED(now_us);
    ws2812_fx_update(c2_millis(),
                     s_fc_state.state,
                     s_fc_state.fault_mask,
                     rx->raw.led_mode,
                     rx->bind_mode,
                     s_vbat_mv);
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
    char *p = s_reply;
    p = append_str(p, "$T,{\"t\":");   p = append_u32(p, c2_millis());
    p = append_str(p, ",\"st\":");     p = append_u32(p, (uint32_t)s_fc_state.state);
    p = append_str(p, ",\"flt\":");    p = append_u32(p, (uint32_t)s_fc_state.fault_mask);
    p = append_str(p, ",\"vb\":");     p = append_u32(p, (uint32_t)s_vbat_mv);
    p = append_str(p, ",\"lq\":");     p = append_u32(p, (uint32_t)rx->lq_pct);
    /* [ARM=0/1, age ms], code 2=no control, 3=binding. */
    p = append_str(p, ",\"rx\":[");
    p = append_u32(p, rx->bind_mode ? 3u : (!rx->link_alive ? 2u : (unsigned)rx->raw.arm));
    *p++ = ',';
    p = append_u32(p, rx->link_alive ? (now_us - rx->last_rx_us) / 1000u : 0u);
    *p++ = ']';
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
    hal_fc_uart1_write_str(s_reply, (size_t)(p - s_reply));
}

/* ---------------- Hard-RT 800 Hz IMU/AHRS/PID/Mixer Step ---------------- */
static void fc_fast_flight_step(uint32_t drdy_us) {
    uint32_t t0 = c2_micros();
    uint32_t dt_us = (s_last_imu_us != 0u) ? (uint32_t)(drdy_us - s_last_imu_us) : 1250u;
    s_last_imu_us = drdy_us;
    const uint32_t sample_interval = dt_us;
    if (dt_us < 500u || dt_us > 5000u) dt_us = 1250u;
    s_loop_dt_us = dt_us;
    float dt_s = (float)dt_us * 1e-6f;

    imu_data_t imu;
    if (!imu_mgr_update(drdy_us, &imu)) return;
    uint32_t t1 = c2_micros();

    mahony_update(&s_ahrs, &imu.gyro_dps, &imu.acc_g, dt_s);
    uint32_t t2 = c2_micros();
    rx_mgr_smooth_step(dt_s);

    bool is_armed = (s_fc_state.state == C2_FC_STATE_ARMED) || (s_fc_state.state == C2_FC_STATE_FAILSAFE);
    bool is_fs    = (s_fc_state.state == C2_FC_STATE_FAILSAFE);

    if (is_armed) {
        const rx_status_t *rx = rx_mgr_get();
        c2_rc_cmd_t guarded = rx->smooth;
        uint32_t age = c2_micros() - rx->last_rx_us;
        rx_mgr_guard_command(&guarded, age);
        if ((age >= 30000u || is_fs) && guarded.throttle > rx->raw.throttle)
            guarded.throttle = rx->raw.throttle;
        flight_ctrl_update(&guarded, &imu.gyro_dps, &s_ahrs, s_vbat_mv, dt_s, true, is_fs, &s_ctrl_out);
        hal_motor_set_all(s_ctrl_out.motor_duty);
    } else if (!s_fc_state.motor_test_active) {
        flight_ctrl_reset_integrators();
        hal_motor_disarm_all();
    }

    s_loop_exec_us = c2_micros() - t0;
    loop_stats_t *p = &s_perf[is_armed];
    if (p->count >= 500000u) memset(p, 0, sizeof(*p));
    p->count++;
    p->imu += t1 - t0;
    p->attitude += t2 - t1;
    p->control += s_loop_exec_us - (t2 - t0);
    p->total += s_loop_exec_us;
    if (s_loop_exec_us > p->peak) p->peak = s_loop_exec_us;
    if (s_loop_exec_us >= 1250u) p->over++;
    if (sample_interval > 1875u) p->gaps++;
    if (sample_interval > p->max_dt) p->max_dt = sample_interval;
}

int main(void) {
    /* 1. Safe CH592 Core Boot (60 MHz PLL, LDO-only, Internal 32K LSI, SysTick) */
    c2_core_init();

    /* 2. Immediately clamp all 4 motor MOSFET gates LOW */
    hal_motor_init();

    /* 3. Load persistent configuration from 32 KB DataFlash */
    fc_config_load();

    /* 4. Initialize WS2812 nose LED and 2S VBAT ADC */
    ws2812_fx_init(g_fc_cfg.ws2812_count);
    hal_fc_vbat_init();
    pt1_init(&s_vbat_lpf, 3.0f, 0.02f);
    s_vbat_mv = hal_fc_vbat_read_mv();
    pt1_reset(&s_vbat_lpf, (float)s_vbat_mv);

    /* 5. Identify BMI2, load its configuration and enable PA5 INT2 DRDY. */
    bool imu_ok = imu_mgr_init();
    mahony_init(&s_ahrs, 1.5f, 0.05f);
    flight_ctrl_init((float)imu_mgr_get_odr_hz());
    fc_state_init(&s_fc_state, imu_ok);
    /* Do not accept a control frame before the blocking BMI startup sequence. */
    rx_mgr_init();
    c2_cli_init(&s_cli, hal_fc_uart1_write_str, fc_cli_exec);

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
        if (s_perf_pending || s_status_pending || s_radio_pending) cli_drain_diagnostics(c2_micros());
    }
}

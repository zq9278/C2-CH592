#include "control/flight_ctrl.h"
#include "fc_config.h"
#include "board_fc_v2.h"
#include "math/fp_math.h"
#include "math/filter.h"
#include <string.h>

typedef struct {
    float        integrator;
    float        prev_meas;
    float        prev_setpoint;
    pt1_filter_t d_lpf;
} pid_axis_t;

static pid_axis_t s_pid[3];
static float      s_loop_hz = 800.0f;

void flight_ctrl_init(float loop_hz) {
    s_loop_hz = (loop_hz > 10.0f) ? loop_hz : 800.0f;
    float dt_s = 1.0f / s_loop_hz;
    memset(s_pid, 0, sizeof(s_pid));
    for (int i = 0; i < 3; i++) {
        pt1_init(&s_pid[i].d_lpf, (float)g_fc_cfg.dterm_lpf_hz, dt_s);
    }
}

void flight_ctrl_reset_integrators(void) {
    for (int i = 0; i < 3; i++) {
        s_pid[i].integrator = 0.0f;
    }
}

static float pid_step(pid_axis_t *ax,
                      const fc_pid_gains_t *g,
                      float setpoint_dps,
                      float meas_dps,
                      float dt_s,
                      float inv_dt_s,
                      bool allow_i) {
    float err = setpoint_dps - meas_dps;
    float delta_sp = setpoint_dps - ax->prev_setpoint;

    /* Proportional */
    float p_term = g->kp * err;

    /* Integral with I-term Relax on fast stick moves */
    if (allow_i) {
        float sp_rate = delta_sp * inv_dt_s;
        float abs_sp_rate = (sp_rate < 0.0f) ? -sp_rate : sp_rate;
        float relax = 1.0f - c2_clampf(abs_sp_rate * 0.0025f, 0.0f, 0.85f);
        ax->integrator = c2_clampf(ax->integrator + g->ki * err * dt_s * relax,
                                   -g->i_limit, g->i_limit);
    } else {
        ax->integrator *= 0.95f;
    }

    /* Derivative-on-measurement (no setpoint kick) + PT1 LPF */
    float d_term = 0.0f;
    if (g->kd != 0.0f) {
        float d_raw = -(meas_dps - ax->prev_meas) * inv_dt_s;
        d_term = g->kd * pt1_apply(&ax->d_lpf, d_raw);
    } else {
        ax->d_lpf.state = 0.0f;
    }

    /* Feedforward */
    float ff_term = g->kff * delta_sp * 10.0f;

    ax->prev_meas     = meas_dps;
    ax->prev_setpoint = setpoint_dps;

    return c2_clampf(p_term + ax->integrator + d_term + ff_term, -1000.0f, 1000.0f);
}

void flight_ctrl_update(const c2_rc_cmd_t *rc,
                        const vec3_f_t *gyro_dps,
                        const mahony_ahrs_t *ahrs,
                        uint16_t vbat_mv,
                        float dt_s,
                        bool armed,
                        bool failsafe,
                        fc_ctrl_out_t *out) {
    if (!armed) {
        flight_ctrl_reset_integrators();
        out->out_roll = out->out_pitch = out->out_yaw = 0.0f;
        for (int i = 0; i < 4; i++) out->motor_duty[i] = 0u;
        return;
    }

    /* Normalized stick inputs (-1.0 .. +1.0) and throttle (0.0 .. 1.0) */
    float stick_r   = (float)rc->roll  * 0.001f;
    float stick_p   = (float)rc->pitch * 0.001f;
    float stick_y   = (float)rc->yaw   * 0.001f;
    float thr_norm  = (float)rc->throttle * 0.001f;

    /* Failsafe gentle level descent override */
    if (failsafe) {
        stick_r  = 0.0f;
        stick_p  = 0.0f;
        stick_y  = 0.0f;
        /* 35% is a ceiling, never a request to increase thrust on loss. */
        if (thr_norm > 0.35f) thr_norm = 0.35f;
    }

    float sp_roll_dps, sp_pitch_dps, sp_yaw_dps;
    bool angle_mode = failsafe || (rc->mode != C2_MODE_ACRO);

    if (angle_mode) {
        float max_ang = (rc->mode == C2_MODE_ANGLE_HIGH)
                        ? g_fc_cfg.max_angle_high_deg
                        : g_fc_cfg.max_angle_low_deg;

        /* Apply optional Headless rotation in Angle mode */
        if (rc->headless && !failsafe) {
            int32_t dyaw_d10 = (int32_t)(mahony_get_headless_delta_deg(ahrs) * 10.0f);
            float c = (float)c2_cos_q16(dyaw_d10) * (1.0f / 65536.0f);
            float s = (float)c2_sin_q16(dyaw_d10) * (1.0f / 65536.0f);
            float p_rot =  c * stick_p + s * stick_r;
            float r_rot = -s * stick_p + c * stick_r;
            stick_p = p_rot;
            stick_r = r_rot;
        }

        /* Add RC 5-way trim offsets (in 0.1 deg units) */
        float target_roll_deg  = stick_r * max_ang + (float)rc->trim_roll_d10  * 0.1f;
        float target_pitch_deg = stick_p * max_ang + (float)rc->trim_pitch_d10 * 0.1f;

        sp_roll_dps  = c2_clampf((target_roll_deg  - ahrs->roll_deg)  * g_fc_cfg.angle_kp, -350.0f, 350.0f);
        sp_pitch_dps = c2_clampf((target_pitch_deg - ahrs->pitch_deg) * g_fc_cfg.angle_kp, -350.0f, 350.0f);
    } else {
        /* Pure Acro rate mode */
        sp_roll_dps  = stick_r * g_fc_cfg.max_rate_acro_dps;
        sp_pitch_dps = stick_p * g_fc_cfg.max_rate_acro_dps;
    }
    sp_yaw_dps = stick_y * g_fc_cfg.max_rate_yaw_dps;

    /* Allow I-term growth only once throttle lifts above idle band */
    bool allow_i = (thr_norm > 0.08f);
    float inv_dt_s = 1.0f / dt_s;

    float u_r = pid_step(&s_pid[0], &g_fc_cfg.rate_roll,  sp_roll_dps,  gyro_dps->x, dt_s, inv_dt_s, allow_i);
    float u_p = pid_step(&s_pid[1], &g_fc_cfg.rate_pitch, sp_pitch_dps, gyro_dps->y, dt_s, inv_dt_s, allow_i);
    float u_y = pid_step(&s_pid[2], &g_fc_cfg.rate_yaw,   sp_yaw_dps,   gyro_dps->z, dt_s, inv_dt_s, allow_i);
    out->out_roll  = u_r;
    out->out_pitch = u_p;
    out->out_yaw   = u_y;

    /* 2S VBAT Sag Compensation (cached when vbat_mv changes at 50 Hz -> avoids 800 Hz __divsf3) */
    static uint16_t s_last_vbat_mv = 0;
    static uint16_t s_last_nom_mv  = 0;
    static float    s_cached_vscale = 1.0f;
    float vbat_scale = 1.0f;
    if (g_fc_cfg.vbat_comp_en && vbat_mv > 5500u && vbat_mv < 9000u) {
        if (vbat_mv != s_last_vbat_mv || g_fc_cfg.vbat_nom_mv != s_last_nom_mv) {
            s_last_vbat_mv  = vbat_mv;
            s_last_nom_mv   = g_fc_cfg.vbat_nom_mv;
            s_cached_vscale = c2_clampf((float)g_fc_cfg.vbat_nom_mv / (float)vbat_mv, 0.88f, 1.18f);
        }
        vbat_scale = s_cached_vscale;
    }

    float base_thr = (float)g_fc_cfg.motor_idle_duty +
                     thr_norm * (float)(FC_MOTOR_PWM_PERIOD - g_fc_cfg.motor_idle_duty);
    base_thr *= vbat_scale;

    /* Scale PID outputs (+/-1000) into PWM range (+/-1000 ticks) with VBAT compensation */
    float mr = u_r * vbat_scale;
    float mp = u_p * vbat_scale;
    float my = u_y * vbat_scale * (g_fc_cfg.yaw_props_out ? -1.0f : 1.0f);

    /*
     * Quad-X Mixer in FRD body frame (+X=WS2812 Nose, +Y=Right, +Z=Down):
     *   Logical [0] FL (M1, CW ): +Thr +Roll +Pitch -Yaw
     *   Logical [1] RL (M2, CCW): +Thr +Roll -Pitch +Yaw
     *   Logical [2] FR (M3, CCW): +Thr -Roll +Pitch +Yaw
     *   Logical [3] RR (M4, CW ): +Thr -Roll -Pitch -Yaw
     */
    float mix[4];
    mix[0] = base_thr + mr + mp - my; /* FL */
    mix[1] = base_thr + mr - mp + my; /* RL */
    mix[2] = base_thr - mr + mp + my; /* FR */
    mix[3] = base_thr - mr - mp - my; /* RR */

    /* Anti-saturation dynamic throttle shift (preserves attitude authority near limits) */
    float min_m = mix[0], max_m = mix[0];
    for (int i = 1; i < 4; i++) {
        if (mix[i] < min_m) min_m = mix[i];
        if (mix[i] > max_m) max_m = mix[i];
    }
    const float lo_lim = (float)g_fc_cfg.motor_idle_duty;
    const float hi_lim = (float)FC_MOTOR_PWM_PERIOD;
    if (max_m > hi_lim) {
        float shift = max_m - hi_lim;
        for (int i = 0; i < 4; i++) mix[i] -= shift;
    } else if (min_m < lo_lim && thr_norm > 0.05f) {
        float shift = lo_lim - min_m;
        for (int i = 0; i < 4; i++) mix[i] += shift;
    }

    /* Map logical [FL, RL, FR, RR] -> physical motor ports via g_fc_cfg.motor_map[] */
    for (int i = 0; i < 4; i++) {
        uint8_t phys = g_fc_cfg.motor_map[i] & 0x03u;
        float clamped = c2_clampf(mix[i], lo_lim, hi_lim);
        out->motor_duty[phys] = (uint16_t)(clamped + 0.5f);
    }
}

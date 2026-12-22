#include "input/stick_input.h"
#include "rc_config.h"
#include "hal_rc_periph.h"
#include "math/fp_math.h"
#include <string.h>

static int32_t  s_ema_q4[4];
static uint16_t s_prev_raw[4];
static bool     s_inited = false;

/* 200 Hz. Hold still for 0.5 s, then return to neutral for 0.2 s. */
#define CENTER_SAMPLES 100u
#define RETURN_SAMPLES 40u
#define CENTER_JITTER  40u
#define MIN_HALF_SPAN  180u
static c2_cal_pkt_t cal;
static uint32_t center_sum[4];
static uint16_t mid[4], prev[4], older[4];
static uint8_t neutral_count;

void rc_stick_init(void) {
    uint16_t init_raw[4];
    hal_rc_adc_read_sticks(init_raw);
    for (int i = 0; i < 4; i++) {
        s_ema_q4[i]   = (int32_t)init_raw[i] << 4;
        s_prev_raw[i] = init_raw[i];
    }
    s_inited = true;
}

static int16_t map_centered_axis(uint16_t raw, uint8_t ch) {
    uint16_t lo  = g_rc_cfg.stick_min[ch];
    uint16_t mid = g_rc_cfg.stick_mid[ch];
    uint16_t hi  = g_rc_cfg.stick_max[ch];
    int16_t  v;

    if (raw >= mid) {
        v = (int16_t)c2_map_i32((int32_t)raw, (int32_t)mid, (int32_t)hi, 0, 1000);
    } else {
        v = (int16_t)c2_map_i32((int32_t)raw, (int32_t)lo, (int32_t)mid, -1000, 0);
    }
    if (g_rc_cfg.stick_invert[ch]) v = (int16_t)-v;
    v = c2_apply_deadband_i16(v, (int16_t)g_rc_cfg.deadband);
    v = c2_apply_expo_i16(v, g_rc_cfg.expo_pct);
    return v;
}

static uint16_t map_throttle_axis(uint16_t raw) {
    uint16_t lo = g_rc_cfg.stick_min[3];
    uint16_t hi = g_rc_cfg.stick_max[3];
    int32_t  t  = g_rc_cfg.stick_invert[3]
                  ? c2_map_i32((int32_t)raw, (int32_t)hi, (int32_t)lo, 0, 1000)
                  : c2_map_i32((int32_t)raw, (int32_t)lo, (int32_t)hi, 0, 1000);
    /* Bottom 3% zero-snap guarantees reliable arming interlock */
    if (t < 30) return 0u;
    return (uint16_t)c2_map_i32(t, 30, 1000, 0, 1000);
}

void rc_stick_update_200hz(rc_stick_state_t *out) {
    if (!s_inited) rc_stick_init();

    uint16_t sample[4];
    hal_rc_adc_read_sticks(sample);

    bool moved = false;
    for (int i = 0; i < 4; i++) {
        /* Fast integer EMA (alpha = 0.5) on top of 8x hardware oversampling */
        int32_t s_q4 = (int32_t)sample[i] << 4;
        s_ema_q4[i] += (s_q4 - s_ema_q4[i]) >> 1;
        uint16_t f = (uint16_t)(s_ema_q4[i] >> 4);
        out->raw[i] = f;
        if (C2_ABS((int32_t)f - (int32_t)s_prev_raw[i]) > 25) {
            moved = true;
            s_prev_raw[i] = f;
        }
    }

    out->roll     = map_centered_axis(out->raw[0], 0u);
    out->pitch    = map_centered_axis(out->raw[1], 1u);
    out->yaw      = map_centered_axis(out->raw[2], 2u);
    out->throttle = map_throttle_axis(out->raw[3]);
    out->moved    = moved;
}

void rc_stick_cal_begin(void) {
    memset(&cal, 0, sizeof(cal));
    neutral_count = 0;
}

static uint16_t median3(uint16_t a, uint16_t b, uint16_t c) {
    if (a > b) { uint16_t tmp = a; a = b; b = tmp; }
    return c < a ? a : (c > b ? b : c);
}

const c2_cal_pkt_t *rc_stick_cal_sample(bool arm_switch) {
    cal.arm_switch = arm_switch;
    if (cal.phase == C2_CAL_SAVED) return &cal;
    uint16_t adc[4];
    hal_rc_adc_read_sticks(adc);
    bool stable = true;
    for (int i = 0; i < 4; i++) {
        if (!cal.center_count) {
            prev[i] = older[i] = cal.low[i] = cal.high[i] = adc[i];
            center_sum[i] = 0;
        }
        uint16_t v = median3(adc[i], prev[i], older[i]);
        older[i] = prev[i];
        prev[i] = adc[i];
        cal.raw[i] = v;
        if (v < cal.low[i]) cal.low[i] = v;
        if (v > cal.high[i]) cal.high[i] = v;
        if (cal.high[i] > cal.low[i] + CENTER_JITTER) stable = false;
    }
    if (cal.phase == C2_CAL_CENTER) {
        if (!stable || arm_switch) {
            cal.center_count = 0;
            return &cal;
        }
        for (int i = 0; i < 4; i++) center_sum[i] += cal.raw[i];
        if (++cal.center_count == CENTER_SAMPLES) {
            for (int i = 0; i < 4; i++) mid[i] = center_sum[i] / CENTER_SAMPLES;
            cal.phase = C2_CAL_SWEEP;
        }
        return &cal;
    }
    bool neutral = !arm_switch;
    cal.complete_mask = 0;
    for (int i = 0; i < 3; i++) {
        if (mid[i] >= cal.low[i] + MIN_HALF_SPAN && cal.high[i] >= mid[i] + MIN_HALF_SPAN)
            cal.complete_mask |= 1u << i;
        if (C2_ABS((int)cal.raw[i] - (int)mid[i]) > CENTER_JITTER) neutral = false;
    }
    unsigned span = cal.high[3] - cal.low[3];
    unsigned idle = g_rc_cfg.stick_invert[3] ? cal.high[3] - cal.raw[3] : cal.raw[3] - cal.low[3];
    if (span >= 2 * MIN_HALF_SPAN) cal.complete_mask |= 8u;
    if (idle * 100u > span * 3u) neutral = false;
    if (cal.complete_mask != 15u) {
        cal.phase = C2_CAL_SWEEP;
    } else if (!neutral) {
        neutral_count = 0;
        cal.phase = C2_CAL_RETURN;
    } else {
        if (neutral_count < RETURN_SAMPLES) neutral_count++;
        if (cal.phase != C2_CAL_WRITE_ERROR)
            cal.phase = neutral_count == RETURN_SAMPLES ? C2_CAL_READY : C2_CAL_RETURN;
    }
    return &cal;
}

bool rc_stick_cal_finish_and_save(void) {
    if (cal.arm_switch || (cal.phase != C2_CAL_READY && cal.phase != C2_CAL_WRITE_ERROR))
        return false;
    rc_config_t previous = g_rc_cfg;
    for (int i = 0; i < 4; i++) {
        g_rc_cfg.stick_min[i] = cal.low[i];
        g_rc_cfg.stick_max[i] = cal.high[i];
        g_rc_cfg.stick_mid[i] = i == 3 ? (cal.low[i] + cal.high[i]) / 2u : mid[i];
    }
    if (!rc_config_save()) {
        g_rc_cfg = previous;
        cal.phase = C2_CAL_WRITE_ERROR;
        return false;
    }
    cal.phase = C2_CAL_SAVED;
    return true;
}

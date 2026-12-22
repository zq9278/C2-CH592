#include "led/ws2812_effects.h"
#include "hal_ws2812_fc.h"
#include "math/fp_math.h"

static void hsv_to_rgb(uint8_t h, uint8_t v, uint8_t *r, uint8_t *g, uint8_t *b) {
    uint8_t region = h / 43u;
    uint8_t rem    = (uint8_t)((h - region * 43u) * 6u);
    uint8_t q      = (uint8_t)(((uint16_t)v * (255u - rem)) >> 8);
    uint8_t t      = (uint8_t)(((uint16_t)v * rem) >> 8);
    switch (region) {
        case 0:  *r = v; *g = t; *b = 0; break;
        case 1:  *r = q; *g = v; *b = 0; break;
        case 2:  *r = 0; *g = v; *b = t; break;
        case 3:  *r = 0; *g = q; *b = v; break;
        case 4:  *r = t; *g = 0; *b = v; break;
        default: *r = v; *g = 0; *b = q; break;
    }
}

void ws2812_fx_init(uint8_t led_count) {
    hal_ws2812_init(led_count);
    hal_ws2812_fill(0, 20, 40);
    hal_ws2812_show();
}

void ws2812_fx_update(uint32_t now_ms,
                      c2_fc_state_t state,
                      uint8_t fault_mask,
                      c2_led_mode_t mode,
                      bool bind_mode,
                      uint16_t vbat_mv) {
    uint8_t r = 0, g = 0, b = 0;
    bool fast_blink = ((now_ms / 100u) & 1u) != 0u;
    bool slow_blink = ((now_ms / 400u) & 1u) != 0u;

    /* Highest priority: safety & fault overrides */
    if (state == C2_FC_STATE_FAULT || state == C2_FC_STATE_CRASH_LOCK) {
        r = fast_blink ? 80u : 0u;
    } else if (bind_mode) {
        r = fast_blink ? 50u : 0u;
        b = fast_blink ? 60u : 0u;
    } else if (state == C2_FC_STATE_CALIB) {
        r = fast_blink ? 50u : 0u;
        g = fast_blink ? 45u : 0u;
    } else if (state == C2_FC_STATE_FAILSAFE || (fault_mask & C2_FAULT_VBAT_CRIT)) {
        r = fast_blink ? 90u : 0u;
    } else if (mode == C2_LED_MODE_OFF) {
        r = g = b = 0u;
    } else if (mode == C2_LED_MODE_RAINBOW) {
        hsv_to_rgb((uint8_t)(now_ms >> 4), 48u, &r, &g, &b);
    } else if (mode == C2_LED_MODE_BREATHE) {
        uint8_t phase = (uint8_t)((now_ms >> 4) & 0xFFu);
        uint8_t bri   = (phase < 128u) ? phase : (uint8_t)(255u - phase);
        g = (uint8_t)(bri >> 2);
        b = (uint8_t)(bri >> 1);
    } else if (mode == C2_LED_MODE_VBAT) {
        int32_t pct = c2_map_i32((int32_t)vbat_mv, 6600, 8400, 0, 100);
        r = (uint8_t)((100 - pct) * 60 / 100);
        g = (uint8_t)(pct * 60 / 100);
    } else {
        /* Default STATUS mode: Green solid = ARMED, Blue breathe = DISARMED, Yellow = Low VBAT */
        if (fault_mask & C2_FAULT_VBAT_LOW) {
            r = slow_blink ? 60u : 10u;
            g = slow_blink ? 45u : 8u;
        } else if (state == C2_FC_STATE_ARMED) {
            g = 55u; /* Bright green nose indicator when armed */
        } else {
            b = slow_blink ? 45u : 8u;
        }
    }

    hal_ws2812_fill(r, g, b);
    hal_ws2812_show();
}

#include "hmi/led_pattern.h"
#include "hal_rc_periph.h"

void rc_led_update_50hz(uint32_t now_ms,
                        bool linked,
                        bool bind_mode,
                        bool calib_mode,
                        bool low_bat_any,
                        c2_flight_mode_t mode,
                        bool headless) {
    /* 1. D1 Red LED (PB4, silkscreen RF - pure digital GPIO) */
    bool rf_on = false;
    if (calib_mode) {
        rf_on = ((now_ms / 120u) & 1u) != 0u;
    } else if (bind_mode) {
        rf_on = ((now_ms / 60u) & 1u) != 0u; /* 8 Hz rapid bind blink */
    } else if (!linked) {
        rf_on = ((now_ms / 300u) & 1u) != 0u; /* Searching / link lost */
    } else if (low_bat_any) {
        uint32_t slot = (now_ms % 1000u) / 100u;
        rf_on = (slot == 0u || slot == 2u); /* Double flash on low battery */
    } else {
        rf_on = true; /* Solid linked */
    }
    hal_rc_led_rf(rf_on);

    /* 2. D2 Blue LED (PA11, silkscreen MD - independent TMR2 PWM) */
    uint16_t md_bri = 0;
    if (calib_mode) {
        md_bri = (((now_ms / 120u) & 1u) == 0u) ? 900u : 0u; /* Alternate with Red */
    } else if (headless) {
        /* Smooth breathing triangle wave (1.2s period) */
        uint32_t p = (now_ms % 1200u);
        md_bri = (uint16_t)((p < 600u) ? (p * 1000u / 600u) : ((1200u - p) * 1000u / 600u));
    } else if (mode == C2_MODE_ANGLE_LOW) {
        md_bri = 150u; /* Soft dim = Beginner */
    } else if (mode == C2_MODE_ANGLE_HIGH) {
        md_bri = 500u; /* Medium = Sport */
    } else {
        md_bri = 1000u; /* Full bright = Acro */
    }
    hal_rc_led_md_pwm(md_bri);
}

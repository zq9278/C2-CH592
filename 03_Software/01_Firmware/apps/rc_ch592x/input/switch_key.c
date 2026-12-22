#include "input/switch_key.h"
#include "board_rc_v2.h"
#include "hal_rc_periph.h"
#include <string.h>

#define KEY_NUM_BITS          9u
#define KEY_LONG_PRESS_MS     1500u
#define KEY_REPEAT_START_MS   500u
#define KEY_REPEAT_PERIOD_MS  150u

static uint16_t s_prev_raw      = 0;
static uint16_t s_stable        = 0;
static uint32_t s_press_ms[KEY_NUM_BITS];
static uint32_t s_repeat_ms[KEY_NUM_BITS];
static bool     s_long_fired[KEY_NUM_BITS];
static bool     s_arm_interlocked = true;

void rc_keys_init(void) {
    memset(s_press_ms, 0, sizeof(s_press_ms));
    memset(s_repeat_ms, 0, sizeof(s_repeat_ms));
    memset(s_long_fired, 0, sizeof(s_long_fired));
    s_prev_raw = hal_rc_read_buttons_raw();
    s_stable   = s_prev_raw;
    /* Lock ARM output if SW2 was left UP at power-on */
    s_arm_interlocked = (s_stable & RC_BTN_ARM) != 0u;
}

void rc_keys_update_50hz(uint32_t now_ms, uint16_t throttle_0_1000, rc_keys_event_t *ev) {
    uint16_t raw = hal_rc_read_buttons_raw();
    /* 2-sample (20..40 ms) unanimity debounce */
    uint16_t changed_stable = (uint16_t)((raw & s_prev_raw) | (s_stable & (raw | s_prev_raw)));
    s_prev_raw = raw;

    uint16_t rising  = (uint16_t)(changed_stable & ~s_stable);
    uint16_t falling = (uint16_t)(~changed_stable & s_stable);
    s_stable = changed_stable;

    ev->stable_mask = s_stable;
    ev->short_click = 0u;
    ev->long_press  = 0u;
    ev->repeat_tick = 0u;

    /* Clear power-on safety interlock once SW2 is DOWN and throttle is near zero */
    if (s_arm_interlocked && ((s_stable & RC_BTN_ARM) == 0u) && (throttle_0_1000 < 50u)) {
        s_arm_interlocked = false;
    }
    ev->arm_interlocked = s_arm_interlocked;

    for (uint8_t i = 0; i < KEY_NUM_BITS; i++) {
        uint16_t bit = (uint16_t)(1u << i);
        if (rising & bit) {
            s_press_ms[i]   = now_ms;
            s_repeat_ms[i]  = now_ms + KEY_REPEAT_START_MS;
            s_long_fired[i] = false;
        } else if (falling & bit) {
            if (!s_long_fired[i]) {
                ev->short_click |= bit;
            }
        } else if (s_stable & bit) {
            uint32_t held = now_ms - s_press_ms[i];
            if (!s_long_fired[i] && held >= KEY_LONG_PRESS_MS) {
                s_long_fired[i] = true;
                ev->long_press |= bit;
            }
            /* Auto-repeat only for 5-way U/D/L/R directional trims */
            if ((bit & (RC_BTN_TRIM_U | RC_BTN_TRIM_D | RC_BTN_TRIM_L | RC_BTN_TRIM_R)) != 0u) {
                if ((int32_t)(now_ms - s_repeat_ms[i]) >= 0) {
                    s_repeat_ms[i] = now_ms + KEY_REPEAT_PERIOD_MS;
                    ev->repeat_tick |= bit;
                }
            }
        }
    }
}

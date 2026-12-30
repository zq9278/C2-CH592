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
static uint16_t s_boot_buttons;
static uint8_t s_power_up_samples;

rc_wake_result_t rc_wake_sample(rc_wake_filter_t *filter, bool down) {
    ++filter->ticks;
    if (down) {
        filter->released = 0;
        if (++filter->pressed >= 120u) return RC_WAKE_ACCEPT;
    } else if (++filter->released >= 12u) {
        return RC_WAKE_CANCEL;
    }
    return filter->ticks >= 180u ? RC_WAKE_CANCEL : RC_WAKE_WAIT;
}

void rc_keys_init(void) {
    memset(s_press_ms, 0, sizeof(s_press_ms));
    memset(s_repeat_ms, 0, sizeof(s_repeat_ms));
    memset(s_long_fired, 0, sizeof(s_long_fired));
    s_power_up_samples = 0;
    s_prev_raw = hal_rc_read_buttons_raw();
    s_stable   = s_prev_raw;
    /* The hold that woke the radio must not shut it down again,
     * or change modes on release. Boot combinations also consume LED/OK. */
    s_boot_buttons = s_stable & (RC_BTN_KEY_PWR | RC_BTN_KEY_LED | RC_BTN_TRIM_OK);
    /* Lock ARM output if SW2 was left UP at power-on */
    s_arm_interlocked = (s_stable & RC_BTN_ARM) != 0u;
}

void rc_keys_update_50hz(uint32_t now_ms, uint16_t throttle_0_1000, rc_keys_event_t *ev) {
    uint16_t raw = hal_rc_read_buttons_raw();
    /* 2-sample (20..40 ms) unanimity debounce */
    uint16_t changed_stable = (uint16_t)((raw & s_prev_raw) | (s_stable & (raw | s_prev_raw)));
    /* SW4 alone needs a stable release. Do not delay the ARM-off edge. */
    if (raw & RC_BTN_KEY_PWR) {
        s_power_up_samples = 0;
    } else if ((s_stable & RC_BTN_KEY_PWR) && ++s_power_up_samples < 4u) {
        changed_stable |= RC_BTN_KEY_PWR;
    }
    s_prev_raw = raw;

    uint16_t rising  = (uint16_t)(changed_stable & ~s_stable);
    uint16_t falling = (uint16_t)(~changed_stable & s_stable);
    s_stable = changed_stable;

    ev->power_held_ms = 0;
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
        if (s_boot_buttons & bit) {
            if (!(s_stable & bit)) s_boot_buttons &= (uint16_t)~bit;
            continue;
        }
        if (rising & bit) {
            s_press_ms[i]   = now_ms;
            s_repeat_ms[i]  = now_ms + KEY_REPEAT_START_MS;
            s_long_fired[i] = false;
        } else if (falling & bit) {
            if (!s_long_fired[i] &&
                (bit != RC_BTN_KEY_PWR || now_ms - s_press_ms[i] < 500u)) {
                ev->short_click |= bit;
            }
        } else if (s_stable & bit) {
            uint32_t held = now_ms - s_press_ms[i];
            if (bit == RC_BTN_KEY_PWR) {
                ev->power_held_ms = (uint16_t)(held > 65535u ? 65535u : held);
                if (!(raw & bit)) continue; /* No shutdown on a release in progress */
            }
            if (!s_long_fired[i] && held >= (bit == RC_BTN_KEY_PWR ? 1200u : KEY_LONG_PRESS_MS)) {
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

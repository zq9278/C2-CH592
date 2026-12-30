#include "input/switch_key.h"
#include "board_rc_v2.h"
#include "hal_rc_periph.h"
#include <assert.h>

static uint16_t buttons;
uint16_t hal_rc_read_buttons_raw(void) { return buttons; }

int main(void) {
    rc_keys_event_t ev;
    buttons = RC_BTN_KEY_PWR | RC_BTN_KEY_LED | RC_BTN_TRIM_OK | RC_BTN_ARM;
    rc_keys_init();
    for (unsigned t = 820; t < 4000; t += 20) {
        rc_keys_update_50hz(t, 0, &ev);
        assert(ev.arm_interlocked && ev.stable_mask == buttons);
        assert(!(ev.long_press & (RC_BTN_KEY_PWR | RC_BTN_KEY_LED | RC_BTN_TRIM_OK)));
    }
    buttons = 0;
    for (unsigned t = 4000; t <= 4060; t += 20) {
        rc_keys_update_50hz(t, 0, &ev);
        assert(!(ev.short_click & (RC_BTN_KEY_PWR | RC_BTN_KEY_LED | RC_BTN_TRIM_OK)));
    }
    assert(!ev.arm_interlocked);
    buttons = RC_BTN_KEY_PWR;
    rc_keys_update_50hz(4100, 0, &ev);
    rc_keys_update_50hz(4120, 0, &ev);
    buttons = 0;
    for (unsigned t = 4140; t <= 4200; t += 20) rc_keys_update_50hz(t, 0, &ev);
    assert(ev.short_click == RC_BTN_KEY_PWR);
    for (unsigned t = 4300; t <= 5700; t += 20) {
        buttons = (t >= 4500 && t < 4560) ? 0 : RC_BTN_KEY_PWR;
        rc_keys_update_50hz(t, 0, &ev);
        assert(!ev.short_click);
        assert(ev.long_press == (t == 5520 ? RC_BTN_KEY_PWR : 0));
    }
    buttons = 0;
    for (unsigned t = 5720; t <= 5800; t += 20) {
        rc_keys_update_50hz(t, 0, &ev);
        assert(!ev.short_click && !ev.long_press);
    }
    rc_wake_filter_t wake = {0};
    for (unsigned t = 0; t < 128; t++) {
        bool pressed = t < 25 || t >= 33;
        assert(rc_wake_sample(&wake, pressed) == (t == 127 ? RC_WAKE_ACCEPT : RC_WAKE_WAIT));
    }
    wake = (rc_wake_filter_t){0};
    for (unsigned t = 0; t < 40; t++)
        assert(rc_wake_sample(&wake, t < 28) == (t == 39 ? RC_WAKE_CANCEL : RC_WAKE_WAIT));
    return 0;
}

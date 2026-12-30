#ifndef C2_RC_SWITCH_KEY_H
#define C2_RC_SWITCH_KEY_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t power_held_ms;  /* Excludes the press that woke the radio */
    uint16_t stable_mask;     /* Debounced active RC_BTN_* bitmask */
    uint16_t short_click;     /* One-shot event on release (SW4 under 500ms) */
    uint16_t long_press;      /* One-shot event at 1.2s for SW4, 1.5s otherwise */
    uint16_t repeat_tick;     /* Auto-repeat event for 5-way trim hold */
    bool     arm_interlocked; /* True until SW2=DOWN and Thr<5% verified at boot */
} rc_keys_event_t;

/* Five-ms samples before RF tasks start. Require 600ms of actual contact,
 * tolerate brief contact bounce and reject a short tap or a floating pin. */
typedef struct {
    uint16_t ticks, pressed, released;
} rc_wake_filter_t;
typedef enum { RC_WAKE_WAIT, RC_WAKE_ACCEPT, RC_WAKE_CANCEL } rc_wake_result_t;
rc_wake_result_t rc_wake_sample(rc_wake_filter_t *filter, bool down);

void rc_keys_init(void);
void rc_keys_update_50hz(uint32_t now_ms, uint16_t throttle_0_1000, rc_keys_event_t *ev);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_SWITCH_KEY_H */

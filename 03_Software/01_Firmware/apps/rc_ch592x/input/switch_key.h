#ifndef C2_RC_SWITCH_KEY_H
#define C2_RC_SWITCH_KEY_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t stable_mask;     /* Debounced active RC_BTN_* bitmask */
    uint16_t short_click;     /* One-shot event on release (<1.2s) */
    uint16_t long_press;      /* One-shot event when held >=1.5s */
    uint16_t repeat_tick;     /* Auto-repeat event for 5-way trim hold */
    bool     arm_interlocked; /* True until SW2=DOWN and Thr<5% verified at boot */
} rc_keys_event_t;

void rc_keys_init(void);
void rc_keys_update_50hz(uint32_t now_ms, uint16_t throttle_0_1000, rc_keys_event_t *ev);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_SWITCH_KEY_H */

#ifndef C2_RC_BUZZER_MELODY_H
#define C2_RC_BUZZER_MELODY_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BUZZ_NONE = 0,
    BUZZ_POWER_ON,
    BUZZ_POWER_OFF,
    BUZZ_ARM,
    BUZZ_DISARM,
    BUZZ_MODE_1,
    BUZZ_MODE_2,
    BUZZ_MODE_3,
    BUZZ_CLICK,
    BUZZ_TRIM_STEP,
    BUZZ_TRIM_CENTER,
    BUZZ_TRIM_LIMIT,
    BUZZ_BIND_OK,
    BUZZ_WARN_INTERLOCK,
    BUZZ_LOW_BAT_RC,
    BUZZ_LOW_BAT_FC,
    BUZZ_CRIT_BAT_FC,
    BUZZ_POWER_DENIED
} rc_melody_id_t;

void rc_buzzer_init(void);
void rc_buzzer_play(rc_melody_id_t id);
void rc_buzzer_update_50hz(uint32_t now_ms);
bool rc_buzzer_is_busy(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_BUZZER_MELODY_H */

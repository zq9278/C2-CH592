#ifndef C2_RC_LED_PATTERN_H
#define C2_RC_LED_PATTERN_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void rc_led_update_50hz(uint32_t now_ms,
                        bool linked,
                        bool bind_mode,
                        bool calib_mode,
                        bool low_bat_any,
                        c2_flight_mode_t mode,
                        bool headless);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_LED_PATTERN_H */

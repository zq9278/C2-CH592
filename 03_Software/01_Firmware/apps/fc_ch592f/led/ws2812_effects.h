#ifndef C2_WS2812_EFFECTS_H
#define C2_WS2812_EFFECTS_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

void ws2812_fx_init(uint8_t led_count);
void ws2812_fx_update(uint32_t now_ms,
                      c2_fc_state_t state,
                      uint8_t fault_mask,
                      c2_led_mode_t mode,
                      bool bind_mode,
                      uint16_t vbat_mv);

#ifdef __cplusplus
}
#endif

#endif /* C2_WS2812_EFFECTS_H */

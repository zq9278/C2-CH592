#ifndef C2_HAL_WS2812_FC_H
#define C2_HAL_WS2812_FC_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize TMR1 (PA10) PWM + DMA engine for WS2812B (D5 nose + J10 external strip) */
void hal_ws2812_init(uint8_t num_leds);

/* Set RGB color (0..255) for LED index (0 = onboard nose D5, 1..N = J10 strip) */
void hal_ws2812_set_rgb(uint8_t idx, uint8_t r, uint8_t g, uint8_t b);

/* Fill all configured LEDs with same RGB color */
void hal_ws2812_fill(uint8_t r, uint8_t g, uint8_t b);

/* Non-blocking DMA push to PA10 (returns false if previous DMA frame still active) */
bool hal_ws2812_show(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_HAL_WS2812_FC_H */

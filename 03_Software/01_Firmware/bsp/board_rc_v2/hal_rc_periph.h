#ifndef C2_HAL_RC_PERIPH_H
#define C2_HAL_RC_PERIPH_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize all Remote Controller V2.0 GPIOs, ADC, Buzzer PWM9, LEDs */
void hal_rc_init(void);

/* Enable/disable joystick 3.3V power bridge via Q2 (PB0 LOW=ON, Floating=OFF) */
void hal_rc_joystick_pwr(bool enable);

/* Read 4 joystick axes (0=Roll, 1=Pitch, 2=Yaw, 3=Thr) with 8x oversampling @ -12 dB PGA */
void hal_rc_adc_read_sticks(uint16_t out_raw[4]);

/* Read 1S 18650 battery voltage in mV (PA14 AIN4 @ -6 dB PGA, 100k/100k divider) */
uint16_t hal_rc_vbat_read_mv(void);

/* Read instantaneous bitmask of all active-LOW switches & buttons (RC_BTN_*) */
uint16_t hal_rc_read_buttons_raw(void);

/* Drive passive piezo buzzer BZ1 (PB7 PWM9): freq_hz=0 turns off, resonant peak ~4000 Hz */
void hal_rc_buzzer_tone(uint16_t freq_hz);

/* Red RF LED (D1, PB4, digital GPIO so it never collides with PWM9 buzzer) */
void hal_rc_led_rf(bool on);

/* Blue MD LED (D2, PA11, independent TMR2 PWM: brightness 0..1000) */
void hal_rc_led_md_pwm(uint16_t brightness_0_1000);

/* Cut joystick power, silence peripherals, arm PB12 falling-edge wake, enter ~22uA Shutdown */
void hal_rc_enter_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_HAL_RC_PERIPH_H */

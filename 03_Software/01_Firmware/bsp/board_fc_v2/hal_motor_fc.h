#ifndef C2_HAL_MOTOR_FC_H
#define C2_HAL_MOTOR_FC_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize all 4 brushed motor outputs (PWM7, PWM9, TMR0, TMR2) at 30 kHz, forced OFF */
void hal_motor_init(void);

/* Apply all four physical duties together so PWM7/9 can be edge-separated. */
void hal_motor_set_all(const uint16_t duty[4]);

/* Immediately cut all 4 MOSFET gates LOW (0% hard-off, zero runt pulses) */
void hal_motor_disarm_all(void);

/* Read back duty after clamping and edge separation for telemetry/WebSerial. */
uint16_t hal_motor_get_raw(uint8_t idx);

#ifdef __cplusplus
}
#endif

#endif /* C2_HAL_MOTOR_FC_H */

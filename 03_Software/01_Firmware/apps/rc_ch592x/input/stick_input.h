#ifndef C2_RC_STICK_INPUT_H
#define C2_RC_STICK_INPUT_H

#include "c2_types.h"
#include "protocol/rf_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t raw[4];      /* Filtered ADC raw counts [Roll, Pitch, Yaw, Thr] */
    int16_t  roll;        /* -1000 .. +1000 */
    int16_t  pitch;       /* -1000 .. +1000 */
    int16_t  yaw;         /* -1000 .. +1000 */
    uint16_t throttle;    /* 0 .. 1000 */
    bool     moved;       /* True when stick moved recently (resets auto-sleep timer) */
} rc_stick_state_t;

void rc_stick_init(void);
void rc_stick_update_200hz(rc_stick_state_t *out);

/* Built-in On-Board Stick Calibration Wizard (entered via TRIM_OK + PWR at boot) */
void rc_stick_cal_begin(void);
const c2_cal_pkt_t *rc_stick_cal_sample(bool arm_switch);
bool rc_stick_cal_finish_and_save(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_STICK_INPUT_H */

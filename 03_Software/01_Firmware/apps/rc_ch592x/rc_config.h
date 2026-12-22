#ifndef C2_RC_CONFIG_H
#define C2_RC_CONFIG_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RC_CFG_MAGIC       0x43325243u /* "C2RC" */
#define RC_CFG_SCHEMA_VER  0x0002u

typedef struct __attribute__((packed)) {
    /* RF Pairing */
    uint8_t  rf_bound;
    uint32_t rf_access_addr;
    uint16_t rf_fhss_seed;
    uint16_t rc_uid;

    /* Per-Channel Stick Calibration: [0]=Roll, [1]=Pitch, [2]=Yaw, [3]=Throttle */
    uint16_t stick_min[4];
    uint16_t stick_mid[4];
    uint16_t stick_max[4];
    uint8_t  stick_invert[4];

    /* Feel & Trim */
    uint16_t deadband;         /* Symmetric deadband in permille (default 30 = 3%) */
    uint8_t  expo_pct;         /* Expo curve 0..100% (default 30%) */
    int8_t   trim_roll_d10;    /* Roll trim in 0.1 deg (-120..+120) */
    int8_t   trim_pitch_d10;   /* Pitch trim in 0.1 deg (-120..+120) */
    uint8_t  default_mode;     /* c2_flight_mode_t */
    uint8_t  default_led_mode; /* c2_led_mode_t */
} rc_config_t;

extern rc_config_t g_rc_cfg;

void rc_config_set_defaults(rc_config_t *cfg);
bool rc_config_load(void);
bool rc_config_save(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_CONFIG_H */

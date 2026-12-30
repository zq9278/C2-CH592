#ifndef C2_FC_CONFIG_H
#define C2_FC_CONFIG_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define FC_CFG_MAGIC       0x43324643u /* "C2FC" */
#define FC_CFG_SCHEMA_VER  0x0003u

/* Stored at byte offset 27 in the packed v2 config. pid_step receives a
 * pointer to this record, so its type must also allow unaligned loads. */
typedef struct __attribute__((packed)) {
    float kp;
    float ki;
    float kd;
    float kff;
    float i_limit;
} fc_pid_gains_t;

#if !defined(__cplusplus)
_Static_assert(sizeof(fc_pid_gains_t) == 20 && _Alignof(fc_pid_gains_t) == 1,
               "PID gains must stay byte-aligned in v2 flash records");
#endif

typedef struct __attribute__((packed)) {
    /* RF Binding */
    uint8_t  rf_bound;
    uint32_t rf_access_addr;
    uint16_t rf_fhss_seed;
    uint8_t  rx_src;               /* c2_rx_src_t */

    /* Sensor & Airframe */
    uint8_t  imu_align;            /* c2_sensor_align_t (default CW270_FLIP for WS2812 nose) */
    int16_t  acc_trim_raw[3];      /* Level calibration accelerometer zero offset (LSB) */
    uint8_t  motor_map[4];         /* Logical [FL, RL, FR, RR] -> Physical [0..3] */
    uint8_t  yaw_props_out;        /* 0 = standard props-in, 1 = props-out */
    uint8_t  ws2812_count;         /* 1 (onboard D5 only) .. 8 (with J10 strip) */

    /* Filters (Hz) */
    uint16_t gyro_lpf_hz;          /* Biquad LPF on gyro (default 100 Hz) */
    uint16_t dterm_lpf_hz;         /* PT1 LPF on D-term (default 70 Hz) */
    uint16_t acc_lpf_hz;           /* PT1 LPF on accel (default 20 Hz) */

    /* Cascaded PID Gains */
    fc_pid_gains_t rate_roll;
    fc_pid_gains_t rate_pitch;
    fc_pid_gains_t rate_yaw;
    float    angle_kp;             /* Outer angle loop P (deg error -> deg/s setpoint) */
    float    max_angle_low_deg;    /* MODE_ANGLE_LOW max tilt (default 20 deg) */
    float    max_angle_high_deg;   /* MODE_ANGLE_HIGH max tilt (default 40 deg) */
    float    max_rate_acro_dps;    /* MODE_ACRO max roll/pitch rate (default 450 dps) */
    float    max_rate_yaw_dps;     /* Max yaw rate (default 240 dps) */

    /* 2S Brushed Motor & Battery */
    uint16_t motor_idle_duty;      /* Idle PWM when armed (0..2000, default 120 = 6%) */
    uint8_t  vbat_comp_en;         /* 1 = enable 2S VBAT sag thrust compensation */
    uint16_t vbat_nom_mv;          /* Nominal 2S voltage (default 7400 mV) */
    uint16_t vbat_warn_mv;         /* Stage-1 warning (default 7000 mV = 3.5V/S) */
    uint16_t vbat_crit_mv;         /* Stage-2 critical (default 6600 mV = 3.3V/S) */
    uint16_t vbat_scale_pm;        /* Fine voltage trim permille (default 1000) */
    /* Keep the entire v2 prefix byte-compatible for in-place upgrade. */
    uint8_t  fc_power;
    uint8_t  rc_power;
} fc_config_t;

extern fc_config_t g_fc_cfg;

void fc_config_set_defaults(fc_config_t *cfg);
bool fc_config_load(void);
bool fc_config_save(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_FC_CONFIG_H */

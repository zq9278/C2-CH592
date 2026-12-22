#ifndef C2_IMU_HAL_H
#define C2_IMU_HAL_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    IMU_TYPE_NONE     = 0,
    IMU_TYPE_BMI270   = 1,
    IMU_TYPE_QMI8658C = 2
} imu_type_t;

typedef struct {
    vec3_i16_t acc_raw;    /* Raw sensor frame LSB */
    vec3_i16_t gyro_raw;   /* Raw sensor frame LSB */
    vec3_f_t   acc_g;      /* Body FRD filtered accel in g */
    vec3_f_t   gyro_dps;   /* Body FRD filtered gyro in deg/s */
    uint32_t   timestamp_us;
} imu_data_t;

/* Low-level BMI270 SPI0 driver (primary) */
bool bmi270_probe_and_init(void);
bool bmi270_read_raw(vec3_i16_t *acc, vec3_i16_t *gyro);

/* High-level IMU manager (auto-init, gyro bias cal, level cal, axis align, Biquad/PT1 filtering) */
bool       imu_mgr_init(void);
void       imu_mgr_reconfig_filters(void);
bool       imu_mgr_update(uint32_t now_us, imu_data_t *out);
void       imu_mgr_start_gyro_cal(void);
void       imu_mgr_start_level_cal(void);
bool       imu_mgr_is_gyro_calibrated(void);
bool       imu_mgr_is_calibrating(void);
imu_type_t imu_mgr_get_type(void);
uint16_t   imu_mgr_get_odr_hz(void);
const imu_data_t *imu_mgr_get_latest(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_IMU_HAL_H */

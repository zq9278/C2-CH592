#include "imu/imu_hal.h"
#include "fc_config.h"
#include "hal_fc_periph.h"
#include "math/fp_math.h"
#include "math/filter.h"
#include <string.h>

/* BMI270 scale factors: +/-8g = 4096 LSB/g, +/-2000 dps = 16.384 LSB/dps */
#define IMU_ODR_HZ              800u
#define IMU_DT_S                (1.0f / 800.0f)
#define BMI270_ACC_LSB_PER_G    4096.0f
#define BMI270_GYRO_LSB_PER_DPS 16.384f
#define GYRO_CAL_SAMPLES        400u   /* 0.5 s @ 800 Hz */
#define LEVEL_CAL_SAMPLES       400u
#define GYRO_CAL_MAX_DEV_LSB    120    /* Reject motion > ~7 dps during gyro cal */

static imu_type_t      s_imu_type = IMU_TYPE_NONE;
static imu_data_t      s_latest;
/* Q12 sensor counts and Q28 coefficients. Keep products at 64 bits
 * through the transposed direct form II sums. */
#define COEFF_SCALE 268435456.0f
static int32_t b0, b1, b2, a1, a2, acc_k;
static int32_t z1[3], z2[3], acc_state[3];
static inline int32_t rounded_q28(int64_t v) {
    return (int32_t)((v + (1LL << 27)) >> 28);
}

/* Gyro zero-bias calibration state */
static bool    s_gyro_cal_done   = false;
static bool    s_gyro_cal_active = false;
static uint16_t s_gyro_cal_cnt   = 0;
static int32_t s_gyro_sum[3]     = {0, 0, 0};
static int16_t s_gyro_min[3]     = {0, 0, 0};
static int16_t s_gyro_max[3]     = {0, 0, 0};
static int32_t s_gyro_bias[3];

/* Level accel calibration state */
static bool     s_level_cal_active = false;
static uint16_t s_level_cal_cnt    = 0;
static int32_t  s_level_sum[3]     = {0, 0, 0};

void imu_mgr_reconfig_filters(void) {
    biquad_filter_t g;
    pt1_filter_t a;
    biquad_init_lpf(&g, (float)g_fc_cfg.gyro_lpf_hz, (float)IMU_ODR_HZ);
    pt1_init(&a, (float)g_fc_cfg.acc_lpf_hz, IMU_DT_S);
    b0 = (int32_t)(g.b0 * COEFF_SCALE);
    b1 = (int32_t)(g.b1 * COEFF_SCALE);
    b2 = (int32_t)(g.b2 * COEFF_SCALE);
    a1 = (int32_t)(g.a1 * COEFF_SCALE);
    a2 = (int32_t)(g.a2 * COEFF_SCALE);
    acc_k = (int32_t)(a.k * COEFF_SCALE);
    memset(z1, 0, sizeof(z1));
    memset(z2, 0, sizeof(z2));
    memset(acc_state, 0, sizeof(acc_state));
}

static float filtered_gyro(unsigned axis, int16_t raw) {
    int32_t in = raw * 4096 - s_gyro_bias[axis];
    int32_t out = rounded_q28((int64_t)b0 * in) + z1[axis];
    z1[axis] = rounded_q28((int64_t)b1 * in - (int64_t)a1 * out) + z2[axis];
    z2[axis] = rounded_q28((int64_t)b2 * in - (int64_t)a2 * out);
    return (float)out * (1.0f / (4096.0f * BMI270_GYRO_LSB_PER_DPS));
}

static float filtered_acc(unsigned axis, int16_t raw) {
    int32_t in = (raw - g_fc_cfg.acc_trim_raw[axis]) * 4096;
    acc_state[axis] += rounded_q28((int64_t)acc_k * (in - acc_state[axis]));
    return (float)acc_state[axis] * (1.0f / (4096.0f * BMI270_ACC_LSB_PER_G));
}

const char *imu_mgr_name(void) {
    switch (s_imu_type) {
    case IMU_TYPE_BMI220: return "BMI220";
    case IMU_TYPE_BMI260: return "BMI260";
    case IMU_TYPE_BMI270: return "BMI270";
    default: return "FAIL!";
    }
}

bool imu_mgr_init(void) {
    memset(&s_latest, 0, sizeof(s_latest));
    hal_fc_spi_init();

    s_imu_type = bmi2_probe_and_init();
    if (s_imu_type == IMU_TYPE_NONE) return false;

    imu_mgr_reconfig_filters();
    hal_fc_imu_drdy_enable();
    imu_mgr_start_gyro_cal();
    return true;
}

void imu_mgr_start_gyro_cal(void) {
    s_gyro_cal_done   = false;
    s_gyro_cal_active = true;
    s_gyro_cal_cnt    = 0;
    for (int i = 0; i < 3; i++) {
        s_gyro_sum[i] = 0;
        s_gyro_min[i] =  32767;
        s_gyro_max[i] = -32768;
    }
}

void imu_mgr_start_level_cal(void) {
    s_level_cal_active = true;
    s_level_cal_cnt    = 0;
    s_level_sum[0] = s_level_sum[1] = s_level_sum[2] = 0;
}

bool imu_mgr_update(uint32_t now_us, imu_data_t *out) {
    if (s_imu_type == IMU_TYPE_NONE || s_imu_type == IMU_TYPE_QMI8658C) return false;

    vec3_i16_t raw_acc, raw_gyro;
    if (!bmi270_read_raw(&raw_acc, &raw_gyro)) return false;

    s_latest.acc_raw      = raw_acc;
    s_latest.gyro_raw     = raw_gyro;
    s_latest.timestamp_us = now_us;

    /* Rotate raw sensor frame -> FRD body frame (+X=WS2812 Nose, +Y=Right, +Z=Down) */
    vec3_i16_t body_acc, body_gyro;
    c2_align_sensor_i16(&raw_acc,  &body_acc,  (c2_sensor_align_t)g_fc_cfg.imu_align);
    c2_align_sensor_i16(&raw_gyro, &body_gyro, (c2_sensor_align_t)g_fc_cfg.imu_align);

    /* Startup gyro bias calibration with motion rejection */
    if (s_gyro_cal_active) {
        int16_t g[3] = { body_gyro.x, body_gyro.y, body_gyro.z };
        bool moved = false;
        for (int i = 0; i < 3; i++) {
            s_gyro_sum[i] += g[i];
            if (g[i] < s_gyro_min[i]) s_gyro_min[i] = g[i];
            if (g[i] > s_gyro_max[i]) s_gyro_max[i] = g[i];
            if ((s_gyro_max[i] - s_gyro_min[i]) > GYRO_CAL_MAX_DEV_LSB) moved = true;
        }
        if (moved) {
            imu_mgr_start_gyro_cal();
        } else if (++s_gyro_cal_cnt >= GYRO_CAL_SAMPLES) {
            for (int i = 0; i < 3; i++) {
                s_gyro_bias[i] = (int32_t)((int64_t)s_gyro_sum[i] * 4096 / GYRO_CAL_SAMPLES);
            }
            s_gyro_cal_active = false;
            s_gyro_cal_done   = true;
        }
    }

    /* Level accel calibration (resting flat in FRD: ideal Acc = (0, 0, -1g) since +Z is Down) */
    if (s_level_cal_active) {
        s_level_sum[0] += body_acc.x;
        s_level_sum[1] += body_acc.y;
        s_level_sum[2] += (body_acc.z + (int32_t)BMI270_ACC_LSB_PER_G);
        if (++s_level_cal_cnt >= LEVEL_CAL_SAMPLES) {
            g_fc_cfg.acc_trim_raw[0] = (int16_t)(s_level_sum[0] / (int32_t)LEVEL_CAL_SAMPLES);
            g_fc_cfg.acc_trim_raw[1] = (int16_t)(s_level_sum[1] / (int32_t)LEVEL_CAL_SAMPLES);
            g_fc_cfg.acc_trim_raw[2] = (int16_t)(s_level_sum[2] / (int32_t)LEVEL_CAL_SAMPLES);
            s_level_cal_active = false;
            fc_config_save();
        }
    }

    s_latest.gyro_dps.x = filtered_gyro(0, body_gyro.x);
    s_latest.gyro_dps.y = filtered_gyro(1, body_gyro.y);
    s_latest.gyro_dps.z = filtered_gyro(2, body_gyro.z);
    s_latest.acc_g.x = filtered_acc(0, body_acc.x);
    s_latest.acc_g.y = filtered_acc(1, body_acc.y);
    s_latest.acc_g.z = filtered_acc(2, body_acc.z);

    if (out) *out = s_latest;
    return true;
}

bool imu_mgr_is_gyro_calibrated(void) { return s_gyro_cal_done; }
bool imu_mgr_is_calibrating(void)     { return s_gyro_cal_active || s_level_cal_active; }
imu_type_t imu_mgr_get_type(void)     { return s_imu_type; }
uint16_t   imu_mgr_get_odr_hz(void)   { return IMU_ODR_HZ; }
const imu_data_t *imu_mgr_get_latest(void) { return &s_latest; }

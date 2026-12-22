#ifndef C2_TYPES_H
#define C2_TYPES_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Compile-time assertion helper */
#define C2_STATIC_ASSERT(cond, msg) _Static_assert((cond), msg)

/* Array length */
#define C2_ARRAY_LEN(arr) (sizeof(arr) / sizeof((arr)[0]))

/* Unused parameter silencer */
#define C2_UNUSED(x) ((void)(x))

/* Min/Max/Clamp helpers */
#define C2_MIN(a, b) (((a) < (b)) ? (a) : (b))
#define C2_MAX(a, b) (((a) > (b)) ? (a) : (b))
#define C2_ABS(x)    (((x) < 0) ? -(x) : (x))
#define C2_CLAMP(x, lo, hi) (((x) < (lo)) ? (lo) : (((x) > (hi)) ? (hi) : (x)))

/* Standard 3-axis vector types */
typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} vec3_i16_t;

typedef struct {
    int32_t x;
    int32_t y;
    int32_t z;
} vec3_i32_t;

typedef struct {
    float x;
    float y;
    float z;
} vec3_f_t;

/* Flight modes shared between RC & FC */
typedef enum {
    C2_MODE_ANGLE_LOW  = 0,  /* Beginner self-level: max 20 deg */
    C2_MODE_ANGLE_HIGH = 1,  /* Sport self-level: max 40 deg */
    C2_MODE_ACRO       = 2,  /* Pure rate mode */
    C2_MODE_COUNT      = 3
} c2_flight_mode_t;

/* FC high-level safety state */
typedef enum {
    C2_FC_STATE_INIT       = 0,
    C2_FC_STATE_CALIB      = 1,
    C2_FC_STATE_DISARMED   = 2,
    C2_FC_STATE_ARMED      = 3,
    C2_FC_STATE_FAILSAFE   = 4,
    C2_FC_STATE_CRASH_LOCK = 5,
    C2_FC_STATE_FAULT      = 6
} c2_fc_state_t;

/* FC fault / arming-deny bitmask (sent in telemetry ACK) */
#define C2_FAULT_IMU_FAIL      (1u << 0)
#define C2_FAULT_VBAT_LOW      (1u << 1)
#define C2_FAULT_VBAT_CRIT     (1u << 2)
#define C2_FAULT_TILT_HIGH     (1u << 3)
#define C2_FAULT_THR_NOT_ZERO  (1u << 4)
#define C2_FAULT_CRASH_FLIP    (1u << 5)
#define C2_FAULT_NO_RX         (1u << 6)
#define C2_FAULT_GYRO_UNCAL    (1u << 7)

/* RGB LED visual modes synced from RC SW5 */
typedef enum {
    C2_LED_MODE_STATUS  = 0,  /* Flight state / battery indicator */
    C2_LED_MODE_RAINBOW = 1,  /* Smooth rainbow cycle */
    C2_LED_MODE_BREATHE = 2,  /* Cyan/blue breathing */
    C2_LED_MODE_VBAT    = 3,  /* Green -> Yellow -> Red by 2S VBAT */
    C2_LED_MODE_OFF     = 4,  /* Stealth (still flashes on faults) */
    C2_LED_MODE_COUNT   = 5
} c2_led_mode_t;

/* IMU axis orientation enum (FRD body frame: +X=WS2812 Nose, +Y=Right, +Z=Down) */
typedef enum {
    C2_ALIGN_CW0        = 0,
    C2_ALIGN_CW90       = 1,
    C2_ALIGN_CW180      = 2,
    C2_ALIGN_CW270      = 3,
    C2_ALIGN_CW0_FLIP   = 4,
    C2_ALIGN_CW90_FLIP  = 5,
    C2_ALIGN_CW180_FLIP = 6,
    C2_ALIGN_CW270_FLIP = 7
} c2_sensor_align_t;

/* Receiver source selection */
typedef enum {
    C2_RX_SRC_AUTO   = 0,  /* Hardware PB10 RX_SEL strap */
    C2_RX_SRC_RF_PHY = 1,  /* Built-in CH592 2.4GHz FHSS */
    C2_RX_SRC_CRSF   = 2   /* External ELRS on UART1 (420kbps) */
} c2_rx_src_t;

#ifdef __cplusplus
}
#endif

#endif /* C2_TYPES_H */

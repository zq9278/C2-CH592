#include "math/fp_math.h"
#include <string.h>

/* 91-entry quarter-wave sine LUT in Q16 (0..90 deg, 1 deg step) */
static const uint16_t s_sin_lut_q15[91] = {
        0,   572,  1144,  1715,  2286,  2856,  3425,  3993,  4560,  5126,
     5690,  6252,  6813,  7371,  7927,  8481,  9032,  9580, 10126, 10668,
    11207, 11743, 12275, 12803, 13328, 13848, 14365, 14876, 15384, 15886,
    16384, 16877, 17364, 17847, 18324, 18795, 19261, 19720, 20174, 20622,
    21063, 21498, 21926, 22348, 22763, 23170, 23571, 23965, 24351, 24730,
    25102, 25466, 25822, 26170, 26510, 26842, 27166, 27482, 27789, 28088,
    28378, 28660, 28932, 29197, 29452, 29698, 29935, 30163, 30382, 30592,
    30792, 30983, 31164, 31336, 31499, 31651, 31795, 31928, 32052, 32166,
    32270, 32365, 32449, 32524, 32588, 32643, 32688, 32723, 32748, 32763,
    32768
};

q16_t c2_sin_q16(int32_t deg10) {
    deg10 %= 3600;
    if (deg10 < 0) deg10 += 3600;

    int sign = 1;
    if (deg10 >= 1800) {
        deg10 -= 1800;
        sign = -1;
    }
    if (deg10 > 900) {
        deg10 = 1800 - deg10;
    }

    int32_t idx  = deg10 / 10;
    int32_t frac = deg10 % 10;
    int32_t v0   = (int32_t)s_sin_lut_q15[idx];
    int32_t v1   = (idx < 90) ? (int32_t)s_sin_lut_q15[idx + 1] : v0;
    /* Linear interpolate and shift Q15 -> Q16 */
    int32_t val_q16 = ((v0 * (10 - frac) + v1 * frac) * 2) / 10;
    return sign * val_q16;
}

q16_t c2_cos_q16(int32_t deg10) {
    return c2_sin_q16(deg10 + 900);
}

float c2_fast_inv_sqrt(float x) {
    if (x <= 1e-12f) return 0.0f;
    float halfx = 0.5f * x;
    uint32_t i;
    memcpy(&i, &x, sizeof(i));
    i = 0x5f3759dfu - (i >> 1);
    float y;
    memcpy(&y, &i, sizeof(y));
    y = y * (1.5f - (halfx * y * y));
    y = y * (1.5f - (halfx * y * y));
    return y;
}

float c2_fast_atan2f(float y, float x) {
    if (x == 0.0f) {
        if (y > 0.0f) return  1.5707963f;
        if (y < 0.0f) return -1.5707963f;
        return 0.0f;
    }
    float abs_y = (y < 0.0f) ? -y : y;
    float abs_x = (x < 0.0f) ? -x : x;
    float a = C2_MIN(abs_x, abs_y) / C2_MAX(abs_x, abs_y);
    float s = a * a;
    float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (abs_y > abs_x) r = 1.5707963f - r;
    if (x < 0.0f)      r = 3.14159265f - r;
    if (y < 0.0f)      r = -r;
    return r;
}

float c2_fast_asinf(float x) {
    x = c2_clampf(x, -1.0f, 1.0f);
    float d = 1.0f - x * x;
    if (d <= 1e-9f) return (x >= 0.0f) ? 1.5707963f : -1.5707963f;
    float inv_sqrt_d = c2_fast_inv_sqrt(d);
    return c2_fast_atan2f(x * inv_sqrt_d, 1.0f);
}

int32_t c2_map_i32(int32_t x, int32_t in_min, int32_t in_max, int32_t out_min, int32_t out_max) {
    if (in_max == in_min) return out_min;
    int32_t num = (x - in_min) * (out_max - out_min);
    int32_t res = out_min + num / (in_max - in_min);
    if (out_min < out_max) {
        return C2_CLAMP(res, out_min, out_max);
    } else {
        return C2_CLAMP(res, out_max, out_min);
    }
}

int16_t c2_apply_deadband_i16(int16_t val, int16_t deadband) {
    if (deadband <= 0) return val;
    if (val > deadband)  return (int16_t)(((int32_t)(val - deadband) * 1000) / (1000 - deadband));
    if (val < -deadband) return (int16_t)(((int32_t)(val + deadband) * 1000) / (1000 - deadband));
    return 0;
}

int16_t c2_apply_expo_i16(int16_t val, uint8_t expo_pct) {
    val = (int16_t)C2_CLAMP(val, -1000, 1000);
    if (expo_pct == 0) return val;
    if (expo_pct > 100) expo_pct = 100;
    /* y = (1 - e)*x + e*x^3, normalized to +/-1000 using pure 64-bit integer math */
    int64_t x  = val;
    int64_t x3 = (x * x * x) / 1000000LL;
    int64_t y  = ((100 - expo_pct) * x + expo_pct * x3) / 100;
    return (int16_t)C2_CLAMP(y, -1000, 1000);
}

void c2_align_sensor_i16(const vec3_i16_t *in, vec3_i16_t *out, c2_sensor_align_t align) {
    int16_t x = in->x;
    int16_t y = in->y;
    int16_t z = in->z;
    switch (align) {
        case C2_ALIGN_CW0:        out->x =  x; out->y =  y; out->z =  z; break;
        case C2_ALIGN_CW90:       out->x =  y; out->y = -x; out->z =  z; break;
        case C2_ALIGN_CW180:      out->x = -x; out->y = -y; out->z =  z; break;
        case C2_ALIGN_CW270:      out->x = -y; out->y =  x; out->z =  z; break;
        case C2_ALIGN_CW0_FLIP:   out->x = -x; out->y =  y; out->z = -z; break;
        case C2_ALIGN_CW90_FLIP:  out->x =  y; out->y =  x; out->z = -z; break;
        case C2_ALIGN_CW180_FLIP: out->x =  x; out->y = -y; out->z = -z; break;
        case C2_ALIGN_CW270_FLIP: out->x = -y; out->y = -x; out->z = -z; break;
        default:                  out->x =  x; out->y =  y; out->z =  z; break;
    }
}

uint16_t c2_crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
        }
    }
    return crc;
}

uint32_t c2_crc32(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

uint8_t c2_crc8_dvb_s2(const uint8_t *data, size_t len) {
    uint8_t crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80u) ? (uint8_t)((crc << 1) ^ 0xD5u) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

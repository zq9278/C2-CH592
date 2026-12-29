#include "math/filter.h"
#include "math/fp_math.h"
#include "CH59x_common.h"
#include <math.h>

void pt1_init(pt1_filter_t *f, float cutoff_hz, float dt_s) {
    f->state = 0.0f;
    if (cutoff_hz <= 0.0f || dt_s <= 0.0f) {
        f->k = 1.0f;
        return;
    }
    float rc = 1.0f / (2.0f * C2_PI_F * cutoff_hz);
    f->k = dt_s / (rc + dt_s);
}

void pt1_reset(pt1_filter_t *f, float value) {
    f->state = value;
}

__HIGH_CODE
float pt1_apply(pt1_filter_t *f, float input) {
    f->state += f->k * (input - f->state);
    return f->state;
}

void biquad_init_lpf(biquad_filter_t *f, float cutoff_hz, float sample_hz) {
    f->z1 = 0.0f;
    f->z2 = 0.0f;
    if (cutoff_hz <= 0.0f || sample_hz <= 0.0f || cutoff_hz >= sample_hz * 0.45f) {
        f->b0 = 1.0f; f->b1 = 0.0f; f->b2 = 0.0f;
        f->a1 = 0.0f; f->a2 = 0.0f;
        return;
    }
    const float omega = 2.0f * C2_PI_F * cutoff_hz / sample_hz;
    const float sn    = sinf(omega);
    const float cs    = cosf(omega);
    const float alpha = sn / 1.41421356f; /* Q = 1/sqrt(2) Butterworth */
    const float a0    = 1.0f + alpha;

    f->b0 = ((1.0f - cs) * 0.5f) / a0;
    f->b1 = (1.0f - cs) / a0;
    f->b2 = f->b0;
    f->a1 = (-2.0f * cs) / a0;
    f->a2 = (1.0f - alpha) / a0;
}

void biquad_reset(biquad_filter_t *f, float value) {
    f->z1 = value * (1.0f - f->b0);
    f->z2 = value * (f->b2 - f->a2);
}

__HIGH_CODE
float biquad_apply(biquad_filter_t *f, float input) {
    float out = f->b0 * input + f->z1;
    f->z1 = f->b1 * input - f->a1 * out + f->z2;
    f->z2 = f->b2 * input - f->a2 * out;
    return out;
}

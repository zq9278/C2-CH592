#ifndef C2_FILTER_H
#define C2_FILTER_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* First-order PT1 low-pass filter */
typedef struct {
    float state;
    float k;
} pt1_filter_t;

void  pt1_init(pt1_filter_t *f, float cutoff_hz, float dt_s);
void  pt1_reset(pt1_filter_t *f, float value);
float pt1_apply(pt1_filter_t *f, float input);

/* Second-order Direct Form II Transposed Biquad LPF (Butterworth Q=0.7071) */
typedef struct {
    float b0, b1, b2;
    float a1, a2;
    float z1, z2;
} biquad_filter_t;

void  biquad_init_lpf(biquad_filter_t *f, float cutoff_hz, float sample_hz);
void  biquad_reset(biquad_filter_t *f, float value);
float biquad_apply(biquad_filter_t *f, float input);

#ifdef __cplusplus
}
#endif

#endif /* C2_FILTER_H */

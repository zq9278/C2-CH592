#include "ahrs/mahony_ahrs.h"
#include "math/fp_math.h"

/* Q28 keeps sub-microdegree steps without software floating point in the
 * quaternion update. Inputs: +/-2000 dps, dt 0.5..5 ms, kp=1.5, ki=0.05. */
#define ONE (1L << 28)
static inline int32_t mul(int32_t x, int32_t y) {
    return (int32_t)(((int64_t)x * y + ONE/2) >> 28);
}

static uint32_t isqrt32(uint32_t n) {
    uint32_t r = 0;
    for (uint32_t b = 1u << 30; b; b >>= 2) {
        if (n >= r + b) {
            n -= r + b;
            r = (r >> 1) + b;
        } else r >>= 1;
    }
    return r;
}

/* Vectoring CORDIC. Inputs are direction cosines, angles in Q16 degrees. */
static float angle(int32_t y, int32_t x) {
    static const int32_t table[] = {
        2949120,1740967,919879,466945,234379,117304,58666,29335,
        14668,7334,3667,1833,917,458,229,115,57,29,14,7
    };
    int32_t z = 0;
    if (x < 0) {
        z = y < 0 ? -(180 << 16) : (180 << 16);
        x = -x;
        y = -y;
    }
    for (unsigned i = 0; i < C2_ARRAY_LEN(table) && y; i++) {
        int32_t dx = y >> i, dy = x >> i;
        if (y > 0) { x += dx; y -= dy; z += table[i]; }
        else       { x -= dx; y += dy; z -= table[i]; }
    }
    return (float)z * (1.0f / 65536.0f);
}

void mahony_init(mahony_ahrs_t *a, float kp, float ki) {
    *a = (mahony_ahrs_t){.q0 = ONE, .kp = (int32_t)(kp * ONE), .ki = (int32_t)(ki * ONE)};
}

static inline int32_t feedback(int32_t err, int32_t *bias, int32_t kp, int32_t ki_dt) {
    int32_t b = *bias + mul(ki_dt, err);
    *bias = b > ONE/4 ? ONE/4 : (b < -ONE/4 ? -ONE/4 : b);
    return mul(kp, err) + *bias;
}

void mahony_update(mahony_ahrs_t *a, const vec3_f_t *gyro, const vec3_f_t *acc, float dt_s) {
    int32_t w=a->q0, x=a->q1, y=a->q2, z=a->q3;
    const float scale = dt_s * (0.5f * C2_DEG_TO_RAD_F * ONE);
    int32_t gx = (int32_t)(gyro->x * scale);
    int32_t gy = (int32_t)(gyro->y * scale);
    int32_t gz = (int32_t)(gyro->z * scale);
    /* Use Q14 for the initial norm. Reject large shocks before squaring. */
    int32_t ax = (int32_t)(acc->x * 16384.0f);
    int32_t ay = (int32_t)(acc->y * 16384.0f);
    int32_t az = (int32_t)(acc->z * 16384.0f);
    if (ax > -24576 && ax < 24576 && ay > -24576 && ay < 24576 &&
        az > -24576 && az < 24576) {
        int32_t n = ax*ax + ay*ay + az*az;
        if (n > 96636764 && n < 603979776) {
            int32_t gain = ONE / isqrt32(n);
            ax *= gain; ay *= gain; az *= gain;
            int32_t vx = 2*(mul(w,y) - mul(x,z));
            int32_t vy = -2*(mul(w,x) + mul(y,z));
            int32_t vz = 2*(mul(x,x) + mul(y,y)) - ONE;
            int32_t dt = (int32_t)(dt_s * ONE);
            int32_t ki_dt = mul(a->ki,dt);
            gx += mul(dt/2, feedback(mul(ay,vz)-mul(az,vy), &a->ex_int, a->kp, ki_dt));
            gy += mul(dt/2, feedback(mul(az,vx)-mul(ax,vz), &a->ey_int, a->kp, ki_dt));
            gz += mul(dt/2, feedback(mul(ax,vy)-mul(ay,vx), &a->ez_int, a->kp, ki_dt));
        }
    }
    int32_t u = w - mul(x,gx) - mul(y,gy) - mul(z,gz);
    int32_t i = x + mul(w,gx) + mul(y,gz) - mul(z,gy);
    int32_t j = y + mul(w,gy) - mul(x,gz) + mul(z,gx);
    int32_t k = z + mul(w,gz) + mul(x,gy) - mul(y,gx);
    /* Two inverse-square-root Newton steps starting at 1 for near-unit q. */
    int32_t n = mul(u,u) + mul(i,i) + mul(j,j) + mul(k,k);
    int32_t inv = (3*ONE - n)/2;
    inv = mul(inv, (3*ONE - mul(n,mul(inv,inv)))/2);
    a->q0 = w = mul(u,inv);
    a->q1 = x = mul(i,inv);
    a->q2 = y = mul(j,inv);
    a->q3 = z = mul(k,inv);

    int32_t yy = mul(y,y);
    a->roll_deg = angle(2*(mul(w,x)+mul(y,z)), ONE-2*(mul(x,x)+yy));
    int32_t sinp = 2*(mul(w,y)-mul(z,x));
    int32_t cos2 = ONE - mul(sinp,sinp);
    int32_t cosp = cos2 > 0 ? (int32_t)isqrt32(cos2) << 14 : 0;
    a->pitch_deg = angle(sinp,cosp);
    a->yaw_deg = angle(2*(mul(w,z)+mul(x,y)), ONE-2*(yy+mul(z,z)));
}
void mahony_lock_headless_ref(mahony_ahrs_t *a) {
    a->headless_ref_yaw_deg = a->yaw_deg;
}

float mahony_get_headless_delta_deg(const mahony_ahrs_t *a) {
    float d = a->yaw_deg - a->headless_ref_yaw_deg;
    while (d >  180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

#include "hal_motor_fc.h"
#include "board_fc_v2.h"

static uint16_t s_motor_duty[4] = {0, 0, 0, 0};

void hal_motor_init(void) {
    /* Force all 4 MOSFET gate pins LOW before enabling any timer/PWM peripheral */
    GPIOB_ResetBits(FC_PIN_M1_PWM | FC_PIN_M2_PWM);
    GPIOB_ModeCfg(FC_PIN_M1_PWM | FC_PIN_M2_PWM, GPIO_ModeOut_PP_5mA);

    GPIOA_ResetBits(FC_PIN_M3_PWM | FC_PIN_M4_PWM);
    GPIOA_ModeCfg(FC_PIN_M3_PWM | FC_PIN_M4_PWM, GPIO_ModeOut_PP_5mA);

    /* Ensure TMR0 (PA9) and TMR2 (PA11) stay on default pins (not remapped) */
    GPIOPinRemap(DISABLE, RB_PIN_TMR0);
    GPIOPinRemap(DISABLE, RB_PIN_TMR2);

    /* 1. Configure PWMX (16-bit) for M1 (PB4 = PWM7) and M2 (PB7 = PWM9) @ 30 kHz */
    PWMX_CLKCfg(1);
    PWMX_16bit_CycleCfg(FC_MOTOR_PWM_PERIOD);
    PWMX_16bit_ACTOUT(CH_PWM7, 0, High_Level, DISABLE);
    PWMX_16bit_ACTOUT(CH_PWM9, 0, High_Level, DISABLE);

    /* 2. Configure TMR0 PWM for M3 (PA9) @ 30 kHz */
    TMR0_PWMDisable();
    TMR0_Disable();
    TMR0_PWMCycleCfg(FC_MOTOR_PWM_PERIOD);
    TMR0_PWMInit(High_Level, PWM_Times_1);
    TMR0_PWMActDataWidth(0);

    /* 3. Configure TMR2 PWM for M4 (PA11) @ 30 kHz */
    TMR2_PWMDisable();
    TMR2_Disable();
    TMR2_PWMCycleCfg(FC_MOTOR_PWM_PERIOD);
    TMR2_PWMInit(High_Level, PWM_Times_1);
    TMR2_PWMActDataWidth(0);

    hal_motor_disarm_all();
}

/* TMR0 and TMR2 have separate, read-only counters. On a stopped ->
 * running transition only, start the second timer near the opposite
 * phase. Account for the stopped counter's retained value. Never wait
 * on a disabled reference, and bound polling even if a timer stalls. */
static void stagger_start(volatile uint32_t *running, uint32_t stopped) {
    const uint32_t period = FC_MOTOR_PWM_PERIOD;
    const uint32_t start = *running;
    for (unsigned n=0; n<160; ++n) {
        uint32_t now = *running;
        uint32_t phase = now + period - stopped;
        if (phase >= period) phase -= period;
        if (phase >= period/2 - 80 && phase <= period/2 + 40) break;
        if (now == start && n > 8u) break;
    }
}

static void motor_write(uint8_t idx, uint16_t duty) {
    if (idx >= 4u) return;
    if (duty > FC_MOTOR_PWM_PERIOD) duty = FC_MOTOR_PWM_PERIOD;
    bool starting = !s_motor_duty[idx] && duty;
    s_motor_duty[idx] = duty;

    switch (idx) {
        case FC_MOTOR_IDX_M1_FL:
            if (duty == 0u) {
                PWMX_16bit_ACTOUT(CH_PWM7, 0, High_Level, DISABLE);
                GPIOB_ResetBits(FC_PIN_M1_PWM);
            } else {
                PWMX_16bit_ACTOUT(CH_PWM7, duty, High_Level, ENABLE);
            }
            break;

        case FC_MOTOR_IDX_M2_RL:
            if (duty == 0u) {
                PWMX_16bit_ACTOUT(CH_PWM9, 0, High_Level, DISABLE);
                GPIOB_ResetBits(FC_PIN_M2_PWM);
            } else {
                PWMX_16bit_ACTOUT(CH_PWM9, duty, High_Level, ENABLE);
            }
            break;

        case FC_MOTOR_IDX_M3_FR:
            if (duty == 0u) {
                TMR0_PWMDisable();
                TMR0_Disable();
                GPIOA_ResetBits(FC_PIN_M3_PWM);
            } else {
                if (starting && s_motor_duty[FC_MOTOR_IDX_M4_RR])
                    stagger_start(&R32_TMR2_COUNT, R32_TMR0_COUNT);
                TMR0_PWMActDataWidth(duty);
                TMR0_PWMEnable();
                TMR0_Enable();
            }
            break;

        case FC_MOTOR_IDX_M4_RR:
            if (duty == 0u) {
                TMR2_PWMDisable();
                TMR2_Disable();
                GPIOA_ResetBits(FC_PIN_M4_PWM);
            } else {
                if (starting && s_motor_duty[FC_MOTOR_IDX_M3_FR])
                    stagger_start(&R32_TMR0_COUNT, R32_TMR2_COUNT);
                TMR2_PWMActDataWidth(duty);
                TMR2_PWMEnable();
                TMR2_Enable();
            }
            break;

        default:
            break;
    }
}

void hal_motor_set_all(const uint16_t duty[4]) {
    uint16_t m1 = C2_MIN(duty[FC_MOTOR_IDX_M1_FL], FC_MOTOR_PWM_PERIOD);
    uint16_t m2 = C2_MIN(duty[FC_MOTOR_IDX_M2_RL], FC_MOTOR_PWM_PERIOD);
    /* PWM7 and PWM9 share a counter. On this board simultaneous falling
     * edges suppress RF reception even without motors. Keep a four-tick
     * guard (67 ns @ 60 MHz), never increasing either requested width. */
    if (m1 && m2) {
        if (m1 >= m2 && m1 - m2 < 4) {
            m2 = m1 > 4 ? m1 - 4 : 0;
        } else if (m2 > m1 && m2 - m1 < 4) {
            m1 = m2 > 4 ? m2 - 4 : 0;
        }
    }
    motor_write(FC_MOTOR_IDX_M1_FL, m1);
    motor_write(FC_MOTOR_IDX_M2_RL, m2);
    motor_write(FC_MOTOR_IDX_M3_FR, duty[FC_MOTOR_IDX_M3_FR]);
    motor_write(FC_MOTOR_IDX_M4_RR, duty[FC_MOTOR_IDX_M4_RR]);
}

void hal_motor_disarm_all(void) {
    for (uint8_t i = 0; i < 4u; i++) {
        motor_write(i, 0u);
    }
}

uint16_t hal_motor_get_raw(uint8_t idx) {
    return (idx < 4u) ? s_motor_duty[idx] : 0u;
}

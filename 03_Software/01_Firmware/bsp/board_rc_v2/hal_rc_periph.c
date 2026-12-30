#include "hal_rc_periph.h"
#include "board_rc_v2.h"
#include "ch592_core.h"

static int16_t s_adc_rough_offset = 0;

/* PWMX clock = 60 MHz / 4 = 15 MHz -> 16-bit period covers 230 Hz .. 20 kHz cleanly */
#define RC_BUZZ_PWM_DIV      4u
#define RC_BUZZ_CLK_HZ       (FREQ_SYS / RC_BUZZ_PWM_DIV)

/* TMR2 independent PWM for Blue MD LED (PA11): 60 kHz, Period = 1000 */
#define RC_LED_MD_PWM_PERIOD 1000u

void hal_rc_init(void) {
    /* 1. Joystick power switch OFF initially (floating -> pulled high by R16 100k) */
    hal_rc_joystick_pwr(false);

    /* 2. Analog pins: floating input (no pull-up/down leakage) */
    GPIOA_ModeCfg(RC_PIN_ADC_ROLL | RC_PIN_ADC_PITCH | RC_PIN_ADC_YAW |
                  RC_PIN_ADC_THR  | RC_PIN_ADC_BAT, GPIO_ModeIN_Floating);

    /* 3. All switches & pushbuttons: input with internal pull-up (active LOW) */
    GPIOA_ModeCfg(RC_PIN_TRIM_U | RC_PIN_TRIM_D | RC_PIN_TRIM_L |
                  RC_PIN_TRIM_R | RC_PIN_SW_HEADLESS, GPIO_ModeIN_PU);
    GPIOB_ModeCfg(RC_PIN_SW_ARM | RC_PIN_KEY_PWR | RC_PIN_KEY_LED |
                  RC_PIN_TRIM_OK, GPIO_ModeIN_PU);

    /* 4. Status LEDs (Active LOW -> set HIGH = OFF) */
    GPIOB_SetBits(RC_PIN_LED_RED_RF);
    GPIOB_ModeCfg(RC_PIN_LED_RED_RF, GPIO_ModeOut_PP_5mA);

    GPIOPinRemap(DISABLE, RB_PIN_TMR2);
    GPIOA_SetBits(RC_PIN_LED_BLUE_MD);
    GPIOA_ModeCfg(RC_PIN_LED_BLUE_MD, GPIO_ModeOut_PP_5mA);
    TMR2_PWMDisable();
    TMR2_Disable();
    TMR2_PWMCycleCfg(RC_LED_MD_PWM_PERIOD);
    /* Active LOW LED -> Low_Level polarity makes duty=1000 full brightness */
    TMR2_PWMInit(Low_Level, PWM_Times_1);
    TMR2_PWMActDataWidth(0);

    /* 5. Buzzer MOSFET gate PB7 (PWM9) -> LOW = OFF */
    GPIOB_ResetBits(RC_PIN_BUZZ_PWM);
    GPIOB_ModeCfg(RC_PIN_BUZZ_PWM, GPIO_ModeOut_PP_5mA);
    PWMX_CLKCfg(RC_BUZZ_PWM_DIV);
    PWMX_16bit_ACTOUT(CH_PWM9, 0, High_Level, DISABLE);

    /* 6. Calibrate ADC rough offset once */
    ADC_ExtSingleChSampInit(SampleFreq_3_2, ADC_PGA_1_2);
    s_adc_rough_offset = ADC_DataCalib_Rough();
}

void hal_rc_joystick_pwr(bool enable) {
    if (enable) {
        GPIOB_ResetBits(RC_PIN_nJS_PWR_CTRL);
        GPIOB_ModeCfg(RC_PIN_nJS_PWR_CTRL, GPIO_ModeOut_PP_5mA);
    } else {
        /* Floating lets R16 (100k to +3V3) pull AO3401A gate cleanly to +3V3 */
        GPIOB_ModeCfg(RC_PIN_nJS_PWR_CTRL, GPIO_ModeIN_Floating);
    }
}

static uint16_t adc_sample_avg8(ADC_SingleChannelTypeDef ch) {
    ADC_ChannelCfg(ch);
    /* Discard 1st sample after channel switch */
    (void)ADC_ExcutSingleConver();
    int32_t sum = 0;
    for (int i = 0; i < 8; i++) {
        int32_t v = (int32_t)ADC_ExcutSingleConver() + (int32_t)s_adc_rough_offset;
        if (v < 0) v = 0;
        sum += v;
    }
    return (uint16_t)(sum >> 3);
}

void hal_rc_adc_read_sticks(uint16_t out_raw[4]) {
    /* Full 0..3.3V stick sweep requires -12 dB (ADC_PGA_1_4) to avoid top-end clipping */
    ADC_ExtSingleChSampInit(SampleFreq_3_2, ADC_PGA_1_4);
    out_raw[0] = adc_sample_avg8(RC_ADC_CH_ROLL);
    out_raw[1] = adc_sample_avg8(RC_ADC_CH_PITCH);
    out_raw[2] = adc_sample_avg8(RC_ADC_CH_YAW);
    out_raw[3] = adc_sample_avg8(RC_ADC_CH_THR);
}

uint16_t hal_rc_vbat_read_mv(void) {
    /* 1S 18650 via 100k/100k -> 1.50..2.10V sits right inside -6 dB linear sweet spot */
    ADC_ExtSingleChSampInit(SampleFreq_3_2, ADC_PGA_1_2);
    int32_t adc_avg = (int32_t)adc_sample_avg8(RC_ADC_CH_BAT);
    int32_t vadc_mv = ((adc_avg - 1024) * 1050) / 1024;
    if (vadc_mv < 0) vadc_mv = 0;
    uint32_t vbat_mv = (uint32_t)vadc_mv * 2u; /* 100k / 100k = 2x */
    return (uint16_t)C2_MIN(vbat_mv, 5500u);
}

uint16_t hal_rc_read_buttons_raw(void) {
    uint32_t pa = GPIOA_ReadPort();
    uint32_t pb = GPIOB_ReadPort();
    uint16_t mask = 0;

    if ((pb & RC_PIN_SW_ARM)      == 0u) mask |= RC_BTN_ARM;
    if ((pa & RC_PIN_SW_HEADLESS) == 0u) mask |= RC_BTN_HEADLESS;
    if ((pb & RC_PIN_KEY_PWR)     == 0u) mask |= RC_BTN_KEY_PWR;
    if ((pb & RC_PIN_KEY_LED)     == 0u) mask |= RC_BTN_KEY_LED;
    if ((pa & RC_PIN_TRIM_U)      == 0u) mask |= RC_BTN_TRIM_U;
    if ((pa & RC_PIN_TRIM_D)      == 0u) mask |= RC_BTN_TRIM_D;
    if ((pa & RC_PIN_TRIM_L)      == 0u) mask |= RC_BTN_TRIM_L;
    if ((pa & RC_PIN_TRIM_R)      == 0u) mask |= RC_BTN_TRIM_R;
    if ((pb & RC_PIN_TRIM_OK)     == 0u) mask |= RC_BTN_TRIM_OK;
    return mask;
}

void hal_rc_buzzer_tone(uint16_t freq_hz) {
    if (freq_hz < 250u || freq_hz > 10000u) {
        PWMX_16bit_ACTOUT(CH_PWM9, 0, High_Level, DISABLE);
        GPIOB_ResetBits(RC_PIN_BUZZ_PWM);
        return;
    }
    uint32_t cyc = RC_BUZZ_CLK_HZ / (uint32_t)freq_hz;
    if (cyc > 65535u) cyc = 65535u;
    PWMX_16bit_CycleCfg((uint16_t)cyc);
    PWMX_16bit_ACTOUT(CH_PWM9, (uint16_t)(cyc >> 1), High_Level, ENABLE);
}

void hal_rc_led_rf(bool on) {
    if (on) {
        GPIOB_ResetBits(RC_PIN_LED_RED_RF);
    } else {
        GPIOB_SetBits(RC_PIN_LED_RED_RF);
    }
}

void hal_rc_led_md_pwm(uint16_t brightness_0_1000) {
    if (brightness_0_1000 == 0u) {
        TMR2_PWMDisable();
        TMR2_Disable();
        GPIOA_SetBits(RC_PIN_LED_BLUE_MD);
        return;
    }
    if (brightness_0_1000 >= RC_LED_MD_PWM_PERIOD) {
        TMR2_PWMDisable();
        TMR2_Disable();
        GPIOA_ResetBits(RC_PIN_LED_BLUE_MD);
        return;
    }
    TMR2_PWMActDataWidth(brightness_0_1000);
    TMR2_PWMEnable();
    TMR2_Enable();
}

void hal_rc_enter_shutdown(void) {
    /* 1. Shut down radio, buzzer, LEDs, and cut joystick bridge power */
    RF_Shut();
    hal_rc_buzzer_tone(0);
    hal_rc_led_rf(false);
    hal_rc_led_md_pwm(0);
    hal_rc_joystick_pwr(false);

    /* TMOS/RTC must not wake WFI between RF_Shut and deep shutdown.
     * SysTick is free-running, so debouncing does not require interrupts. */
    uint32_t irq_state;
    SYS_DisableAllIrq(&irq_state);
    PWR_PeriphWakeUpCfg(DISABLE, RB_SLP_RTC_WAKE | RB_SLP_USB_WAKE | RB_SLP_BAT_WAKE, Long_Delay);
    R16_PA_INT_EN = 0;
    R16_PB_INT_EN = 0;
    GPIOA_ModeCfg(GPIO_Pin_All, GPIO_ModeIN_Floating);
    GPIOB_ModeCfg(GPIO_Pin_All & ~RC_PIN_KEY_PWR, GPIO_ModeIN_Floating);
    GPIOB_ModeCfg(RC_PIN_KEY_PWR, GPIO_ModeIN_PU);

    /* Require 80 ms of continuous release. A new press during the old blind
     * delay used to leave PB12 low before the falling-edge wake was armed. */
    for (;;) {
        unsigned released = 0;
        while (released < 16u) {
            c2_delay_ms(5);
            released = GPIOB_ReadPortPin(RC_PIN_KEY_PWR) ? released + 1u : 0u;
        }
        GPIOB_ITModeCfg(RC_PIN_KEY_PWR, GPIO_ITMode_FallEdge);
        PFIC_ClearPendingIRQ(GPIO_B_IRQn);
        if (GPIOB_ReadPortPin(RC_PIN_KEY_PWR)) break;
        R16_PB_INT_EN = 0;
    }
    PWR_PeriphWakeUpCfg(ENABLE, RB_SLP_GPIO_WAKE, Long_Delay);
    PFIC_EnableIRQ(GPIO_B_IRQn);
    LowPower_Shutdown(0);
    /* Should never return; force reset if wakeup returned inline */
    SYS_ResetExecute();
}

__INTERRUPT
__HIGH_CODE
void GPIOB_IRQHandler(void) {
    if (GPIOB_ReadITFlagBit(RC_PIN_KEY_PWR)) {
        GPIOB_ClearITFlagBit(RC_PIN_KEY_PWR);
    }
}

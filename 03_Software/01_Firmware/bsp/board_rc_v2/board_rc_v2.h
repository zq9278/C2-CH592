#ifndef C2_BOARD_RC_V2_H
#define C2_BOARD_RC_V2_H

#include "CH59x_common.h"

/*
 * ============================================================================
 * Board Definition: C2-Remoter-CH592 V2.0 (110x52mm 1S 18650, CH592X VQFN-32)
 * Verified against C2-Remoter-CH592_V2.0_Schematic.pdf & PCB geometry.
 * ============================================================================
 */

/* Joystick Power Switch: Q2 AO3401A P-MOS (R16 100k pull-up to 3V3) -> LOW = ON */
#define RC_PIN_nJS_PWR_CTRL   GPIO_Pin_0   /* PB0 */

/* 5-Channel ADC Inputs (Port A) */
#define RC_PIN_ADC_ROLL       GPIO_Pin_4   /* PA4  -> CH_EXTIN_0 (AIN0), JS2 X */
#define RC_PIN_ADC_PITCH      GPIO_Pin_5   /* PA5  -> CH_EXTIN_1 (AIN1), JS2 Y */
#define RC_PIN_ADC_YAW        GPIO_Pin_12  /* PA12 -> CH_EXTIN_2 (AIN2), JS1 X */
#define RC_PIN_ADC_THR        GPIO_Pin_13  /* PA13 -> CH_EXTIN_3 (AIN3), JS1 Y */
#define RC_PIN_ADC_BAT        GPIO_Pin_14  /* PA14 -> CH_EXTIN_4 (AIN4), 100k/100k */

#define RC_ADC_CH_ROLL        CH_EXTIN_0
#define RC_ADC_CH_PITCH       CH_EXTIN_1
#define RC_ADC_CH_YAW         CH_EXTIN_2
#define RC_ADC_CH_THR         CH_EXTIN_3
#define RC_ADC_CH_BAT         CH_EXTIN_4

/* 5-Way Trim Switch SW1 (TM-4175-B-A, active LOW, internal PU) */
#define RC_PIN_TRIM_U         GPIO_Pin_6   /* PA6 */
#define RC_PIN_TRIM_D         GPIO_Pin_7   /* PA7 */
#define RC_PIN_TRIM_L         GPIO_Pin_8   /* PA8 */
#define RC_PIN_TRIM_R         GPIO_Pin_9   /* PA9 */
#define RC_PIN_TRIM_OK        GPIO_Pin_11  /* PB11 (shared with TP_ISP D+) */

/* Shoulder Toggles (MTS102, active LOW, internal PU) */
#define RC_PIN_SW_ARM         GPIO_Pin_13  /* PB13 (SW2: UP = LOW = UNLOCK/ARM) */
#define RC_PIN_SW_HEADLESS    GPIO_Pin_15  /* PA15 (SW3: DN = LOW = HEADLESS) */

/* Front Tactile Pushbuttons (TS-1187A, active LOW, internal PU) */
#define RC_PIN_KEY_PWR        GPIO_Pin_12  /* PB12 (SW4 PWR/MODE, Shutdown wake pin) */
#define RC_PIN_KEY_LED        GPIO_Pin_6   /* PB6  (SW5 LED/Calib) */

/* Passive Piezo Buzzer (BZ1 1207 4kHz via Q1 AO3400A N-MOS) -> PWM9 (16-bit) */
#define RC_PIN_BUZZ_PWM       GPIO_Pin_7   /* PB7 -> CH_PWM9 */

/* Status LEDs (Active LOW: Cathode to MCU, Anode via 1k to 3V3) */
#define RC_PIN_LED_RED_RF     GPIO_Pin_4   /* PB4 (D1 Red, silkscreen RF -> GPIO ONLY!) */
#define RC_PIN_LED_BLUE_MD    GPIO_Pin_11  /* PA11 (D2 Blue, silkscreen MD -> TMR2 PWM) */

/* Input Bitmask Definitions */
#define RC_BTN_ARM            (1u << 0)
#define RC_BTN_HEADLESS       (1u << 1)
#define RC_BTN_KEY_PWR        (1u << 2)
#define RC_BTN_KEY_LED        (1u << 3)
#define RC_BTN_TRIM_U         (1u << 4)
#define RC_BTN_TRIM_D         (1u << 5)
#define RC_BTN_TRIM_L         (1u << 6)
#define RC_BTN_TRIM_R         (1u << 7)
#define RC_BTN_TRIM_OK        (1u << 8)

#endif /* C2_BOARD_RC_V2_H */

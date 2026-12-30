#ifndef C2_BOARD_FC_V2_H
#define C2_BOARD_FC_V2_H

#include "CH59x_common.h"

/*
 * ============================================================================
 * Board Definition: C2-FC20-CH592 V2.0 (30x30mm 2S Brushed FC, CH592F WQFN-28)
 * Verified against C2-FC20-CH592_V2.0_Schematic.pdf & PCB geometry.
 *
 * Confirmed Airframe Orientation:
 *   +X_body (NOSE / FRONT) = Top edge (WS2812 D5 LED side)
 *   +Y_body (RIGHT)        = Right edge (J9 ELRS / J10 LED / J1 2S BAT side)
 *   +Z_body (DOWN)         = Into bottom of PCB (Aerospace FRD right-handed)
 *
 * Physical Motor Connectors (PH1.25 2P, SE2060 N-MOS):
 *   M1 (J5, PB4 / PWM7)  = Front-Left  (FL)
 *   M2 (J6, PB7 / PWM9)  = Rear-Left   (RL)
 *   M3 (J7, PA9 / TMR0)  = Front-Right (FR)
 *   M4 (J8, PA11 / TMR2) = Rear-Right  (RR)
 * ============================================================================
 */

/* Physical Motor Channel Indices */
#define FC_MOTOR_IDX_M1_FL   0u
#define FC_MOTOR_IDX_M2_RL   1u
#define FC_MOTOR_IDX_M3_FR   2u
#define FC_MOTOR_IDX_M4_RR   3u

/* Motor PWM Pins (30 kHz -> Period = 2000 ticks @ 60 MHz, 11-bit smooth duty) */
#define FC_PIN_M1_PWM        GPIO_Pin_4   /* PB4  -> PWM7 (PWMX 16-bit) */
#define FC_PIN_M2_PWM        GPIO_Pin_7   /* PB7  -> PWM9 (PWMX 16-bit) */
#define FC_PIN_M3_PWM        GPIO_Pin_9   /* PA9  -> TMR0 PWM */
#define FC_PIN_M4_PWM        GPIO_Pin_11  /* PA11 -> TMR2 PWM */
#define FC_MOTOR_PWM_FREQ_HZ 30000u
#define FC_MOTOR_PWM_PERIOD  (FREQ_SYS / FC_MOTOR_PWM_FREQ_HZ) /* 2000 */

/* WS2812B RGB LED (D5 onboard nose LED -> J10 external LED strip) */
#define FC_PIN_LED_DATA      GPIO_Pin_10  /* PA10 -> TMR1 PWM + DMA */
#define FC_WS2812_DEFAULT_LEDS (1u + 6u)  /* D5 followed by six LEDs on J10 */
#define FC_WS2812_MAX_LEDS   8u           /* D5 (idx 0) + up to 7 external strip LEDs */

/* IMU SPI0 Bus (U4: BMI270 primary / QMI8658C compatible) */
#define FC_PIN_IMU_CS        GPIO_Pin_12  /* PA12 (software CS for multi-byte bursts) */
#define FC_PIN_IMU_SCK       GPIO_Pin_13  /* PA13 (SPI0 SCK) */
#define FC_PIN_IMU_MOSI      GPIO_Pin_14  /* PA14 (SPI0 MOSI) */
#define FC_PIN_IMU_MISO      GPIO_Pin_15  /* PA15 (SPI0 MISO) */
#define FC_PIN_IMU_DRDY      GPIO_Pin_5   /* PA5  -> U4 Pin 9 (INT2/DRDY!) */
#define FC_PIN_IMU_ID        GPIO_Pin_4   /* PA4  -> R23 DNP=LOW(BMI270), 0R=HIGH(QMI8658C) */

/*
 * Default BMI270 Sensor Alignment for C2-FC20-CH592 V2.0 (WS2812 = Nose):
 *   On PCB Top View (+X_pcb=Right, -Y_pcb=Nose):
 *   U4 Pin 1 (SDO) is at Bottom-Right (+1.16, +0.75), rotated 180 deg from standard top-left.
 *   Standard BMI270 axes (Pin1 top-left): +X_s=Right, +Y_s=Up, +Z_s=Up.
 *   Rotated 180 deg on PCB: +X_s=Left (-Y_body), +Y_s=Down (-X_body), +Z_s=Up (-Z_body).
 *   Converting to FRD (+X_body=Nose, +Y_body=Right, +Z_body=Down):
 *     X_body = -Y_s, Y_body = -X_s, Z_body = -Z_s  ==> C2_ALIGN_CW270_FLIP
 *   (Configurable live via WebSerial CLI `set imu_align <0..7>` for instant bench verification!)
 */
#define FC_DEFAULT_IMU_ALIGN C2_ALIGN_CW270_FLIP

/* 2S VBAT Voltage Divider: R5=100k (to +BATT), R6=47k (to GND) -> PA8 (AIN12) */
#define FC_PIN_VBAT_ADC      GPIO_Pin_8   /* PA8 -> CH_EXTIN_12 (AIN12) */
#define FC_ADC_CH_VBAT       CH_EXTIN_12
#define FC_VBAT_R_TOP_KOHM   100u
#define FC_VBAT_R_BOT_KOHM   47u

/* External ELRS / WebSerial Tuning UART1 (J9 GH1.25 4P: 5V, GND, RX, TX) */
#define FC_PIN_UART1_RX      GPIO_Pin_12  /* PB12 (RXD1_ via RB_PIN_UART1) */
#define FC_PIN_UART1_TX      GPIO_Pin_13  /* PB13 (TXD1_ via RB_PIN_UART1) */

/* Receiver Mode Strap & USB ISP Pads */
#define FC_PIN_RX_SEL        GPIO_Pin_10  /* PB10 (R24 DNP=HIGH: RF_PHY; 10k=LOW: ELRS CRSF) */
#define FC_PIN_ISP_DP        GPIO_Pin_11  /* PB11 */
#define FC_PIN_ISP_BOOT      GPIO_Pin_22  /* PB22 */

#endif /* C2_BOARD_FC_V2_H */

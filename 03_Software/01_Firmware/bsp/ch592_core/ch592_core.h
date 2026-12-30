#ifndef C2_CH592_CORE_H
#define C2_CH592_CORE_H

#include "c2_types.h"
#include "CONFIG.h"
#include "HAL.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Mandatory hardware guardrails for C2-FC20-CH592 V2.0 & C2-Remoter-CH592 V2.0:
 *  1) VSW is shorted to VDCID/VDCIA (no external DCDC inductor) -> DCDC MUST stay disabled!
 *  2) No external 32.768 kHz crystal (PA10/PA11 used as GPIO/PWM) -> Internal 32K LSI ONLY!
 */
#if defined(DCDC_ENABLE) && (DCDC_ENABLE != 0)
#error "FATAL HARDWARE GUARD: C2-CH592 V2.0 has NO external DCDC inductor! DCDC_ENABLE MUST be 0 (LDO mode)."
#endif

#if !defined(CLK_OSC32K) || (CLK_OSC32K == 0)
#error "FATAL HARDWARE GUARD: C2-CH592 V2.0 has NO 32.768kHz XTAL! CLK_OSC32K MUST be 1 (internal LSI)."
#endif

/* Initialize 60 MHz PLL (LDO-only), 64-bit SysTick microsecond clock, WCH BLE/RF_PHY stack & HAL */
void     c2_core_init(void);
bool     c2_core_rf_high_active(void);

/* Must be pumped regularly from main loop for WCH RF_PHY / TMOS timers & LSI calibration */
void     c2_core_poll_tmos(void);

/* Safe RF_Config wrapper: masks IRQs while BB_DevInit runs and re-binds BLEB_IRQn VTF[3]
 * to our software-stacked BB_IRQHandler (preventing naked WCH-Interrupt-fast BB_IRQLibFunction crash). */
uint8_t  c2_core_rf_config(rfConfig_t *cfg);
void     c2_core_fix_ble_vtf(void);

/* High-resolution monotonic timestamps backed by 64-bit SysTick @ 60 MHz */
uint64_t c2_micros64(void);
uint32_t c2_micros(void);
uint32_t c2_millis(void);

/* Busy-wait delays using SysTick (safe under interrupts) */
void     c2_delay_us(uint32_t us);
void     c2_delay_ms(uint32_t ms);

/* Read factory 6-byte unique MAC from CH592 InfoFlash */
void     c2_get_mac(uint8_t out_mac[6]);

#ifdef __cplusplus
}
#endif

#endif /* C2_CH592_CORE_H */

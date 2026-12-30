#include "ch592_core.h"

/* Global WCH BLE/RF_PHY TMOS heap required by LIBCH59xBLE.a (6 KB aligned) */
__attribute__((aligned(4))) uint32_t MEM_BUF[BLE_MEMHEAP_SIZE / 4];

/* Fail-safe exception handler: any CPU exception (illegal instruction, bad access, ...) previously
 * spun forever in the default `j 1b` with motor PWM still running. Now: stop every PWM/timer,
 * drive all GPIO outputs LOW (motor MOSFET gates off), then hard-reset the MCU. */
__INTERRUPT
__HIGH_CODE
void HardFault_Handler(void) {
    R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
    R8_TMR1_CTRL_MOD = RB_TMR_ALL_CLEAR;
    R8_TMR2_CTRL_MOD = RB_TMR_ALL_CLEAR;
    R8_PWM_OUT_EN    = 0;
    R32_PA_CLR = 0xFFFFFFFFu;
    R32_PB_CLR = 0xFFFFFFFFu;
    for (volatile uint32_t i = 0; i < 60000u; i++) { __nop(); }
    SYS_ResetExecute();
    while (1) { }
}

/* LIBCH59xBLE.a precompiles BB_IRQLibFunction (`jal BB_IRQLibHandler; mret`) assuming WCH HW push-pop (HPE).
 * Under standard upstream GCC (-DINT_SOFT, CSR 0x804 = 0x2), HPE is off, so naked BB_IRQLibFunction corrupts
 * caller registers (ra, a0..a7, t0..t6) on the very first 2.4G RF interrupt!
 * Fix: wrap BB_IRQLibHandler in a proper software-stacked __INTERRUPT ISR and bind PFIC VTF[3] to it. */
extern void BB_IRQLibHandler(void);

__INTERRUPT
__HIGH_CODE
void BB_IRQHandler(void) {
    BB_IRQLibHandler();
}

__HIGH_CODE
void c2_core_fix_ble_vtf(void) {
    const uint32_t want = (((uint32_t)&BB_IRQHandler) & 0xFFFFFFFEu) | 0x1u;
    if (PFIC->VTFADDR[3] != want || PFIC->VTFIDR[3] != (uint8_t)BLEB_IRQn) {
        SetVTFIRQ((uint32_t)&BB_IRQHandler, BLEB_IRQn, 3, ENABLE);
    }
}

uint8_t c2_core_rf_config(rfConfig_t *cfg) {
    /* main() runs in U-mode (startup mret with MPP=0): never touch mstatus via csr here,
     * use WCH PFIC-based global IRQ mask instead (U-mode safe). */
    uint32_t irqv = 0;
    SYS_DisableAllIrq(&irqv);
    uint8_t rc = RF_Config(cfg);
    c2_core_fix_ble_vtf();
    SYS_RecoverIrq(irqv);
    return rc;
}

bool c2_core_rf_high_active(void) {
    /* Read-only cross-check for CH59x BLE library v1.4. BB_DevInit sets
     * BB+44[30:25], RFEND_DevInit sets RFEND+72[31] for boosted TX.
     * Do not write private RF registers or infer calibrated radiated power. */
    return ((*(volatile uint32_t *)0x4000C12Cu >> 25) & 63u) == 63u &&
           (*(volatile uint32_t *)0x4000D048u >> 31) != 0;
}

void c2_core_init(void) {
    /* 0. Enable internal pull-ups on PB14 (SWDIO) & PB15 (SWDCK) (no external J2 pull-ups on PCB) */
    R32_PB_PD_DRV &= ~(GPIO_Pin_14 | GPIO_Pin_15);
    R32_PB_PU     |=  (GPIO_Pin_14 | GPIO_Pin_15);

    /* 1. Force LDO mode explicitly (never enable DCDC without inductor) */
    PWR_DCDCCfg(DISABLE);

    /* 2. Switch system clock to 60 MHz PLL from external 32 MHz crystal (Y1) */
    SetSysClock(CLK_SOURCE_PLL_60MHz);

    /* 3. Initialize WCH BLE/RF_PHY library (sets up SysTick @ 60 MHz + LSI + RTC) */
    CH59x_BLEInit();
    c2_core_fix_ble_vtf();
    HAL_Init();
    RF_RoleInit();
    /* MCU.c prepares the high-power supply and BLE_LibInit configures
     * the PA. LL_SetTxPowerLevel only accepts values through 0x3f. */
    _Static_assert(BLE_TX_POWER == LL_TX_PWR_9_DBM, "CH592 boot power");
    c2_core_fix_ble_vtf();

    /* 4. Ensure SysTick is running free at HCLK (60 MHz) with IRQ disabled */
    PFIC_DisableIRQ(SysTick_IRQn);
    SysTick->CMP  = 0xFFFFFFFFFFFFFFFFULL;
    SysTick->CTLR = SysTick_CTLR_STRE | SysTick_CTLR_STCLK | SysTick_CTLR_STE;
}

__HIGH_CODE
void c2_core_poll_tmos(void) {
    /* Self-heal 60 MHz PLL & SWD pull-ups if an SWD probe attach (wlink status / openocd init)
     * temporarily forced R8_CLK_SYS_CFG to 0x82 (16 MHz HSE), keeping UART1 115200 & 30 kHz PWM exact. */
    if ((R32_CLK_SYS_CFG & 0xFFu) != (uint32_t)CLK_SOURCE_PLL_60MHz) {
        SetSysClock(CLK_SOURCE_PLL_60MHz);
    }
    if ((R32_PB_PU & (GPIO_Pin_14 | GPIO_Pin_15)) != (GPIO_Pin_14 | GPIO_Pin_15)) {
        R32_PB_PD_DRV &= ~(GPIO_Pin_14 | GPIO_Pin_15);
        R32_PB_PU     |=  (GPIO_Pin_14 | GPIO_Pin_15);
    }
    c2_core_fix_ble_vtf();
    TMOS_SystemProcess();
    c2_core_fix_ble_vtf();
}

__HIGH_CODE
uint64_t c2_micros64(void) {
    /* Tear-free 64-bit read on 32-bit RISC-V using fast 32-bit HW divu (zero Flash __udivdi3) */
    volatile uint32_t *cnt_lo = (volatile uint32_t *)&SysTick->CNT;
    volatile uint32_t *cnt_hi = cnt_lo + 1;
    uint32_t hi1, lo, hi2;
    do {
        hi1 = *cnt_hi;
        lo  = *cnt_lo;
        hi2 = *cnt_hi;
    } while (hi1 != hi2);
    /* Exact identity for 60 MHz: 2^32 = 71582788 * 60 + 16 */
    uint32_t q_hi = hi1 / 60u;
    uint32_t r_hi = hi1 - q_hi * 60u;
    uint32_t q_lo = lo / 60u;
    uint32_t r_lo = lo - q_lo * 60u;
    return ((uint64_t)q_hi << 32)
         + (uint64_t)r_hi * 71582788ULL
         + (uint64_t)q_lo
         + (uint64_t)((r_hi * 16u + r_lo) / 60u);
}

__HIGH_CODE
uint32_t c2_micros(void) {
    return (uint32_t)c2_micros64();
}

__HIGH_CODE
uint32_t c2_millis(void) {
    return (uint32_t)(c2_micros64() / 1000ULL);
}

void c2_delay_us(uint32_t us) {
    uint32_t t0 = c2_micros();
    while ((uint32_t)(c2_micros() - t0) < us) {
        __nop();
    }
}

void c2_delay_ms(uint32_t ms) {
    while (ms--) {
        c2_delay_us(1000u);
    }
}

void c2_get_mac(uint8_t out_mac[6]) {
    __attribute__((aligned(4))) uint8_t buf[8] = {0};
    GetMACAddress(buf);
    for (int i = 0; i < 6; i++) {
        out_mac[i] = buf[i];
    }
}

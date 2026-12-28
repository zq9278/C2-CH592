#include "ch592_core.h"

/* Global WCH BLE/RF_PHY TMOS heap required by LIBCH59xBLE.a (6 KB aligned) */
__attribute__((aligned(4))) uint32_t MEM_BUF[BLE_MEMHEAP_SIZE / 4];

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
    HAL_Init();
    RF_RoleInit();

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
    TMOS_SystemProcess();
}

__HIGH_CODE
uint64_t c2_micros64(void) {
    /* Tear-free 64-bit read on 32-bit RISC-V */
    volatile uint32_t *cnt_lo = (volatile uint32_t *)&SysTick->CNT;
    volatile uint32_t *cnt_hi = cnt_lo + 1;
    uint32_t hi1, lo, hi2;
    do {
        hi1 = *cnt_hi;
        lo  = *cnt_lo;
        hi2 = *cnt_hi;
    } while (hi1 != hi2);
    uint64_t ticks = ((uint64_t)hi1 << 32) | (uint64_t)lo;
    return ticks / (FREQ_SYS / 1000000ULL);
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

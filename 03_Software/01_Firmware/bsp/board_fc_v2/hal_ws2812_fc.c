#include "hal_ws2812_fc.h"
#include "board_fc_v2.h"
#include <string.h>

/*
 * WS2812B 800 kHz timing at FREQ_SYS = 60 MHz:
 *   Period = 75 ticks (1.25 us)
 *   Bit '0': T0H = 22 ticks (367 ns)
 *   Bit '1': T1H = 48 ticks (800 ns)
 *   Reset  : 48 slots x 1.25 us = 60 us LOW (duty = 0)
 */
#define WS_PWM_PERIOD   75u
#define WS_BIT_0_TICKS  22u
#define WS_BIT_1_TICKS  48u
#define WS_RESET_SLOTS  48u
#define WS_BUF_WORDS    (FC_WS2812_MAX_LEDS * 24u + WS_RESET_SLOTS)

__attribute__((aligned(4))) static uint32_t s_dma_buf[WS_BUF_WORDS];
static uint8_t  s_rgb[FC_WS2812_MAX_LEDS][3];
static uint8_t  s_num_leds = 1u;
static volatile bool s_dma_busy = false;

void hal_ws2812_init(uint8_t num_leds) {
    if (num_leds == 0u) num_leds = 1u;
    if (num_leds > FC_WS2812_MAX_LEDS) num_leds = FC_WS2812_MAX_LEDS;
    s_num_leds = num_leds;

    memset(s_rgb, 0, sizeof(s_rgb));
    memset(s_dma_buf, 0, sizeof(s_dma_buf));

    /* PA10 = default TMR1 pin */
    GPIOPinRemap(DISABLE, RB_PIN_TMR1);
    GPIOA_ResetBits(FC_PIN_LED_DATA);
    GPIOA_ModeCfg(FC_PIN_LED_DATA, GPIO_ModeOut_PP_5mA);

    TMR1_PWMDisable();
    TMR1_Disable();
    TMR1_DMACfg(DISABLE, 0, 0, Mode_Single);
    TMR1_PWMCycleCfg(WS_PWM_PERIOD);
    TMR1_PWMInit(High_Level, PWM_Times_1);
    TMR1_ITCfg(DISABLE, TMR1_2_IT_DMA_END);
    TMR1_ClearITFlag(TMR1_2_IT_DMA_END);
    PFIC_SetPriority(TMR1_IRQn, 0xC0);
    PFIC_EnableIRQ(TMR1_IRQn);
}

void hal_ws2812_set_rgb(uint8_t idx, uint8_t r, uint8_t g, uint8_t b) {
    if (idx >= s_num_leds) return;
    s_rgb[idx][0] = r;
    s_rgb[idx][1] = g;
    s_rgb[idx][2] = b;
}

void hal_ws2812_fill(uint8_t r, uint8_t g, uint8_t b) {
    for (uint8_t i = 0; i < s_num_leds; i++) {
        s_rgb[i][0] = r;
        s_rgb[i][1] = g;
        s_rgb[i][2] = b;
    }
}

bool hal_ws2812_show(void) {
    if (s_dma_busy) return false;

    /* Encode GRB bitstream into TMR1 DMA word buffer */
    uint32_t pos = 0;
    for (uint8_t i = 0; i < s_num_leds; i++) {
        uint32_t grb = ((uint32_t)s_rgb[i][1] << 16) |
                       ((uint32_t)s_rgb[i][0] << 8)  |
                       ((uint32_t)s_rgb[i][2]);
        for (int b = 23; b >= 0; b--) {
            s_dma_buf[pos++] = (grb & (1u << b)) ? WS_BIT_1_TICKS : WS_BIT_0_TICKS;
        }
    }
    for (uint32_t z = 0; z < WS_RESET_SLOTS; z++) {
        s_dma_buf[pos++] = 0u;
    }

    s_dma_busy = true;
    TMR1_ITCfg(DISABLE, TMR1_2_IT_DMA_END);
    TMR1_PWMDisable();
    TMR1_Disable();
    TMR1_DMACfg(DISABLE, 0, 0, Mode_Single);
    TMR1_PWMCycleCfg(WS_PWM_PERIOD);
    TMR1_PWMInit(High_Level, PWM_Times_1);
    TMR1_DMACfg(ENABLE,
                (uint16_t)(uint32_t)&s_dma_buf[0],
                (uint16_t)(uint32_t)&s_dma_buf[pos],
                Mode_Single);
    TMR1_ClearITFlag(TMR1_2_IT_DMA_END);
    TMR1_ITCfg(ENABLE, TMR1_2_IT_DMA_END);
    TMR1_PWMEnable();
    TMR1_Enable();
    return true;
}

__INTERRUPT
__HIGH_CODE
void TMR1_IRQHandler(void) {
    /* Disable DMA & DMA_END interrupt BEFORE clearing flag: on CH592, while DMA_NOW == DMA_END,
     * RB_TMR_IF_DMA_END re-latches unless DMA is disabled first and IRQ is gated until next frame! */
    TMR1_ITCfg(DISABLE, TMR1_2_IT_DMA_END);
    TMR1_DMACfg(DISABLE, 0, 0, Mode_Single);
    TMR1_PWMDisable();
    TMR1_Disable();
    R8_TMR1_CTRL_MOD = RB_TMR_ALL_CLEAR;
    TMR1_ClearITFlag(TMR1_2_IT_DMA_END);
    GPIOA_ResetBits(FC_PIN_LED_DATA);
    s_dma_busy = false;
}

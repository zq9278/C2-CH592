#include "hal_fc_periph.h"
#include "board_fc_v2.h"
#include "ch592_core.h"
#include "core/ringbuf.h"
#include <string.h>

/* IMU DRDY (PA5 / U4 INT2) ISR state */
static volatile bool     s_imu_drdy_flag = false;
static volatile uint32_t s_imu_drdy_us   = 0;

/* ADC rough calibration offset for CH592 */
static int16_t s_adc_rough_offset = 0;

/* UART1 RX lock-free ring buffer (256 bytes) */
static uint8_t      s_uart1_rx_mem[256];
static c2_ringbuf_t s_uart1_rx_rb;
static uint8_t      s_uart1_tx_mem[1024];
static c2_ringbuf_t s_uart1_tx_rb;

/* ---------------- SPI0 (PA12=CS, PA13=SCK, PA14=MOSI, PA15=MISO) ---------------- */
void hal_fc_spi_init(void) {
    /* Ensure SPI0 uses default pins PA12..PA15 */
    GPIOPinRemap(DISABLE, RB_PIN_SPI0);

    /* Keep PA4 (IMU_ID) high-Z floating: ignore R23 strap and avoid pull-down leakage */
    GPIOA_ModeCfg(FC_PIN_IMU_ID, GPIO_ModeIN_Floating);

    GPIOA_SetBits(FC_PIN_IMU_CS);
    GPIOA_ModeCfg(FC_PIN_IMU_CS | FC_PIN_IMU_SCK | FC_PIN_IMU_MOSI, GPIO_ModeOut_PP_5mA);
    GPIOA_ModeCfg(FC_PIN_IMU_MISO, GPIO_ModeIN_PU);

    SPI0_MasterDefInit();
    /* 60 MHz / 6 = 10.0 MHz (BMI270/BMI260 max rated SPI clock) */
    SPI0_CLKCfg(6);
    SPI0_DataMode(Mode0_HighBitINFront);
}

void hal_fc_spi_cs_low(void) {
    GPIOA_ResetBits(FC_PIN_IMU_CS);
}

void hal_fc_spi_cs_high(void) {
    /* Keep PA4 (IMU_ID) high-Z floating: ignore R23 strap and avoid pull-down leakage */
    GPIOA_ModeCfg(FC_PIN_IMU_ID, GPIO_ModeIN_Floating);

    GPIOA_SetBits(FC_PIN_IMU_CS);
}

uint8_t hal_fc_spi_xfer_byte(uint8_t tx) {
    R8_SPI0_CTRL_MOD &= ~RB_SPI_FIFO_DIR;
    R8_SPI0_BUFFER = tx;
    while (!(R8_SPI0_INT_FLAG & RB_SPI_FREE)) {}
    return R8_SPI0_BUFFER;
}

void hal_fc_spi_write_buf(const uint8_t *buf, uint16_t len) {
    if (len == 0u) return;
    SPI0_MasterTrans((uint8_t *)buf, len);
}

void hal_fc_spi_read_buf(uint8_t *buf, uint16_t len) {
    if (len == 0u) return;
    SPI0_MasterRecv(buf, len);
}

void hal_fc_imu_drdy_enable(void) {
    s_imu_drdy_flag = false;
    GPIOA_ModeCfg(FC_PIN_IMU_DRDY, GPIO_ModeIN_PD);
    GPIOA_ITModeCfg(FC_PIN_IMU_DRDY, GPIO_ITMode_RiseEdge);
    GPIOA_ClearITFlagBit(FC_PIN_IMU_DRDY);
    PFIC_SetPriority(GPIO_A_IRQn, 0x80);
    PFIC_EnableIRQ(GPIO_A_IRQn);
}

bool hal_fc_imu_drdy_consume(uint32_t *out_timestamp_us) {
    if (!s_imu_drdy_flag) return false;
    s_imu_drdy_flag = false;
    if (out_timestamp_us) *out_timestamp_us = s_imu_drdy_us;
    return true;
}

__INTERRUPT
__HIGH_CODE
void GPIOA_IRQHandler(void) {
    uint16_t flags = GPIOA_ReadITFlagPort();
    if (flags & FC_PIN_IMU_DRDY) {
        GPIOA_ClearITFlagBit(FC_PIN_IMU_DRDY);
        s_imu_drdy_us   = c2_micros();
        s_imu_drdy_flag = true;
    }
}

/* ---------------- 2S VBAT ADC (PA8 / AIN12, -6 dB PGA) ---------------- */
void hal_fc_vbat_init(void) {
    GPIOA_ModeCfg(FC_PIN_VBAT_ADC, GPIO_ModeIN_Floating);
    ADC_ExtSingleChSampInit(SampleFreq_3_2, ADC_PGA_1_2);
    s_adc_rough_offset = ADC_DataCalib_Rough();
    ADC_ChannelCfg(FC_ADC_CH_VBAT);
}

uint16_t hal_fc_vbat_read_mv(void) {
    /* Re-select channel & -6 dB PGA (safe against BLE temp-sensor calibration) */
    ADC_ExtSingleChSampInit(SampleFreq_3_2, ADC_PGA_1_2);
    ADC_ChannelCfg(FC_ADC_CH_VBAT);
    /* Discard first conversion after mux settle, average 4 readings */
    (void)ADC_ExcutSingleConver();
    int32_t sum = 0;
    for (int i = 0; i < 4; i++) {
        sum += (int32_t)ADC_ExcutSingleConver() + (int32_t)s_adc_rough_offset;
    }
    int32_t adc_avg = sum >> 2;
    /* CH592 -6 dB single-ended formula: V_adc(mV) = (adc - 1024) * 1050 / 1024 */
    int32_t vadc_mv = ((adc_avg - 1024) * 1050) / 1024;
    if (vadc_mv < 0) vadc_mv = 0;
    uint32_t vbat_mv = ((uint32_t)vadc_mv * (FC_VBAT_R_TOP_KOHM + FC_VBAT_R_BOT_KOHM)) / FC_VBAT_R_BOT_KOHM;
    return (uint16_t)C2_MIN(vbat_mv, 15000u);
}

/* ---------------- Receiver Mode Strap (PB10 / RX_SEL) ---------------- */
bool hal_fc_rx_sel_internal(void) {
    GPIOB_ModeCfg(FC_PIN_RX_SEL, GPIO_ModeIN_PU);
    c2_delay_us(20);
    return (GPIOB_ReadPortPin(FC_PIN_RX_SEL) != 0);
}

/* ---------------- UART1 (J9: PB12=RXD1_, PB13=TXD1_) ---------------- */
void hal_fc_uart1_init(uint32_t baudrate) {
    c2_rb_init(&s_uart1_tx_rb, s_uart1_tx_mem, sizeof(s_uart1_tx_mem));
    c2_rb_init(&s_uart1_rx_rb, s_uart1_rx_mem, (uint16_t)sizeof(s_uart1_rx_mem));

    GPIOPinRemap(ENABLE, RB_PIN_UART1);
    GPIOB_SetBits(FC_PIN_UART1_TX);
    GPIOB_ModeCfg(FC_PIN_UART1_RX, GPIO_ModeIN_PU);
    GPIOB_ModeCfg(FC_PIN_UART1_TX, GPIO_ModeOut_PP_5mA);

    UART1_DefInit();
    UART1_BaudRateCfg(baudrate);
    UART1_ByteTrigCfg(UART_4BYTE_TRIG);
    UART1_CLR_RXFIFO();
    UART1_INTCfg(ENABLE, RB_IER_RECV_RDY | RB_IER_LINE_STAT);
    PFIC_SetPriority(UART1_IRQn, 0xA0);
    PFIC_EnableIRQ(UART1_IRQn);
}

static void uart1_fill_tx_fifo_unlocked(void) {
    uint8_t byte;
    while (R8_UART1_TFC < UART_FIFO_SIZE && c2_rb_pop(&s_uart1_tx_rb, &byte)) {
        R8_UART1_THR = byte;
    }
    if (c2_rb_count(&s_uart1_tx_rb) > 0u) {
        R8_UART1_IER |= RB_IER_THR_EMPTY;
    } else {
        R8_UART1_IER &= ~RB_IER_THR_EMPTY;
    }
}

void hal_fc_uart1_write(const uint8_t *data, size_t len) {
    if (!data || len == 0u || len >= sizeof(s_uart1_tx_mem)) return;
    // Never wait for a full serial frame in the flight loop. Drop whole lines
    // if the producer temporarily exceeds the 115200 baud link budget.
    R8_UART1_IER &= ~RB_IER_THR_EMPTY;
    uint16_t used = c2_rb_count(&s_uart1_tx_rb);
    if (len + used >= sizeof(s_uart1_tx_mem)) {
        if (used > 0u) R8_UART1_IER |= RB_IER_THR_EMPTY;
        return;
    }
    /* Publish the complete frame once, including when it wraps. */
    uint16_t head = s_uart1_tx_rb.head;
    size_t first = sizeof(s_uart1_tx_mem) - head;
    if (first > len) first = len;
    memcpy(s_uart1_tx_mem + head, data, first);
    if (len > first) memcpy(s_uart1_tx_mem, data + first, len - first);
    __asm__ volatile("" ::: "memory");
    s_uart1_tx_rb.head = (head + len) & s_uart1_tx_rb.mask;
    uart1_fill_tx_fifo_unlocked();
}

void hal_fc_uart1_drain_tx(void) {
    if (c2_rb_count(&s_uart1_tx_rb) == 0u) return;
    R8_UART1_IER &= ~RB_IER_THR_EMPTY;
    uart1_fill_tx_fifo_unlocked();
}

void hal_fc_uart1_write_str(const char *str, size_t len) {
    hal_fc_uart1_write((const uint8_t *)str, len);
}

bool hal_fc_uart1_pop_byte(uint8_t *out) {
    return c2_rb_pop(&s_uart1_rx_rb, out);
}

__INTERRUPT
__HIGH_CODE
void UART1_IRQHandler(void) {
    uint8_t iir = UART1_GetITFlag();
    switch (iir) {
        case UART_II_LINE_STAT:
            (void)UART1_GetLinSTA();
            break;
        case UART_II_RECV_RDY:
        case UART_II_RECV_TOUT:
            while (R8_UART1_RFC) {
                c2_rb_push(&s_uart1_rx_rb, R8_UART1_RBR);
            }
            break;
        case UART_II_THR_EMPTY:
            uart1_fill_tx_fifo_unlocked();
            break;
        default:
            break;
    }
}

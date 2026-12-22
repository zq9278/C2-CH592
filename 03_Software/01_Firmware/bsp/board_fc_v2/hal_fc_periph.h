#ifndef C2_HAL_FC_PERIPH_H
#define C2_HAL_FC_PERIPH_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* --- IMU SPI0 + DRDY(INT2) + ID Strap --- */
void hal_fc_spi_init(void);
void hal_fc_spi_cs_low(void);
void hal_fc_spi_cs_high(void);
uint8_t hal_fc_spi_xfer_byte(uint8_t tx);
void hal_fc_spi_write_buf(const uint8_t *buf, uint16_t len);
void hal_fc_spi_read_buf(uint8_t *buf, uint16_t len);

/* Returns true if PA4 (IMU_ID) is pulled HIGH (R23=0R -> QMI8658C), false if LOW (BMI270) */
bool hal_fc_read_imu_id_high(void);

/* Enable PA5 (U4 INT2/DRDY) rising-edge interrupt */
void hal_fc_imu_drdy_enable(void);
bool hal_fc_imu_drdy_consume(uint32_t *out_timestamp_us);

/* --- 2S VBAT ADC (PA8 / AIN12, -6 dB PGA) --- */
void     hal_fc_vbat_init(void);
uint16_t hal_fc_vbat_read_mv(void);

/* --- Receiver Selection Strap (PB10 / RX_SEL) --- */
/* Returns true if R24 is DNP (HIGH -> built-in RF_PHY), false if LOW (external ELRS) */
bool hal_fc_rx_sel_internal(void);

/* --- UART1 on J9 (PB12=RXD1_, PB13=TXD1_) for WebSerial CLI or ELRS CRSF --- */
void   hal_fc_uart1_init(uint32_t baudrate);
void   hal_fc_uart1_drain_tx(void);
void   hal_fc_uart1_write(const uint8_t *data, size_t len);
void   hal_fc_uart1_write_str(const char *str, size_t len);
bool   hal_fc_uart1_pop_byte(uint8_t *out);

#ifdef __cplusplus
}
#endif

#endif /* C2_HAL_FC_PERIPH_H */

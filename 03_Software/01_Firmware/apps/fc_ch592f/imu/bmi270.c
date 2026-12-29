#include "imu/imu_hal.h"
#include "imu/bmi270_cfg.h"
#include "imu/bmi260_cfg.h"
#include "imu/bmi220_cfg.h"
#include "hal_fc_periph.h"
#include "ch592_core.h"

/* BMI270 Register Map */
#define BMI270_REG_CHIP_ID          0x00u
#define BMI270_REG_DATA_8           0x0Cu /* Accel X..Z (6B) + Gyro X..Z (6B) */
#define BMI270_REG_INTERNAL_STATUS  0x21u
#define BMI270_REG_ACC_CONF         0x40u
#define BMI270_REG_ACC_RANGE        0x41u
#define BMI270_REG_GYR_CONF         0x42u
#define BMI270_REG_GYR_RANGE        0x43u
#define BMI270_REG_INT1_IO_CTRL     0x53u
#define BMI270_REG_INT2_IO_CTRL     0x54u
#define BMI270_REG_INT_LATCH        0x55u
#define BMI270_REG_INT_MAP_DATA     0x58u
#define BMI270_REG_INIT_CTRL        0x59u
#define BMI270_REG_INIT_ADDR_0      0x5Bu
#define BMI270_REG_INIT_ADDR_1      0x5Cu
#define BMI270_REG_INIT_DATA        0x5Eu
#define BMI270_REG_PWR_CONF         0x7Cu
#define BMI270_REG_PWR_CTRL         0x7Du
#define BMI270_REG_CMD              0x7Eu

#define BMI270_CHIP_ID_VAL          0x24u
#define BMI260_CHIP_ID_VAL          0x27u
#define BMI220_CHIP_ID_VAL          0x26u
#define BMI270_CMD_SOFT_RESET       0xB6u

static uint8_t s_bmi270_chip_id    = 0xFFu;
static uint8_t s_bmi270_int_status = 0xFFu;

uint8_t bmi270_get_chip_id(void)         { return s_bmi270_chip_id; }
uint8_t bmi270_get_internal_status(void) { return s_bmi270_int_status; }

/* BMI270 SPI Read requires 1 dummy byte after (reg | 0x80) */
static void bmi270_read_regs(uint8_t reg, uint8_t *buf, uint16_t len) {
    hal_fc_spi_cs_low();
    (void)hal_fc_spi_xfer_byte((uint8_t)(reg | 0x80u));
    (void)hal_fc_spi_xfer_byte(0x00u); /* Mandatory BMI270 SPI dummy byte */
    hal_fc_spi_read_buf(buf, len);
    hal_fc_spi_cs_high();
}

static uint8_t bmi270_read_reg(uint8_t reg) {
    uint8_t v = 0;
    bmi270_read_regs(reg, &v, 1u);
    return v;
}

static void bmi270_write_reg(uint8_t reg, uint8_t val) {
    uint8_t tx[2] = { (uint8_t)(reg & 0x7Fu), val };
    hal_fc_spi_cs_low();
    hal_fc_spi_write_buf(tx, 2u);
    hal_fc_spi_cs_high();
}

static void bmi270_write_burst(uint8_t reg, const uint8_t *data, uint16_t len) {
    hal_fc_spi_cs_low();
    (void)hal_fc_spi_xfer_byte((uint8_t)(reg & 0x7Fu));
    hal_fc_spi_write_buf(data, len);
    hal_fc_spi_cs_high();
}

imu_type_t bmi2_probe_and_init(void) {
    /* 1. Rising edge on CSB switches BMI270 from default I2C mode into 4-wire SPI mode */
    (void)bmi270_read_reg(BMI270_REG_CHIP_ID);
    c2_delay_us(500);

    uint8_t id = bmi270_read_reg(BMI270_REG_CHIP_ID);
    s_bmi270_chip_id    = id;
    s_bmi270_int_status = 0xFFu;
    const uint8_t *cfg_blob;
    uint16_t total;
    imu_type_t type;
    switch (id) {
    case BMI220_CHIP_ID_VAL:
        type = IMU_TYPE_BMI220;
        cfg_blob = bmi220_cfg_blob;
        total = sizeof(bmi220_cfg_blob);
        break;
    case BMI260_CHIP_ID_VAL:
        type = IMU_TYPE_BMI260;
        cfg_blob = bmi260_cfg_blob;
        total = sizeof(bmi260_cfg_blob);
        break;
    case BMI270_CHIP_ID_VAL:
        type = IMU_TYPE_BMI270;
        cfg_blob = bmi270_max_fifo_cfg_blob;
        total = sizeof(bmi270_max_fifo_cfg_blob);
        break;
    default:
        return IMU_TYPE_NONE;
    }

    /* 2. Soft reset and re-enter SPI mode */
    bmi270_write_reg(BMI270_REG_CMD, BMI270_CMD_SOFT_RESET);
    c2_delay_ms(5);
    (void)bmi270_read_reg(BMI270_REG_CHIP_ID);
    c2_delay_us(500);

    /* 3. Disable advanced power save (wait >=450 us before fast SPI writes!) */
    bmi270_write_reg(BMI270_REG_PWR_CONF, 0x00u);
    c2_delay_us(600);

    /* 4. Prepare config blob upload */
    bmi270_write_reg(BMI270_REG_INIT_CTRL, 0x00u);
    c2_delay_us(100);

    /* Upload the configuration matched to the detected device. */
    for (uint16_t off = 0; off < total; off += 32u) {
        uint16_t rem   = (uint16_t)(total - off);
        uint16_t chunk = (rem > 32u) ? 32u : rem;
        uint16_t word_addr = off >> 1; /* BMI270/260 INIT_ADDR is in 16-bit word units */
        bmi270_write_reg(BMI270_REG_INIT_ADDR_0, (uint8_t)(word_addr & 0x0Fu));
        bmi270_write_reg(BMI270_REG_INIT_ADDR_1, (uint8_t)(word_addr >> 4));
        bmi270_write_burst(BMI270_REG_INIT_DATA, &cfg_blob[off], chunk);
        c2_delay_us(10);
    }

    /* 5. Commit config and wait for INTERNAL_STATUS message == 0x01 (init_ok) */
    bmi270_write_reg(BMI270_REG_INIT_CTRL, 0x01u);
    bool init_ok = false;
    for (int retry = 0; retry < 50; retry++) {
        c2_delay_ms(2);
        uint8_t st = bmi270_read_reg(BMI270_REG_INTERNAL_STATUS);
        s_bmi270_int_status = st;
        if ((st & 0x0Fu) == 0x01u) {
            init_ok = true;
            break;
        }
    }
    if (!init_ok) {
        return IMU_TYPE_NONE;
    }

    /* 6. Enable Accel + Gyro + Temp (disable AUX) */
    bmi270_write_reg(BMI270_REG_PWR_CTRL, 0x0Eu);
    c2_delay_ms(1);

    /*
     * 7. Synchronized 800 Hz ODR (dt = 1.25 ms exact):
     *   ACC_CONF (0x40): filter_perf=1 (bit7), bwp=OSR2 (0x01<<4), odr=800Hz (0x0B) -> 0x9B
     *   ACC_RANGE(0x41): +/-8g (0x02) -> 4096 LSB/g
     *   GYR_CONF (0x42): filter_perf=1 (bit7), noise_perf=1 (bit6), bwp=NORMAL (0x02<<4), odr=800Hz (0x0B) -> 0xEB
     *   GYR_RANGE(0x43): +/-2000 dps (0x00) -> 16.384 LSB/dps
     */
    bmi270_write_reg(BMI270_REG_ACC_CONF,  0x9Bu);
    bmi270_write_reg(BMI270_REG_ACC_RANGE, 0x02u);
    bmi270_write_reg(BMI270_REG_GYR_CONF,  0xEBu);
    bmi270_write_reg(BMI270_REG_GYR_RANGE, 0x00u);

    /*
     * 8. Hardware DRDY Interrupt on INT2 (U4 Pin 9 -> CH592F PA5):
     *   INT1_IO_CTRL (0x53) = 0x00 (INT1 NC on PCB)
     *   INT2_IO_CTRL (0x54) = 0x0A (bit3=output_en, bit2=0 push-pull, bit1=1 active-high)
     *   INT_LATCH    (0x55) = 0x00 (non-latched pulse)
     *   INT_MAP_DATA (0x58) = 0x40 (bit6=drdy_int2)
     */
    bmi270_write_reg(BMI270_REG_INT1_IO_CTRL, 0x00u);
    bmi270_write_reg(BMI270_REG_INT2_IO_CTRL, 0x0Au);
    bmi270_write_reg(BMI270_REG_INT_LATCH,    0x00u);
    bmi270_write_reg(BMI270_REG_INT_MAP_DATA, 0x40u);

    /* Keep adv_power_save=0, fifo_self_wakeup=0 for lowest SPI latency */
    bmi270_write_reg(BMI270_REG_PWR_CONF, 0x00u);
    c2_delay_ms(5);
    return type;
}

bool bmi270_read_raw(vec3_i16_t *acc, vec3_i16_t *gyro) {
    uint8_t raw[12];
    bmi270_read_regs(BMI270_REG_DATA_8, raw, 12u);

    acc->x  = (int16_t)((uint16_t)raw[0]  | ((uint16_t)raw[1]  << 8));
    acc->y  = (int16_t)((uint16_t)raw[2]  | ((uint16_t)raw[3]  << 8));
    acc->z  = (int16_t)((uint16_t)raw[4]  | ((uint16_t)raw[5]  << 8));
    gyro->x = (int16_t)((uint16_t)raw[6]  | ((uint16_t)raw[7]  << 8));
    gyro->y = (int16_t)((uint16_t)raw[8]  | ((uint16_t)raw[9]  << 8));
    gyro->z = (int16_t)((uint16_t)raw[10] | ((uint16_t)raw[11] << 8));
    return true;
}

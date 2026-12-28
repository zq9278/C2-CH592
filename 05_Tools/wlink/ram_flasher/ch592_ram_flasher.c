#include <stdint.h>
#include "CH59x_common.h"

#define DATA_BUF_ADDR         0x20000000UL
#define MAILBOX_ADDR          0x20004F00UL

typedef struct {
    volatile uint32_t cmd;
    volatile uint32_t flash_addr;
    volatile uint32_t byte_len;
    volatile uint32_t expected_hash;
    volatile uint32_t status;
    volatile uint32_t computed_hash;
} mailbox_t;

__attribute__((section(".entry"), naked))
void _entry(void) {
    __asm__ volatile (
        ".option push\n"
        ".option norelax\n"
        "csrci mstatus, 8\n"
        "lui  sp, 0x20006\n"
        "addi sp, sp, -16\n"
        "jal  ra, flasher_main\n"
        "1:\n"
        "ebreak\n"
        "j    1b\n"
        ".option pop\n"
    );
}

static uint32_t fnv1a_words(const uint32_t *buf, uint32_t word_count) {
    uint32_t h = 2166136261UL;
    for (uint32_t i = 0; i < word_count; i++) {
        h ^= buf[i];
        h *= 16777619UL;
    }
    return h;
}

static void prep_clean_16mhz_env(void) {
    /* 0. Enable internal pull-ups on PB14 (SWDIO) & PB15 (SWDCK) (FC V2.0 J2 has no external pull-ups) */
    R32_PB_PD_DRV &= ~(GPIO_Pin_14 | GPIO_Pin_15);
    R32_PB_PU     |=  (GPIO_Pin_14 | GPIO_Pin_15);

    /* 1. Mask all PFIC interrupts and stop TMR1/TMR2 DMAs */
    PFIC->IRER[0] = 0xFFFFFFFFUL;
    PFIC->IRER[1] = 0xFFFFFFFFUL;
    R8_TMR1_CTRL_DMA = 0;
    R8_TMR1_CTRL_MOD = 0;
    R8_TMR2_CTRL_DMA = 0;
    R8_TMR2_CTRL_MOD = 0;

    /* 2. Gate off BLE 2.4G radio baseband DMA & timer clocks to cut RF current & SRAM DMA */
    sys_safe_access_enable();
    R8_SLP_CLK_OFF0 |= (RB_SLP_CLK_TMR0 | RB_SLP_CLK_TMR1 | RB_SLP_CLK_TMR2);
    R8_SLP_CLK_OFF1 |= (RB_SLP_CLK_BLE | RB_SLP_CLK_PWMX);
    sys_safe_access_disable();

    /* 3. Ensure external 32MHz crystal power is enabled & settled before switching Fsys to low-noise 16MHz HSE */
    sys_safe_access_enable();
    R8_PLL_CONFIG &= ~(1 << 5);
    sys_safe_access_disable();

    if (!(R32_CLK_SYS_CFG & RB_TX_32M_PWR_EN)) {
        sys_safe_access_enable();
        R32_CLK_SYS_CFG |= RB_TX_32M_PWR_EN;
        sys_safe_access_disable();
        for (volatile int i = 0; i < 2400; i++) {
            __nop();
        }
    }

    sys_safe_access_enable();
    R32_CLK_SYS_CFG = (0 << 6) | 2 | RB_TX_32M_PWR_EN | RB_PLL_PWR_EN;
    __nop();
    __nop();
    __nop();
    __nop();
    sys_safe_access_disable();

    sys_safe_access_enable();
    SAFEOPERATE;
    R8_FLASH_CFG = 0x51;
    sys_safe_access_disable();

    sys_safe_access_enable();
    R8_PLL_CONFIG |= (1 << 7);
    sys_safe_access_disable();
}

void flasher_main(void) {
    mailbox_t *mb = (mailbox_t *)MAILBOX_ADDR;
    uint32_t cmd = mb->cmd;
    uint32_t addr = mb->flash_addr;
    uint32_t len = mb->byte_len;

    prep_clean_16mhz_env();

    if (cmd == 0U) {
        mb->status = 0U;
        return;
    }

    if (cmd == 1U) {
        FLASH_EEPROM_CMD(CMD_FLASH_ROM_SW_RESET, 0, 0, 0);
        uint32_t rc = FLASH_EEPROM_CMD(CMD_FLASH_ROM_LOCK, 0, 0, 0);
        if (rc != 0U) {
            mb->status = 0xEE010000UL | (rc & 0xFFFFUL);
            return;
        }
        uint32_t erase_len = (len + 4095UL) & ~4095UL;
        rc = FLASH_EEPROM_CMD(CMD_FLASH_ROM_ERASE, addr, 0, erase_len);
        mb->status = (rc == 0U) ? 0U : (0xEE020000UL | (rc & 0xFFFFUL));
        return;
    }

    if (cmd == 2U) {
        const uint32_t *buf = (const uint32_t *)DATA_BUF_ADDR;
        uint32_t h = fnv1a_words(buf, len >> 2);
        mb->computed_hash = h;
        if (h != mb->expected_hash) {
            mb->status = 0xEE030000UL;
            return;
        }
        uint32_t rc = FLASH_EEPROM_CMD(CMD_FLASH_ROM_WRITE, addr, (void *)DATA_BUF_ADDR, len);
        if (rc != 0U) {
            mb->status = 0xEE040000UL | (rc & 0xFFFFUL);
            return;
        }
        rc = FLASH_EEPROM_CMD(CMD_FLASH_ROM_VERIFY, addr, (void *)DATA_BUF_ADDR, len);
        if (rc != 0U) {
            mb->status = 0xEE050000UL | (rc & 0xFFFFUL);
            return;
        }
        mb->status = 0U;
        return;
    }

    if (cmd == 3U) {
        const uint32_t *flash_ptr = (const uint32_t *)addr;
        uint32_t h = fnv1a_words(flash_ptr, len >> 2);
        mb->computed_hash = h;
        mb->status = (h == mb->expected_hash) ? 0U : 0xEE060000UL;
        return;
    }

    mb->status = 0xEEFF0000UL;
}

#include "core/kv_store.h"
#include "math/fp_math.h"
#include "CH59x_common.h"
#include <string.h>

#define KV_PAGE_A_ADDR   0x0000u
#define KV_PAGE_B_ADDR   0x1000u
#define KV_BLOCK_SIZE    EEPROM_BLOCK_SIZE /* 4096 bytes */

typedef struct __attribute__((packed, aligned(4))) {
    uint32_t magic;
    uint16_t schema_ver;
    uint16_t payload_len;
    uint32_t seq;
    uint32_t crc32;
} kv_header_t;

typedef struct __attribute__((aligned(4))) {
    kv_header_t hdr;
    uint8_t     data[C2_KV_MAX_PAYLOAD_BYTES];
} kv_record_t;

static uint32_t s_last_seq  = 0;
static uint8_t  s_last_slot = 0; /* 0 = A, 1 = B */

static bool read_slot(uint32_t addr, uint32_t magic, uint16_t schema_ver, size_t expected_len, kv_record_t *rec) {
    size_t total = sizeof(kv_header_t) + expected_len;
    if (expected_len > C2_KV_MAX_PAYLOAD_BYTES) return false;
    EEPROM_READ(addr, rec, (uint32_t)total);
    if (rec->hdr.magic != magic) return false;
    if (rec->hdr.schema_ver != schema_ver) return false;
    if (rec->hdr.payload_len != expected_len) return false;
    uint32_t calc = c2_crc32(rec->data, expected_len);
    return (calc == rec->hdr.crc32);
}

bool c2_kv_load(uint32_t magic, uint16_t schema_ver, void *out_payload, size_t payload_len) {
    static kv_record_t rec_a;
    static kv_record_t rec_b;
    bool ok_a = read_slot(KV_PAGE_A_ADDR, magic, schema_ver, payload_len, &rec_a);
    bool ok_b = read_slot(KV_PAGE_B_ADDR, magic, schema_ver, payload_len, &rec_b);

    if (!ok_a && !ok_b) {
        s_last_seq  = 0;
        s_last_slot = 1;
        return false;
    }
    if (ok_a && (!ok_b || rec_a.hdr.seq >= rec_b.hdr.seq)) {
        memcpy(out_payload, rec_a.data, payload_len);
        s_last_seq  = rec_a.hdr.seq;
        s_last_slot = 0;
        return true;
    }
    memcpy(out_payload, rec_b.data, payload_len);
    s_last_seq  = rec_b.hdr.seq;
    s_last_slot = 1;
    return true;
}

bool c2_kv_save(uint32_t magic, uint16_t schema_ver, const void *payload, size_t payload_len) {
    if (payload_len > C2_KV_MAX_PAYLOAD_BYTES) return false;

    static kv_record_t rec;
    memset(&rec, 0xFF, sizeof(rec));
    rec.hdr.magic       = magic;
    rec.hdr.schema_ver  = schema_ver;
    rec.hdr.payload_len = (uint16_t)payload_len;
    rec.hdr.seq         = s_last_seq + 1u;
    memcpy(rec.data, payload, payload_len);
    rec.hdr.crc32       = c2_crc32(rec.data, payload_len);

    uint8_t  next_slot = (uint8_t)(s_last_slot ^ 1u);
    uint32_t addr      = (next_slot == 0u) ? KV_PAGE_A_ADDR : KV_PAGE_B_ADDR;
    uint32_t total_len = (uint32_t)((sizeof(kv_header_t) + payload_len + 3u) & ~3u);

    uint32_t irq_state;
    SYS_DisableAllIrq(&irq_state);
    uint8_t er = EEPROM_ERASE(addr, KV_BLOCK_SIZE);
    uint8_t wr = (er == 0) ? EEPROM_WRITE(addr, &rec, total_len) : 1u;
    SYS_RecoverIrq(irq_state);

    if (er == 0 && wr == 0) {
        s_last_seq  = rec.hdr.seq;
        s_last_slot = next_slot;
        return true;
    }
    return false;
}

bool c2_kv_erase_all(void) {
    uint32_t irq_state;
    SYS_DisableAllIrq(&irq_state);
    uint8_t e1 = EEPROM_ERASE(KV_PAGE_A_ADDR, KV_BLOCK_SIZE);
    uint8_t e2 = EEPROM_ERASE(KV_PAGE_B_ADDR, KV_BLOCK_SIZE);
    SYS_RecoverIrq(irq_state);
    s_last_seq = 0;
    return (e1 == 0 && e2 == 0);
}

#ifndef C2_KV_STORE_H
#define C2_KV_STORE_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Atomic ping-pong parameter storage in CH592 32 KB DataFlash (EEPROM).
 * Uses two 4 KB blocks at 0x0000 and 0x1000 (safe from BLE SNV at 0x7000..0x7FFF).
 * Every commit writes Magic + Schema Version + Monotonic Seq + CRC32, so a
 * power cut mid-write automatically falls back to the previous valid page.
 */

#define C2_KV_MAX_PAYLOAD_BYTES  512u

bool c2_kv_load(uint32_t magic, uint16_t schema_ver, void *out_payload, size_t payload_len);
bool c2_kv_save(uint32_t magic, uint16_t schema_ver, const void *payload, size_t payload_len);
bool c2_kv_erase_all(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_KV_STORE_H */

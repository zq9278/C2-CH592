#ifndef C2_CRSF_PROTOCOL_H
#define C2_CRSF_PROTOCOL_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CRSF_BAUDRATE            420000u
#define CRSF_SYNC_BYTE           0xC8u
#define CRSF_MAX_FRAME_LEN       64u
#define CRSF_TYPE_RC_CHANNELS    0x16u
#define CRSF_TYPE_LINK_STATS     0x14u
#define CRSF_TYPE_BATTERY        0x08u

typedef struct {
    uint8_t  buf[CRSF_MAX_FRAME_LEN];
    uint8_t  pos;
    uint8_t  expected_len;
    uint16_t ch_raw[16];     /* Raw CRSF 11-bit: 172..1811 (center 992) */
    uint8_t  lq_pct;
    int8_t   rssi_dbm;
    bool     has_new_rc;
} crsf_parser_t;

void    crsf_init(crsf_parser_t *p);
bool    crsf_feed_byte(crsf_parser_t *p, uint8_t byte);
int16_t crsf_ch_to_signed1000(uint16_t raw);
uint16_t crsf_ch_to_thr1000(uint16_t raw);

/* Build 12-byte CRSF battery telemetry frame (for external ELRS TX return) */
size_t  crsf_build_battery_frame(uint8_t out[12], uint16_t vbat_mv, uint8_t remain_pct);

#ifdef __cplusplus
}
#endif

#endif /* C2_CRSF_PROTOCOL_H */

#include "protocol/crsf_protocol.h"
#include "math/fp_math.h"
#include <string.h>

void crsf_init(crsf_parser_t *p) {
    memset(p, 0, sizeof(*p));
    for (int i = 0; i < 16; i++) p->ch_raw[i] = 992;
    p->ch_raw[2] = 172; /* Throttle low */
}

static void unpack_crsf_channels(const uint8_t *b, uint16_t ch[16]) {
    ch[0]  = (uint16_t)((b[0]       | b[1] << 8) & 0x07FFu);
    ch[1]  = (uint16_t)((b[1] >> 3  | b[2] << 5) & 0x07FFu);
    ch[2]  = (uint16_t)((b[2] >> 6  | b[3] << 2 | b[4] << 10) & 0x07FFu);
    ch[3]  = (uint16_t)((b[4] >> 1  | b[5] << 7) & 0x07FFu);
    ch[4]  = (uint16_t)((b[5] >> 4  | b[6] << 4) & 0x07FFu);
    ch[5]  = (uint16_t)((b[6] >> 7  | b[7] << 1 | b[8] << 9) & 0x07FFu);
    ch[6]  = (uint16_t)((b[8] >> 2  | b[9] << 6) & 0x07FFu);
    ch[7]  = (uint16_t)((b[9] >> 5  | b[10] << 3) & 0x07FFu);
    ch[8]  = (uint16_t)((b[11]      | b[12] << 8) & 0x07FFu);
    ch[9]  = (uint16_t)((b[12] >> 3 | b[13] << 5) & 0x07FFu);
    ch[10] = (uint16_t)((b[13] >> 6 | b[14] << 2 | b[15] << 10) & 0x07FFu);
    ch[11] = (uint16_t)((b[15] >> 1 | b[16] << 7) & 0x07FFu);
    ch[12] = (uint16_t)((b[16] >> 4 | b[17] << 4) & 0x07FFu);
    ch[13] = (uint16_t)((b[17] >> 7 | b[18] << 1 | b[19] << 9) & 0x07FFu);
    ch[14] = (uint16_t)((b[19] >> 2 | b[20] << 6) & 0x07FFu);
    ch[15] = (uint16_t)((b[20] >> 5 | b[21] << 3) & 0x07FFu);
}

bool crsf_feed_byte(crsf_parser_t *p, uint8_t byte) {
    if (p->pos == 0) {
        if (byte == CRSF_SYNC_BYTE || byte == 0xEEu) {
            p->buf[p->pos++] = byte;
        }
        return false;
    }
    if (p->pos == 1) {
        if (byte < 2u || byte > (CRSF_MAX_FRAME_LEN - 2u)) {
            p->pos = 0;
            return false;
        }
        p->buf[p->pos++] = byte;
        p->expected_len = (uint8_t)(byte + 2u);
        return false;
    }

    p->buf[p->pos++] = byte;
    if (p->pos < p->expected_len) {
        return false;
    }

    /* Full frame received: verify CRC8 DVB-S2 over [type .. payload] */
    uint8_t frame_len = p->buf[1];
    uint8_t crc_calc  = c2_crc8_dvb_s2(&p->buf[2], (size_t)(frame_len - 1u));
    uint8_t crc_rx    = p->buf[p->expected_len - 1u];
    p->pos = 0;
    if (crc_calc != crc_rx) {
        return false;
    }

    uint8_t type = p->buf[2];
    if (type == CRSF_TYPE_RC_CHANNELS && frame_len >= 24u) {
        unpack_crsf_channels(&p->buf[3], p->ch_raw);
        p->has_new_rc = true;
        return true;
    } else if (type == CRSF_TYPE_LINK_STATS && frame_len >= 12u) {
        p->rssi_dbm = (int8_t)(-(int8_t)p->buf[3]);
        p->lq_pct   = p->buf[5];
    }
    return false;
}

int16_t crsf_ch_to_signed1000(uint16_t raw) {
    return (int16_t)c2_map_i32((int32_t)raw, 172, 1811, -1000, 1000);
}

uint16_t crsf_ch_to_thr1000(uint16_t raw) {
    return (uint16_t)c2_map_i32((int32_t)raw, 172, 1811, 0, 1000);
}

size_t crsf_build_battery_frame(uint8_t out[12], uint16_t vbat_mv, uint8_t remain_pct) {
    uint16_t v_d10 = vbat_mv / 100u; /* 0.1 V LSB */
    out[0] = CRSF_SYNC_BYTE;
    out[1] = 10u; /* type + 8 payload + crc */
    out[2] = CRSF_TYPE_BATTERY;
    out[3] = (uint8_t)(v_d10 >> 8);
    out[4] = (uint8_t)(v_d10 & 0xFFu);
    out[5] = 0; out[6] = 0; /* current */
    out[7] = 0; out[8] = 0; out[9] = 0; /* capacity */
    out[10] = remain_pct;
    out[11] = c2_crc8_dvb_s2(&out[2], 9u);
    return 12u;
}

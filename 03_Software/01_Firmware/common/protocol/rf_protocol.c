#include "protocol/rf_protocol.h"
#include "math/fp_math.h"
#include <string.h>

static uint16_t norm_signed_to_u11(int16_t v) {
    /* Map -1000..+1000 -> 24..2024 (center 1024) */
    int32_t s = 1024 + C2_CLAMP(v, -1000, 1000);
    return (uint16_t)C2_CLAMP(s, 0, 2047);
}

static int16_t u11_to_norm_signed(uint16_t u) {
    int32_t v = (int32_t)u - 1024;
    return (int16_t)C2_CLAMP(v, -1000, 1000);
}

static uint16_t norm_thr_to_u11(uint16_t thr) {
    /* Map 0..1000 -> 0..2000 */
    uint32_t t = (uint32_t)C2_MIN(thr, 1000u) * 2u;
    return (uint16_t)t;
}

static uint16_t u11_to_norm_thr(uint16_t u) {
    return (uint16_t)C2_MIN((uint32_t)(u / 2u), 1000u);
}

void c2_rf_pack_rc(c2_rc_pkt_t *pkt, const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv) {
    c2_rf_pack_rc_power(pkt, cmd, rc_vbat_mv, 0);
}

void c2_rf_pack_rc_power(c2_rc_pkt_t *pkt, const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv, uint8_t code) {
    memset(pkt, 0, sizeof(*pkt));
    pkt->hdr     = (uint8_t)((C2_PROTO_VERSION << 4) | C2_PKT_TYPE_RC);
    pkt->seq     = cmd->seq;
    pkt->hop_idx = cmd->hop_idx & (C2_FHSS_NUM_CHANNELS - 1u);

    uint16_t c0 = norm_signed_to_u11(cmd->roll);
    uint16_t c1 = norm_signed_to_u11(cmd->pitch);
    uint16_t c2 = norm_signed_to_u11(cmd->yaw);
    uint16_t c3 = norm_thr_to_u11(cmd->throttle);

    /* Pack 4x11 bits into 6 bytes (LSB first) */
    pkt->ch_packed[0] = (uint8_t)(c0 & 0xFFu);
    pkt->ch_packed[1] = (uint8_t)((c0 >> 8) | ((c1 & 0x1Fu) << 3));
    pkt->ch_packed[2] = (uint8_t)((c1 >> 5) | ((c2 & 0x03u) << 6));
    pkt->ch_packed[3] = (uint8_t)((c2 >> 2) & 0xFFu);
    pkt->ch_packed[4] = (uint8_t)((c2 >> 10) | ((c3 & 0x7Fu) << 1));
    pkt->ch_packed[5] = (uint8_t)(((c3 >> 7) & 0x0Fu) | (code << 4));

    uint8_t f = 0;
    if (cmd->arm)           f |= C2_RC_FLAG_ARM;
    if (cmd->headless)      f |= C2_RC_FLAG_HEADLESS;
    f |= (uint8_t)(((uint8_t)cmd->mode & 0x03u) << C2_RC_FLAG_MODE_SHIFT);
    if (cmd->cal_level_req) f |= C2_RC_FLAG_CAL_LEVEL;
    if (cmd->finder_req)    f |= C2_RC_FLAG_FINDER;
    if ((cmd->seq & 0x03u) == 0u) f |= C2_RC_FLAG_ACK_REQ;
    pkt->flags          = f;
    pkt->led_mode       = (uint8_t)cmd->led_mode;
    pkt->trim_roll_d10  = cmd->trim_roll_d10;
    pkt->trim_pitch_d10 = cmd->trim_pitch_d10;
    pkt->rc_vbat_20mv   = (uint8_t)C2_MIN((uint32_t)(rc_vbat_mv / 20u), 255u);
    pkt->ack_lq = C2_RF_NO_ACK;
    c2_rf_seal_control(pkt);
}

void c2_rf_seal_control(c2_rc_pkt_t *pkt) {
    pkt->crc16 = c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

bool c2_rf_unpack_rc(const c2_rc_pkt_t *pkt, c2_rc_cmd_t *cmd) {
    if ((pkt->hdr >> 4) != C2_PROTO_VERSION) return false;
    if ((pkt->hdr & 0x0Fu) != C2_PKT_TYPE_RC) return false;
    uint16_t expected = c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
    if (pkt->crc16 != expected) return false;

    if (pkt->hop_idx >= 16 || !c2_rf_mask_valid(pkt->avoid) ||
        (pkt->ack_lq > 100 && pkt->ack_lq != C2_RF_NO_ACK)) return false;
    const uint8_t *p = pkt->ch_packed;
    uint16_t c0 = (uint16_t)(p[0] | ((uint16_t)(p[1] & 0x07u) << 8));
    uint16_t c1 = (uint16_t)((p[1] >> 3) | ((uint16_t)(p[2] & 0x3Fu) << 5));
    uint16_t c2 = (uint16_t)((p[2] >> 6) | ((uint16_t)p[3] << 2) | ((uint16_t)(p[4] & 0x01u) << 10));
    uint16_t c3 = (uint16_t)((p[4] >> 1) | ((uint16_t)(p[5] & 0x0Fu) << 7));

    cmd->roll           = u11_to_norm_signed(c0);
    cmd->pitch          = u11_to_norm_signed(c1);
    cmd->yaw            = u11_to_norm_signed(c2);
    cmd->throttle       = u11_to_norm_thr(c3);
    cmd->arm            = (pkt->flags & C2_RC_FLAG_ARM) != 0;
    cmd->headless       = (pkt->flags & C2_RC_FLAG_HEADLESS) != 0;
    uint8_t m           = (pkt->flags & C2_RC_FLAG_MODE_MASK) >> C2_RC_FLAG_MODE_SHIFT;
    cmd->mode           = (m < C2_MODE_COUNT) ? (c2_flight_mode_t)m : C2_MODE_ANGLE_LOW;
    cmd->led_mode       = (pkt->led_mode < C2_LED_MODE_COUNT) ? (c2_led_mode_t)pkt->led_mode : C2_LED_MODE_STATUS;
    cmd->cal_level_req  = (pkt->flags & C2_RC_FLAG_CAL_LEVEL) != 0;
    cmd->finder_req     = (pkt->flags & C2_RC_FLAG_FINDER) != 0;
    cmd->trim_roll_d10  = pkt->trim_roll_d10;
    cmd->trim_pitch_d10 = pkt->trim_pitch_d10;
    cmd->seq            = pkt->seq;
    cmd->hop_idx        = pkt->hop_idx & (C2_FHSS_NUM_CHANNELS - 1u);
    return true;
}

/* A different type keeps a legacy flight/LED mode from ever being a command. */
void c2_rf_pack_power_ack(c2_telem_pkt_t *pkt, uint8_t code) {
    pkt->hdr = (C2_PROTO_VERSION << 4) | C2_PKT_TYPE_POWER_ACK;
    pkt->active_mode = code;
    pkt->crc16 = c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

bool c2_rf_verify_power_ack(const c2_telem_pkt_t *pkt) {
    return pkt->hdr == ((C2_PROTO_VERSION << 4) | C2_PKT_TYPE_POWER_ACK)
        && pkt->fc_state == C2_FC_STATE_DISARMED
        && pkt->crc16 == c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

void c2_rf_pack_telem(c2_telem_pkt_t *pkt) {
    pkt->hdr   = (uint8_t)((C2_PROTO_VERSION << 4) | C2_PKT_TYPE_TELEM_ACK);
    pkt->crc16 = c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

bool c2_rf_verify_telem(const c2_telem_pkt_t *pkt) {
    if ((pkt->hdr >> 4) != C2_PROTO_VERSION) return false;
    if ((pkt->hdr & 0x0Fu) != C2_PKT_TYPE_TELEM_ACK) return false;
    return pkt->crc16 == c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

void c2_rf_pack_bind(c2_bind_pkt_t *pkt, uint8_t type, uint32_t access_addr, uint16_t fhss_seed, uint16_t rc_uid) {
    pkt->hdr         = (uint8_t)((C2_PROTO_VERSION << 4) | (type & 0x0Fu));
    pkt->reserved    = 0;
    pkt->access_addr = access_addr;
    pkt->fhss_seed   = fhss_seed;
    pkt->rc_uid      = rc_uid;
    pkt->crc16       = c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

bool c2_rf_verify_bind(const c2_bind_pkt_t *pkt, uint8_t expected_type) {
    if ((pkt->hdr >> 4) != C2_PROTO_VERSION) return false;
    if ((pkt->hdr & 0x0Fu) != (expected_type & 0x0Fu)) return false;
    return pkt->crc16 == c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

void c2_rf_build_hop_table(uint16_t seed, uint8_t out_channels[C2_FHSS_NUM_CHANNELS]) {
    /* 16 well-spaced BLE data channels (0..36) avoiding BLE adv channels 37/38/39 */
    static const uint8_t base_pool[C2_FHSS_NUM_CHANNELS] = {
        1, 4, 7, 10, 13, 16, 19, 21, 23, 25, 27, 29, 31, 33, 35, 36
    };
    memcpy(out_channels, base_pool, C2_FHSS_NUM_CHANNELS);
    /* Deterministic Fisher-Yates shuffle using LCG from seed */
    uint32_t st = ((uint32_t)seed << 16) ^ 0xA53C19D7u;
    for (int i = C2_FHSS_NUM_CHANNELS - 1; i > 0; i--) {
        st = st * 1664525u + 1013904223u;
        int j = (int)((st >> 16) % (uint32_t)(i + 1));
        uint8_t tmp = out_channels[i];
        out_channels[i] = out_channels[j];
        out_channels[j] = tmp;
    }
}

uint32_t c2_rf_derive_access_addr(const uint8_t mac[6]) {
    uint32_t h = c2_crc32(mac, 6);
    /* Enforce WCH RF_PHY access address rules: avoid 0x55555555/0xAAAAAAAA and >5 consecutive identical bits */
    h = (h & 0x0FFFFFFFu) | 0x40000000u;
    if (h == 0x55555555u || h == 0xAAAAAAAAu || h == 0x8E89BED6u || h == C2_BIND_ACCESS_ADDR) {
        h ^= 0x2491683Bu;
    }
    /* Ensure alternating nibble boundaries to prevent long runs of 0s or 1s */
    h = (h & ~0x00030003u) | 0x00020001u;
    return h;
}

void c2_rf_pack_cal(c2_cal_pkt_t *pkt, uint8_t hop) {
    pkt->hdr = (C2_PROTO_VERSION << 4) | C2_PKT_TYPE_STICK_CAL;
    pkt->hop_idx = hop;
    pkt->crc16 = c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

bool c2_rf_verify_cal(const c2_cal_pkt_t *pkt) {
    return pkt->hdr == ((C2_PROTO_VERSION << 4) | C2_PKT_TYPE_STICK_CAL)
        && pkt->hop_idx < C2_FHSS_NUM_CHANNELS
        && pkt->phase <= C2_CAL_WRITE_ERROR
        && pkt->crc16 == c2_crc16_ccitt((const uint8_t *)pkt, sizeof(*pkt) - 2u);
}

/* Leave at least twelve usable frequencies. Both ends reconstruct each
 * slot directly from (sequence, nominal hop, map), even after a missed ACK. */
bool c2_rf_mask_valid(uint16_t mask) {
    for (unsigned n=0; mask && n<4; ++n) mask &= mask-1u;
    return mask == 0;
}

uint8_t c2_rf_primary(uint8_t hop, uint8_t seq, uint16_t mask) {
    hop &= 15u;
    /* Probe each excluded channel once every four sweeps, staggered. */
    if (!(mask & (1u<<hop)) || (((seq>>4) + hop) & 3u) == 0) return hop;
    uint8_t i = (hop + 1u + (seq>>4)) & 15u;
    for (unsigned n=0; n<16; ++n, i=(i+5u)&15u)
        if (!(mask & (1u<<i))) return i;
    return hop;
}

/* Vary the backup on every 16-slot sweep. Fixed pairs can otherwise
 * repeatedly collide with the same two interferers. Both ends use the
 * original sequence, including across a lost telemetry response. */
uint8_t c2_rf_backup(const uint8_t *table, uint8_t primary, uint16_t mask, uint8_t seq) {
    uint8_t best = primary, distance = 0;
    for (unsigned n=0; n<16; ++n) {
        uint8_t i = (primary + 7u + 5u*(seq>>4) + 7u*n)&15u;
        if (i == primary || (mask & (1u<<i))) continue;
        int delta = (int)table[i] - table[primary];
        unsigned d = delta < 0 ? -delta : delta;
        if (d >= 12u) return i;
        if (d > distance) { best = i; distance = d; }
    }
    return best;
}

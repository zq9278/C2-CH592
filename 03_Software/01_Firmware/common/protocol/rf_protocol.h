#ifndef C2_RF_PROTOCOL_H
#define C2_RF_PROTOCOL_H

#include "c2_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define C2_PROTO_VERSION          0x03u

/* Packet types (low nibble of hdr) */
#define C2_PKT_TYPE_RC            0x01u
#define C2_PKT_TYPE_BIND_REQ      0x02u
#define C2_PKT_TYPE_STICK_CAL     0x04u
#define C2_PKT_TYPE_CMD           0x03u
#define C2_PKT_TYPE_POWER_ACK     0x0Au
#define C2_PKT_TYPE_TELEM_ACK     0x08u
#define C2_PKT_TYPE_BIND_ACK      0x09u

/* Public binding RF parameters (shared channel & access address during bind) */
#define C2_BIND_ACCESS_ADDR       0x71764129u
#define C2_BIND_RF_CHANNEL        2u    /* 2404 MHz */
#define C2_FHSS_NUM_CHANNELS      16u
#define C2_RF_PACKET_RATE_HZ      200u
/* Build both boards at the same rate. The 1M bench uses a longer TX
 * quiet period to cover the last byte of the packet and ACK turnaround. */
#define C2_AIR_MBPS               1
#if C2_AIR_MBPS == 1
#define C2_AIR_PHY                LLE_MODE_PHY_1M
#define C2_TX_QUIET_US            660u
#elif C2_AIR_MBPS == 2
#define C2_AIR_PHY                LLE_MODE_PHY_2M
#define C2_TX_QUIET_US            440u
#else
#error Unsupported radio rate
#endif
#define C2_RF_PERIOD_US           5000u

/* The retry window is inside the original 5 ms slot. */
#define C2_RETRY_US               2450u
#define C2_RETRY_END_US           2750u
#define C2_RF_LOSS_US             300000u
#define C2_RC_FLAG_RETRY          (1u << 6)
#define C2_RF_NO_ACK              255u

/* Uplink RC flags bitmask */
#define C2_RC_FLAG_ARM            (1u << 0)
#define C2_RC_FLAG_HEADLESS       (1u << 1)
#define C2_RC_FLAG_MODE_MASK      (3u << 2)
#define C2_RC_FLAG_MODE_SHIFT     2u
#define C2_RC_FLAG_CAL_LEVEL      (1u << 4)
#define C2_RC_FLAG_FINDER         (1u << 5)
#define C2_RC_FLAG_ACK_REQ        (1u << 7)

/* Status only. Never decode as RC or count toward link_alive. */
enum {
    C2_CAL_CENTER, C2_CAL_SWEEP, C2_CAL_RETURN, C2_CAL_READY,
    C2_CAL_SAVED, C2_CAL_WRITE_ERROR
};
typedef struct {
    uint8_t hdr, hop_idx, phase, complete_mask;
    uint8_t center_count, arm_switch;
    uint16_t raw[4], low[4], high[4];
    uint16_t crc16;
} c2_cal_pkt_t;
C2_STATIC_ASSERT(sizeof(c2_cal_pkt_t) == 32, "calibration status size");
void c2_rf_pack_cal(c2_cal_pkt_t *pkt, uint8_t hop);
bool c2_rf_verify_cal(const c2_cal_pkt_t *pkt);

/* Packed 24-byte Uplink RC Frame (RC -> FC, 200 Hz) */
typedef struct __attribute__((packed)) {
    uint8_t  hdr;            /* [7:4]=ver, [3:0]=type */
    uint8_t  seq;            /* Rolling frame sequence */
    uint8_t  hop_idx;        /* Current FHSS index 0..15 */
    uint8_t  ch_packed[6];   /* 4x11-bit: Roll, Pitch, Yaw, Thr (0..2047) + 4-bit aux */
    uint8_t  flags;          /* C2_RC_FLAG_* */
    uint8_t  led_mode;       /* c2_led_mode_t */
    int8_t   trim_roll_d10;  /* Roll trim in 0.1 deg (-127..+127) */
    int8_t   trim_pitch_d10; /* Pitch trim in 0.1 deg (-127..+127) */
    uint8_t  rc_vbat_20mv;   /* Remote 1S VBAT / 20mV (e.g., 210 = 4.20V) */
    uint16_t avoid;          /* Applied mask indexed by shuffled hop position */
    uint32_t retries;        /* Retry attempts since remote boot */
    int8_t   ack_rssi;
    uint8_t  ack_lq;         /* 255 when no valid return path */
    uint16_t crc16;
} c2_rc_pkt_t;
C2_STATIC_ASSERT(sizeof(c2_rc_pkt_t) == 24, "c2_rc_pkt_t must be 24 bytes");

/* Packed 14-byte Downlink Telemetry ACK Frame (FC -> RC, piggybacked in LLE_MODE_AUTO) */
typedef struct __attribute__((packed)) {
    uint8_t  hdr;            /* [7:4]=ver, [3:0]=C2_PKT_TYPE_TELEM_ACK */
    uint8_t  ack_seq;        /* Echoed RC seq */
    uint16_t vbat_mv;        /* 2S VBAT in mV (e.g., 7850) */
    uint8_t  fc_state;       /* c2_fc_state_t */
    uint8_t  fault_mask;     /* C2_FAULT_* */
    uint8_t  fc_lq_pct;      /* FC-measured link quality 0..100 */
    int8_t   roll_deg;       /* Attitude roll in deg (-90..+90) */
    int8_t   pitch_deg;      /* Attitude pitch in deg (-90..+90) */
    uint8_t  active_mode;    /* Active flight_mode | (led_mode << 4) */
    uint16_t avoid;          /* FC requests a full map, never an incremental toggle */
    uint16_t crc16;
} c2_telem_pkt_t;
C2_STATIC_ASSERT(sizeof(c2_telem_pkt_t) == 14, "c2_telem_pkt_t must be 14 bytes");

/* Packed 12-byte Bind Request / Bind ACK Frame */
typedef struct __attribute__((packed)) {
    uint8_t  hdr;            /* [7:4]=ver, [3:0]=BIND_REQ or BIND_ACK */
    uint8_t  reserved;
    uint32_t access_addr;    /* Assigned 32-bit RF access address (in BIND_ACK) */
    uint16_t fhss_seed;      /* Assigned FHSS hop seed (in BIND_ACK) */
    uint16_t rc_uid;         /* Remote unique short ID */
    uint16_t crc16;
} c2_bind_pkt_t;
C2_STATIC_ASSERT(sizeof(c2_bind_pkt_t) == 12, "c2_bind_pkt_t must be 12 bytes");

/* Unpacked normalized RC command */
typedef struct {
    int16_t  roll;           /* -1000 .. +1000 */
    int16_t  pitch;          /* -1000 .. +1000 */
    int16_t  yaw;            /* -1000 .. +1000 */
    uint16_t throttle;       /* 0 .. 1000 */
    bool     arm;
    bool     headless;
    c2_flight_mode_t mode;
    c2_led_mode_t    led_mode;
    bool     cal_level_req;
    bool     finder_req;
    int8_t   trim_roll_d10;
    int8_t   trim_pitch_d10;
    uint8_t  seq;
    uint8_t  hop_idx;
} c2_rc_cmd_t;

bool c2_rf_mask_valid(uint16_t mask);
uint8_t c2_rf_primary(uint8_t hop, uint8_t seq, uint16_t mask);
uint8_t c2_rf_backup(const uint8_t *table, uint8_t primary, uint16_t mask, uint8_t seq);
void c2_rf_seal_control(c2_rc_pkt_t *pkt);

/* Pack/unpack RC control packet */
void c2_rf_pack_rc(c2_rc_pkt_t *pkt, const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv);
void c2_rf_pack_rc_power(c2_rc_pkt_t *pkt, const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv, uint8_t code);
bool c2_rf_unpack_rc(const c2_rc_pkt_t *pkt, c2_rc_cmd_t *cmd);

/* Pack/validate telemetry ACK packet */
void c2_rf_pack_power_ack(c2_telem_pkt_t *pkt, uint8_t code);
bool c2_rf_verify_power_ack(const c2_telem_pkt_t *pkt);
void c2_rf_pack_telem(c2_telem_pkt_t *pkt);
bool c2_rf_verify_telem(const c2_telem_pkt_t *pkt);

/* Pack/validate bind packet */
void c2_rf_pack_bind(c2_bind_pkt_t *pkt, uint8_t type, uint32_t access_addr, uint16_t fhss_seed, uint16_t rc_uid);
bool c2_rf_verify_bind(const c2_bind_pkt_t *pkt, uint8_t expected_type);

/* Generate deterministic 16-channel FHSS table (BLE PHY channels 0..36) from seed */
void c2_rf_build_hop_table(uint16_t seed, uint8_t out_channels[C2_FHSS_NUM_CHANNELS]);

/* Derive a WCH-safe 32-bit RF access address from 6-byte chip MAC */
uint32_t c2_rf_derive_access_addr(const uint8_t mac[6]);

#ifdef __cplusplus
}
#endif

#endif /* C2_RF_PROTOCOL_H */

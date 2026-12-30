#ifndef C2_RX_MANAGER_H
#define C2_RX_MANAGER_H

#include "c2_types.h"
#include "protocol/rf_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Per-channel first-attempt statistics. CRC counts include failed retries. */
typedef struct {
    uint16_t ok, missed, crc;
    uint8_t trials, bad;
} rf_channel_t;

typedef struct {
    rf_channel_t ch[16];
    uint32_t retries, recovered, longest_us, interval_us, outages, changes, warnings, levels;
    uint16_t requested, applied;
    int8_t return_rssi;
    uint8_t return_lq, stage;
} rf_diag_t;

typedef struct {
    rf_diag_t radio;
    c2_rc_cmd_t raw;          /* Latest unpacked RC frame */
    c2_rc_cmd_t smooth;       /* Smoothed setpoint for 800 Hz flight loop */
    c2_cal_pkt_t calibration;
    uint32_t    last_cal_us;
    uint32_t    last_rx_us;
    uint8_t     lq_pct;       /* Link quality 0..100% */
    int8_t      rssi_dbm;
    bool        link_alive;
    bool        using_crsf;   /* true = external ELRS on UART1; false = built-in CH592 RF_PHY */
    bool        bind_mode;
    uint8_t     dbg_cfg_rc;
    uint8_t     dbg_rx_rc;
    uint32_t    dbg_cb_ok;
    uint32_t    dbg_cb_crc;
    uint32_t    dbg_cb_tx;
    uint32_t    rx_start_errors;
    uint32_t    ack_timeouts;
    uint32_t    missed_slots;
    uint32_t    duplicates;
    int8_t      dbg_last_rssi;
    uint8_t     dbg_last_len;
    uint8_t     dbg_last_hdr;
    uint8_t     dbg_last_rsr;
    uint8_t     dbg_raw[16];
    uint8_t     fc_power;     /* Latest successful SDK setting, zero if unknown */
    uint8_t     rc_power;     /* From the last verified RC frame */
} rx_status_t;

void rx_mgr_init(void);
void rx_mgr_start_bind(void);
void rx_mgr_set_outputs_active(bool active);
void rx_mgr_poll(uint32_t now_us);
void rx_mgr_smooth_step(float dt_s);
void rx_mgr_update_telemetry(uint16_t vbat_mv,
                             c2_fc_state_t state,
                             uint8_t fault_mask,
                             int8_t roll_deg,
                             int8_t pitch_deg,
                             uint8_t active_mode);
const rx_status_t *rx_mgr_get(void);
uint8_t rx_mgr_channel(unsigned index);
void rx_mgr_guard_command(c2_rc_cmd_t *cmd, uint32_t age_us);

#ifdef __cplusplus
}
#endif

#endif /* C2_RX_MANAGER_H */

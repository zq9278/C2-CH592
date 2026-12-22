#ifndef C2_RX_MANAGER_H
#define C2_RX_MANAGER_H

#include "c2_types.h"
#include "protocol/rf_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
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
} rx_status_t;

void rx_mgr_init(void);
void rx_mgr_start_bind(void);
void rx_mgr_poll(uint32_t now_us);
void rx_mgr_smooth_step(float dt_s);
void rx_mgr_update_telemetry(uint16_t vbat_mv,
                             c2_fc_state_t state,
                             uint8_t fault_mask,
                             int8_t roll_deg,
                             int8_t pitch_deg,
                             uint8_t active_mode);
const rx_status_t *rx_mgr_get(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_RX_MANAGER_H */

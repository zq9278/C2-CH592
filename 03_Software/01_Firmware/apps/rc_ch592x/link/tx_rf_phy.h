#ifndef C2_RC_TX_RF_PHY_H
#define C2_RC_TX_RF_PHY_H

#include "c2_types.h"
#include "protocol/rf_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool          linked;
    bool          bind_mode;
    bool          bind_just_ok;
    uint8_t       lq_pct;
    int8_t        rssi_dbm;
    c2_telem_pkt_t telem;
    uint32_t      last_telem_ms;
    bool          power_restart;
} rc_rf_status_t;

void rc_rf_init(bool start_in_bind_mode);
void rc_rf_send_cal(const c2_cal_pkt_t *status);
void rc_rf_send_200hz(const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv, uint32_t now_ms);
void rc_rf_poll(uint32_t now_ms);
void rc_rf_sync_slots(uint32_t now_us, uint32_t *last_slot_us);
void rc_rf_flight(bool active);
bool rc_rf_take_bind_ok(void);
const rc_rf_status_t *rc_rf_get_status(void);

#ifdef __cplusplus
}
#endif

#endif /* C2_RC_TX_RF_PHY_H */

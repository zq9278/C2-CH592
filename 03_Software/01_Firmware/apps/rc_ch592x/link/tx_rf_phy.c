#include "link/tx_rf_phy.h"
#include "rc_config.h"
#include "protocol/rf_power.h"
#include "ch592_core.h"
#include <string.h>

#define RC_LINK_LOST_TIMEOUT_MS  (C2_RF_LOSS_US / 1000u)

/* Leave interrupts enabled but avoid flash and peripheral traffic while
 * the PHY ramps up and transmits the packet. Bound the quiet window
 * using the low word of the 60 MHz free-running counter. */
__HIGH_CODE
static __attribute__((noinline)) void rc_tx_quiet(void) {
    volatile uint32_t *ticks = (volatile uint32_t *)&SysTick->CNT;
    uint32_t start = *ticks;
    while ((uint32_t)(*ticks - start) < C2_TX_QUIET_US * 60u) __nop();
}


static rc_rf_status_t s_rf;
static uint8_t s_power, s_pending_power;
static _Alignas(4) c2_rc_pkt_t s_control_pkt;
static uint16_t s_avoid;
static uint32_t s_retries;
static uint8_t s_primary;
static uint32_t s_tx_start_us;
static bool s_retry_pending;
static uint8_t s_high_confirmations, s_last_high_seq;
static uint32_t s_last_high_ms;
static uint8_t        s_hop_table[C2_FHSS_NUM_CHANNELS];
static uint8_t        s_hop_idx   = 0;
static uint8_t        s_tx_seq    = 0;
static uint8_t        s_bind_ticks;
static uint32_t       s_lq_win_ms = 0;
static uint16_t       s_ack_cnt   = 0;
static uint16_t       s_tx_cnt    = 0;

static volatile bool    s_rx_ack_ready = false;
static volatile uint8_t s_rx_ack_len   = 0;
static volatile int8_t  s_rx_ack_rssi  = -100;
static uint8_t          s_rx_ack_buf[32];

/* After a blocking SDK maintenance event the FC has already advanced
 * by elapsed slots. Skip expired commands on the same 5 ms grid. */
void rc_rf_sync_slots(uint32_t now_us, uint32_t *last_slot_us) {
    uint32_t elapsed = now_us - *last_slot_us;
    if (s_rf.bind_mode || elapsed < C2_RF_PERIOD_US + 700u) return;
    uint32_t skip = (elapsed-700u) / C2_RF_PERIOD_US;
    *last_slot_us += skip * C2_RF_PERIOD_US;
    s_hop_idx = (s_hop_idx + skip) & 15u;
    s_tx_seq = (uint8_t)(s_tx_seq + skip);
    s_retry_pending = false;
    s_pending_power = s_high_confirmations = 0;
}

/* Match the FC policy. Defer only the blocking calibration event during
 * flight. Restore its remaining deadline instead of resetting its period. */
void rc_rf_flight(bool active) {
#if BLE_CALIBRATION_ENABLE
    static bool paused;
    static uint32_t at;
    static tmosTimer left;
    if (active == paused) return;
    uint32_t now = TMOS_GetSystemClock();
    if (active) {
        at = now;
        left = tmos_get_task_timer(halTaskID, HAL_REG_INIT_EVENT);
        tmos_stop_task(halTaskID, HAL_REG_INIT_EVENT);
        tmos_clear_event(halTaskID, HAL_REG_INIT_EVENT);
        paused = true;
    } else {
        uint32_t elapsed = now - at;
        tmosTimer delay = elapsed < left ? left - elapsed : 1u;
        if (tmos_start_task(halTaskID, HAL_REG_INIT_EVENT, delay)) paused = false;
    }
#else
    C2_UNUSED(active);
#endif
}

static void rc_rf_callback(uint8_t sta, uint8_t crc, uint8_t *rxBuf) {
    if (sta == TX_MODE_RX_DATA && crc == 0 && rxBuf != NULL) {
        uint8_t len = rxBuf[1];
        if (len <= sizeof(s_rx_ack_buf)) {
            s_rx_ack_rssi = (int8_t)rxBuf[0];
            s_rx_ack_len  = len;
            for (uint8_t i = 0; i < len; i++) {
                s_rx_ack_buf[i] = rxBuf[i + 2u];
            }
            s_rx_ack_ready = true;
        }
    }
}

static void rc_rf_apply_config(uint32_t access_addr) {
    s_avoid = 0;
    s_retry_pending = false;
    RF_Shut();
    rfConfig_t cfg;
    tmos_memset(&cfg, 0, sizeof(cfg));
    cfg.accessAddress = access_addr;
    cfg.CRCInit       = 0x555555u;
    cfg.Channel       = s_rf.bind_mode ? C2_BIND_RF_CHANNEL : s_hop_table[0];
    cfg.LLEMode       = LLE_MODE_AUTO | C2_AIR_PHY;
    cfg.rfStatusCB    = rc_rf_callback;
    cfg.RxMaxlen      = 64;
    cfg.HeartPeriod   = 4;
    uint8_t err = c2_core_rf_config(&cfg);
    s_pending_power = s_high_confirmations = 0;
    s_rf.power_restart = false;
    if (err) s_power = 0;
    else if (c2_core_rf_high_active()) s_power = C2_PWR_HIGH;
    else if (s_power == C2_PWR_HIGH) s_power = 0;
}

void rc_rf_init(bool start_in_bind_mode) {
    memset(&s_rf, 0, sizeof(s_rf));
    s_rf.bind_mode = start_in_bind_mode || (g_rc_cfg.rf_bound == 0u);
    s_hop_idx      = 0;
    s_tx_seq       = 0;
    s_bind_ticks   = 0;
    s_ack_cnt      = 0;
    s_tx_cnt       = 0;
    s_rx_ack_ready = false;
    s_lq_win_ms    = c2_millis();

    if (!s_rf.bind_mode) {
        c2_rf_build_hop_table(g_rc_cfg.rf_fhss_seed, s_hop_table);
        rc_rf_apply_config(g_rc_cfg.rf_access_addr);
    } else {
        rc_rf_apply_config(C2_BIND_ACCESS_ADDR);
    }
}

void rc_rf_send_cal(const c2_cal_pkt_t *status) {
    if (s_rf.bind_mode || !g_rc_cfg.rf_bound) return;
    s_retry_pending = false;
    static c2_cal_pkt_t pkt;
    RF_Shut();
    pkt = *status;
    c2_rf_pack_cal(&pkt, s_hop_idx);
    RF_SetChannel(s_hop_table[s_hop_idx]);
    RF_Tx((uint8_t *)&pkt, sizeof(pkt), 0xFF, 0xFF);
    rc_tx_quiet();
    s_hop_idx = (s_hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u);
}

void rc_rf_send_200hz(const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv, uint32_t now_ms) {
    /* Keep 20 Hz even across sequence rollover and leave the ACK window open. */
    if (s_rf.bind_mode && ++s_bind_ticks < 10u) return;
    RF_Shut();
    if (s_rf.bind_mode) {
        s_bind_ticks = 0;
        static c2_bind_pkt_t bp;
        c2_rf_pack_bind(&bp, C2_PKT_TYPE_BIND_REQ, 0u, 0u, g_rc_cfg.rc_uid);
        RF_SetChannel(C2_BIND_RF_CHANNEL);
        RF_Tx((uint8_t *)&bp, sizeof(bp), 0xFF, 0xFF);
        rc_tx_quiet();
        return;
    }

    c2_rc_cmd_t frame_cmd = *cmd;
    frame_cmd.seq     = ++s_tx_seq;
    frame_cmd.hop_idx = s_hop_idx;

    s_retry_pending = false;
    /* Only consecutive, distinct, recent ACKs while locked can request
     * reinitialization. Never loop on a failed boot PA check (s_power==0). */
    s_rf.power_restart = false;
    if (s_pending_power && !cmd->arm && cmd->throttle <= 50u &&
        now_ms - s_rf.last_telem_ms < 25u && s_pending_power != s_power) {
        if (s_pending_power == C2_PWR_HIGH && s_power) {
            uint8_t seq = s_rf.telem.ack_seq;
            if (now_ms - s_last_high_ms > 25u || (uint8_t)(seq - s_last_high_seq) != 1u)
                s_high_confirmations = 0;
            s_last_high_seq = seq;
            s_last_high_ms = now_ms;
            if (++s_high_confirmations >= 6u) {
                s_high_confirmations = 0;
                s_rf.power_restart = true;
            }
        } else {
            s_high_confirmations = 0;
            if (c2_power_apply(s_pending_power)) s_power = s_pending_power;
        }
    } else s_high_confirmations = 0;
    s_pending_power = 0;
    c2_rf_pack_rc_power(&s_control_pkt, &frame_cmd, rc_vbat_mv, s_power);

    s_control_pkt.avoid = s_avoid;
    s_control_pkt.retries = s_retries;
    s_control_pkt.ack_rssi = s_rf.rssi_dbm;
    s_control_pkt.ack_lq = s_rf.linked ? s_rf.lq_pct : C2_RF_NO_ACK;
    c2_rf_seal_control(&s_control_pkt);
    s_primary = c2_rf_primary(s_hop_idx, frame_cmd.seq, s_avoid);
    RF_SetChannel(s_hop_table[s_primary]);
    s_tx_start_us = c2_micros();
    RF_Tx((uint8_t *)&s_control_pkt, sizeof(s_control_pkt), 0xFF, 0xFF);
    rc_tx_quiet();
    s_retry_pending = true;

    s_hop_idx = (uint8_t)((s_hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u));
    s_tx_cnt++;
}

/* The HMI runs at 50 Hz while RF is polled every main loop iteration. */
bool rc_rf_take_bind_ok(void) {
    bool ok = s_rf.bind_just_ok;
    s_rf.bind_just_ok = false;
    return ok;
}

void rc_rf_poll(uint32_t now_ms) {
    if (s_rx_ack_ready) {
        s_rx_ack_ready = false;
        if (s_rf.bind_mode && s_rx_ack_len == sizeof(c2_bind_pkt_t)) {
            c2_bind_pkt_t ack;
            memcpy(&ack, s_rx_ack_buf, sizeof(ack));
            /* Only accept an ACK addressed to THIS remote (multi-device safe) */
            if (c2_rf_verify_bind(&ack, C2_PKT_TYPE_BIND_ACK) &&
                ack.rc_uid == g_rc_cfg.rc_uid && ack.access_addr != 0u) {
                g_rc_cfg.rf_bound       = 1u;
                g_rc_cfg.rf_access_addr = ack.access_addr;
                g_rc_cfg.rf_fhss_seed   = ack.fhss_seed;
                rc_config_save();

                s_rf.bind_mode    = false;
                s_rf.bind_just_ok = true;
                s_hop_idx         = 0;
                c2_rf_build_hop_table(g_rc_cfg.rf_fhss_seed, s_hop_table);
                rc_rf_apply_config(g_rc_cfg.rf_access_addr);
            }
        } else if (!s_rf.bind_mode && s_rx_ack_len == sizeof(c2_telem_pkt_t)) {
            c2_telem_pkt_t telem;
            memcpy(&telem, s_rx_ack_buf, sizeof(telem));
            bool power_ack = c2_rf_verify_power_ack(&telem) && c2_power_valid(telem.active_mode)
                          && (uint8_t)(s_tx_seq - telem.ack_seq) <= 6u;
            if ((power_ack || c2_rf_verify_telem(&telem)) && c2_rf_mask_valid(telem.avoid)) {
                s_avoid = telem.avoid;
                s_retry_pending = false;
                if (power_ack) {
                    s_pending_power = telem.active_mode;
                    telem.active_mode = s_rf.telem.active_mode;
                }
                s_rf.telem         = telem;
                s_rf.rssi_dbm      = s_rx_ack_rssi;
                s_rf.last_telem_ms = now_ms;
                s_rf.linked = true;
                s_ack_cnt++;
            }
        }
    }

    /* Retry once on the backup frequency. Keep the original timestamp,
     * sequence, map, command and LQ denominator. Never carry into a new slot. */
    if (s_retry_pending) {
        uint32_t age = c2_micros() - s_tx_start_us;
        if (age >= C2_RETRY_US) {
            s_retry_pending = false;
            if (age < C2_RETRY_END_US && !s_rx_ack_ready) {
                RF_Shut();
                uint8_t backup = c2_rf_backup(s_hop_table, s_primary, s_control_pkt.avoid, s_control_pkt.seq);
                s_control_pkt.flags |= C2_RC_FLAG_RETRY;
                s_control_pkt.retries = ++s_retries;
                c2_rf_seal_control(&s_control_pkt);
                RF_SetChannel(s_hop_table[backup]);
                RF_Tx((uint8_t *)&s_control_pkt, sizeof(s_control_pkt), 0xFF, 0xFF);
                rc_tx_quiet();
            }
        }
    }

    if ((now_ms - s_lq_win_ms) >= 500u) {
        if (s_tx_cnt > 0u) {
            uint32_t pct = ((uint32_t)s_ack_cnt * 100u) / s_tx_cnt;
            s_rf.lq_pct = (uint8_t)C2_MIN(pct, 100u);
        } else {
            s_rf.lq_pct = 0u;
        }
        s_ack_cnt   = 0;
        s_tx_cnt    = 0;
        s_lq_win_ms = now_ms;
    }

    if (s_rf.bind_mode || now_ms - s_rf.last_telem_ms >= RC_LINK_LOST_TIMEOUT_MS) {
        s_avoid = 0;
        s_rf.linked = false;
        s_rf.lq_pct = 0;
    }
}

const rc_rf_status_t *rc_rf_get_status(void) {
    return &s_rf;
}

#include "link/tx_rf_phy.h"
#include "rc_config.h"
#include "ch592_core.h"
#include <string.h>

#define RC_LINK_LOST_TIMEOUT_MS  500u

static rc_rf_status_t s_rf;
static uint8_t        s_hop_table[C2_FHSS_NUM_CHANNELS];
static uint8_t        s_hop_idx   = 0;
static uint8_t        s_tx_seq    = 0;
static uint32_t       s_lq_win_ms = 0;
static uint16_t       s_ack_cnt   = 0;
static uint16_t       s_tx_cnt    = 0;

static volatile bool    s_rx_ack_ready = false;
static volatile uint8_t s_rx_ack_len   = 0;
static volatile int8_t  s_rx_ack_rssi  = -100;
static uint8_t          s_rx_ack_buf[32];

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
    RF_Shut();
    rfConfig_t cfg;
    tmos_memset(&cfg, 0, sizeof(cfg));
    cfg.accessAddress = access_addr;
    cfg.CRCInit       = 0x555555u;
    cfg.Channel       = s_rf.bind_mode ? C2_BIND_RF_CHANNEL : s_hop_table[0];
    cfg.LLEMode       = LLE_MODE_AUTO | LLE_MODE_PHY_1M;
    cfg.rfStatusCB    = rc_rf_callback;
    cfg.RxMaxlen      = 64;
    cfg.HeartPeriod   = 4;
    c2_core_rf_config(&cfg);
}

void rc_rf_init(bool start_in_bind_mode) {
    memset(&s_rf, 0, sizeof(s_rf));
    s_rf.bind_mode = start_in_bind_mode || (g_rc_cfg.rf_bound == 0u);
    s_hop_idx      = 0;
    s_tx_seq       = 0;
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
    static c2_cal_pkt_t pkt;
    RF_Shut();
    pkt = *status;
    c2_rf_pack_cal(&pkt, s_hop_idx);
    RF_SetChannel(s_hop_table[s_hop_idx]);
    RF_Tx((uint8_t *)&pkt, sizeof(pkt), 0xFF, 0xFF);
    s_hop_idx = (s_hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u);
}

void rc_rf_send_200hz(const c2_rc_cmd_t *cmd, uint16_t rc_vbat_mv, uint32_t now_ms) {
    C2_UNUSED(now_ms);
    RF_Shut();

    if (s_rf.bind_mode) {
        /* Transmit BIND_REQ at 20 Hz (every 10th tick) on public bind channel */
        if ((++s_tx_seq % 10u) != 0u) return;
        c2_bind_pkt_t bp;
        c2_rf_pack_bind(&bp, C2_PKT_TYPE_BIND_REQ, 0u, 0u, g_rc_cfg.rc_uid);
        RF_SetChannel(C2_BIND_RF_CHANNEL);
        RF_Tx((uint8_t *)&bp, sizeof(bp), 0xFF, 0xFF);
        return;
    }

    c2_rc_cmd_t frame_cmd = *cmd;
    frame_cmd.seq     = ++s_tx_seq;
    frame_cmd.hop_idx = s_hop_idx;

    c2_rc_pkt_t pkt;
    c2_rf_pack_rc(&pkt, &frame_cmd, rc_vbat_mv);

    RF_SetChannel(s_hop_table[s_hop_idx]);
    RF_Tx((uint8_t *)&pkt, sizeof(pkt), 0xFF, 0xFF);

    s_hop_idx = (uint8_t)((s_hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u));
    s_tx_cnt++;
}

void rc_rf_poll(uint32_t now_ms) {
    s_rf.bind_just_ok = false;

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
            if (c2_rf_verify_telem(&telem)) {
                s_rf.telem         = telem;
                s_rf.rssi_dbm      = s_rx_ack_rssi;
                s_rf.last_telem_ms = now_ms;
                s_ack_cnt++;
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

    s_rf.linked = (!s_rf.bind_mode) &&
                  (s_rf.last_telem_ms != 0u) &&
                  ((now_ms - s_rf.last_telem_ms) < RC_LINK_LOST_TIMEOUT_MS);
}

const rc_rf_status_t *rc_rf_get_status(void) {
    return &s_rf;
}

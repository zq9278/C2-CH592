#include "link/rx_manager.h"
#include "fc_config.h"
#include "hal_fc_periph.h"
#include "ch592_core.h"
#include "protocol/crsf_protocol.h"
#include "math/fp_math.h"
#include "math/filter.h"
#include <string.h>

#define RX_FAILSAFE_TIMEOUT_US   500000u  /* 500 ms without valid packet (6 full 80ms FHSS sweeps) */
#define RX_HOP_SCAN_INTERVAL_US   95000u  /* Park 95 ms (>80ms full TX sweep) so re-lock happens in <=80ms */

static rx_status_t    s_rx;
static crsf_parser_t  s_crsf;
static uint8_t        s_hop_table[C2_FHSS_NUM_CHANNELS];
static uint8_t        s_cur_hop_idx = 0;
static uint32_t       s_last_hop_us = 0;
static uint32_t       s_lq_window_us = 0;
static uint16_t       s_lq_pkt_cnt   = 0;

/* Pre-built Telemetry ACK payload (transmitted automatically by LLE_MODE_AUTO on RX) */
static c2_telem_pkt_t s_ack_pkt;
static c2_bind_pkt_t  s_bind_ack_pkt;

/* ISR -> main loop RF RX handoff (waits for LLE_MODE_AUTO ACK TX to finish before RF_Shut) */
static volatile bool     s_rf_rx_pending    = false;
static volatile bool     s_rf_rx_ready      = false;
static volatile bool     s_rf_need_rearm    = false;
static volatile bool     s_rf_ack_inflight  = false;
static volatile uint32_t s_rf_rx_isr_us     = 0;
static volatile uint8_t  s_rf_rx_len        = 0;
static volatile int8_t   s_rf_rx_rssi       = -100;
static uint8_t           s_rf_rx_buf[32];
static bool              s_bind_closing     = false;
static uint32_t          s_bind_close_at_us = 0;

/* Multi-device bind: lock to ONE nearby remote (rc_uid) and derive a unique per-pair RF identity */
#define BIND_RSSI_MIN_DBM   (-70)        /* Only bind remotes within ~1 m */
#define BIND_TIMEOUT_US     60000000u    /* Exit bind after 60 s if already bound before */
#define BIND_BOOT_WINDOW_US  6000000u    /* Every power-up: listen for a binding remote for 6 s (no PC needed) */
static uint32_t          s_bind_timeout_us  = BIND_TIMEOUT_US;
static bool              s_bind_peer_set    = false;
static uint16_t          s_bind_peer_uid    = 0;
static uint32_t          s_bind_pair_aa     = 0;
static uint16_t          s_bind_pair_seed   = 0;
static uint32_t          s_bind_start_us    = 0;

static void fc_pair_identity(uint16_t uid, uint32_t *aa, uint16_t *seed) {
    uint8_t mac[6];
    c2_get_mac(mac);
    mac[0] ^= (uint8_t)(uid & 0xFFu);
    mac[1] ^= (uint8_t)(uid >> 8);
    *aa   = c2_rf_derive_access_addr(mac);
    *seed = (uint16_t)((((uint16_t)mac[4] << 8) | mac[5]) ^ uid ^ 0x5A5Au);
}

/* RC smoothing PT1 filters (200 Hz RC -> 800 Hz silky control) */
static pt1_filter_t s_rc_lpf[4];

static void rf_rearm_rx(void) {
    s_rf_ack_inflight = false;
    RF_Shut();
    if (s_rx.bind_mode) {
        RF_SetChannel(C2_BIND_RF_CHANNEL);
        RF_Rx((uint8_t *)&s_bind_ack_pkt, sizeof(s_bind_ack_pkt), 0xFF, 0xFF);
    } else {
        RF_SetChannel(s_hop_table[s_cur_hop_idx]);
        RF_Rx((uint8_t *)&s_ack_pkt, sizeof(s_ack_pkt), 0xFF, 0xFF);
    }
}

static void fc_rf_callback(uint8_t sta, uint8_t crc, uint8_t *rxBuf) {
    switch (sta) {
        case RX_MODE_RX_DATA:
            if (crc == 0 && rxBuf != NULL) {
                uint8_t len = rxBuf[1];
                if (len <= sizeof(s_rf_rx_buf)) {
                    s_rf_rx_rssi    = (int8_t)rxBuf[0];
                    s_rf_rx_len     = len;
                    for (uint8_t i = 0; i < len; i++) {
                        s_rf_rx_buf[i] = rxBuf[i + 2u];
                    }
                    /* In LLE_MODE_AUTO, radio is now transmitting auto-ACK; defer RF_Shut until TX_FINISH */
                    s_rf_rx_pending   = true;
                    s_rf_ack_inflight = true;
                    s_rf_rx_isr_us    = c2_micros();
                } else {
                    s_rf_need_rearm = true;
                }
            } else {
                s_rf_need_rearm = true;
            }
            break;

        case RX_MODE_TX_FINISH:
        case RX_MODE_TX_FAIL:
            s_rf_ack_inflight = false;
            if (s_rf_rx_pending) {
                s_rf_rx_pending = false;
                s_rf_rx_ready   = true;
            }
            s_rf_need_rearm = true;
            break;

        default:
            break;
    }
}

static void rf_configure(uint32_t access_addr) {
    s_rf_ack_inflight = false;
    s_rf_rx_pending   = false;
    RF_Shut();
    rfConfig_t cfg;
    tmos_memset(&cfg, 0, sizeof(cfg));
    cfg.accessAddress = access_addr;
    cfg.CRCInit       = 0x555555u;
    cfg.Channel       = s_rx.bind_mode ? C2_BIND_RF_CHANNEL : s_hop_table[0];
    cfg.LLEMode       = LLE_MODE_AUTO | LLE_MODE_PHY_1M;
    cfg.rfStatusCB    = fc_rf_callback;
    cfg.RxMaxlen      = 64;
    cfg.HeartPeriod   = 4;
    c2_core_rf_config(&cfg);
}

void rx_mgr_init(void) {
    memset(&s_rx, 0, sizeof(s_rx));
    crsf_init(&s_crsf);

    for (int i = 0; i < 4; i++) {
        pt1_init(&s_rc_lpf[i], 45.0f, 1.0f / 800.0f);
    }

#if defined(C2_FC_ENABLE_ELRS) && C2_FC_ENABLE_ELRS
    /* Decide internal RF_PHY vs external ELRS CRSF */
    if (g_fc_cfg.rx_src == C2_RX_SRC_CRSF) {
        s_rx.using_crsf = true;
    } else if (g_fc_cfg.rx_src == C2_RX_SRC_RF_PHY) {
        s_rx.using_crsf = false;
    } else {
        /* AUTO: sample PB10 RX_SEL hardware strap (HIGH=internal RF_PHY, LOW=external ELRS) */
        s_rx.using_crsf = !hal_fc_rx_sel_internal();
    }
#else
    /* Default: lock J9 (UART1 115200) to telemetry/CLI and use internal 2.4G RF_PHY */
    g_fc_cfg.rx_src = C2_RX_SRC_RF_PHY;
    s_rx.using_crsf = false;
#endif

    if (s_rx.using_crsf) {
        hal_fc_uart1_init(CRSF_BAUDRATE);
    } else {
        /* UART1 is free for WebSerial CLI/Studio @ 115200 bps! */
        hal_fc_uart1_init(115200u);

        c2_rf_build_hop_table(g_fc_cfg.rf_fhss_seed, s_hop_table);
        /* Zeroed Phase-1 placeholder: hdr=0 fails CRC/header check on BOTH old & new remote
         * firmwares until Phase 1 locks one nearby remote uid and packs its real pair address. */
        memset(&s_bind_ack_pkt, 0, sizeof(s_bind_ack_pkt));
        s_bind_peer_set = false;
        s_bind_start_us = c2_micros();

        /* Already bound: still open a short 6 s bind window at power-up so a remote booted in
         * bind mode (hold LED + power) can re-pair without the PC; afterwards resume the saved link. */
        s_rx.bind_mode    = true;
        s_bind_timeout_us = (g_fc_cfg.rf_bound != 0u) ? BIND_BOOT_WINDOW_US : BIND_TIMEOUT_US;
        memset(&s_ack_pkt, 0, sizeof(s_ack_pkt));
        c2_rf_pack_telem(&s_ack_pkt);

        rf_configure(s_rx.bind_mode ? C2_BIND_ACCESS_ADDR : g_fc_cfg.rf_access_addr);
        rf_rearm_rx();
    }

    s_last_hop_us  = c2_micros();
    s_lq_window_us = s_last_hop_us;
}

void rx_mgr_start_bind(void) {
    if (s_rx.using_crsf) return;
    s_rx.bind_mode   = true;
    s_bind_closing   = false;
    s_bind_peer_set  = false;
    s_bind_start_us  = c2_micros();
    s_bind_timeout_us = BIND_TIMEOUT_US;
    /* Zeroed Phase-1 placeholder: rejected by both old & new remotes until uid lock */
    memset(&s_bind_ack_pkt, 0, sizeof(s_bind_ack_pkt));
    rf_configure(C2_BIND_ACCESS_ADDR);
    rf_rearm_rx();
}

void rx_mgr_poll(uint32_t now_us) {
    if (s_rx.using_crsf) {
        uint8_t b;
        while (hal_fc_uart1_pop_byte(&b)) {
            if (crsf_feed_byte(&s_crsf, b)) {
                /* Standard AETR channel mapping: CH0=Roll, CH1=Pitch, CH2=Thr, CH3=Yaw, CH4=ARM, CH5=MODE, CH6=HDL */
                s_rx.raw.roll     = crsf_ch_to_signed1000(s_crsf.ch_raw[0]);
                s_rx.raw.pitch    = crsf_ch_to_signed1000(s_crsf.ch_raw[1]);
                s_rx.raw.throttle = crsf_ch_to_thr1000(s_crsf.ch_raw[2]);
                s_rx.raw.yaw      = crsf_ch_to_signed1000(s_crsf.ch_raw[3]);
                s_rx.raw.arm      = (s_crsf.ch_raw[4] > 1400u);
                s_rx.raw.headless = (s_crsf.ch_raw[6] > 1400u);
                if (s_crsf.ch_raw[5] < 700u)       s_rx.raw.mode = C2_MODE_ANGLE_LOW;
                else if (s_crsf.ch_raw[5] < 1300u) s_rx.raw.mode = C2_MODE_ANGLE_HIGH;
                else                               s_rx.raw.mode = C2_MODE_ACRO;

                s_rx.last_rx_us = now_us;
                s_rx.lq_pct     = s_crsf.lq_pct;
                s_rx.rssi_dbm   = s_crsf.rssi_dbm;
                s_lq_pkt_cnt++;
            }
        }
    } else {
        /* Guard against missed TX_FINISH in LLE_MODE_AUTO (>2.5 ms) */
        if (s_rf_ack_inflight && (uint32_t)(now_us - s_rf_rx_isr_us) > 2500u) {
            s_rf_ack_inflight = false;
            if (s_rf_rx_pending) {
                s_rf_rx_pending = false;
                s_rf_rx_ready   = true;
            }
            s_rf_need_rearm = true;
        }

        /* Handle received CH592 RF_PHY packet (after auto-ACK has completed) */
        if (s_rf_rx_ready) {
            s_rf_rx_ready = false;
            if (s_rx.bind_mode && s_rf_rx_len == sizeof(c2_bind_pkt_t)) {
                c2_bind_pkt_t bp;
                memcpy(&bp, s_rf_rx_buf, sizeof(bp));
                if (c2_rf_verify_bind(&bp, C2_PKT_TYPE_BIND_REQ) &&
                    s_rf_rx_rssi >= BIND_RSSI_MIN_DBM) {
                    if (!s_bind_peer_set) {
                        /* Phase 1: lock first nearby remote, arm uid-addressed ACK for its next retry */
                        s_bind_peer_set = true;
                        s_bind_peer_uid = bp.rc_uid;
                        fc_pair_identity(bp.rc_uid, &s_bind_pair_aa, &s_bind_pair_seed);
                        c2_rf_pack_bind(&s_bind_ack_pkt, C2_PKT_TYPE_BIND_ACK,
                                        s_bind_pair_aa, s_bind_pair_seed, bp.rc_uid);
                    } else if (bp.rc_uid == s_bind_peer_uid && !s_bind_closing) {
                        /* Phase 2: that remote just got its own ACK; linger 120 ms for retries */
                        s_bind_closing     = true;
                        s_bind_close_at_us = now_us + 120000u;
                    }
                }
            } else if (!s_rx.bind_mode && s_rf_rx_len == sizeof(c2_cal_pkt_t)) {
                // Follow calibration hops without refreshing control, LQ or failsafe.
                c2_cal_pkt_t status;
                memcpy(&status, s_rf_rx_buf, sizeof(status));
                if (c2_rf_verify_cal(&status)) {
                    s_rx.calibration = status;
                    s_rx.last_cal_us = now_us;
                    s_cur_hop_idx = (status.hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u);
                    s_last_hop_us = now_us;
                }
            } else if (!s_rx.bind_mode && s_rf_rx_len == sizeof(c2_rc_pkt_t)) {
                c2_rc_pkt_t pkt;
                c2_rc_cmd_t cmd;
                memcpy(&pkt, s_rf_rx_buf, sizeof(pkt));
                if (c2_rf_unpack_rc(&pkt, &cmd)) {
                    s_rx.last_cal_us = 0;
                    s_rx.raw        = cmd;
                    s_rx.last_rx_us = now_us;
                    s_rx.rssi_dbm   = s_rf_rx_rssi;
                    s_ack_pkt.ack_seq = cmd.seq;
                    /* Advance to next FHSS hop index matching TX */
                    s_cur_hop_idx   = (uint8_t)((cmd.hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u));
                    s_last_hop_us   = now_us;
                    s_lq_pkt_cnt++;
                }
            }
        }

        if (s_rx.bind_mode && s_bind_closing && !s_rf_ack_inflight &&
            (int32_t)(now_us - s_bind_close_at_us) >= 0) {
            s_bind_closing    = false;
            g_fc_cfg.rf_bound       = 1u;
            g_fc_cfg.rf_access_addr = s_bind_pair_aa;
            g_fc_cfg.rf_fhss_seed   = s_bind_pair_seed;
            fc_config_save();
            c2_rf_build_hop_table(g_fc_cfg.rf_fhss_seed, s_hop_table);
            s_rx.bind_mode    = false;
            s_cur_hop_idx     = 0;
            s_last_hop_us     = now_us;
            rf_configure(g_fc_cfg.rf_access_addr);
            rf_rearm_rx();
            s_rf_need_rearm   = false;
        }

        /* Bind timeout: return to previous pairing if nothing completed within window */
        if (s_rx.bind_mode && !s_bind_closing && g_fc_cfg.rf_bound &&
            (uint32_t)(now_us - s_bind_start_us) > s_bind_timeout_us) {
            s_rx.bind_mode    = false;
            s_bind_peer_set   = false;
            s_cur_hop_idx     = 0;
            s_last_hop_us     = now_us;
            rf_configure(g_fc_cfg.rf_access_addr);
            rf_rearm_rx();
            s_rf_need_rearm = false;
        }

        if (s_rf_need_rearm && !s_rf_ack_inflight) {
            s_rf_need_rearm = false;
            rf_rearm_rx();
        }

        /* Park on current channel for 95 ms (TX sweeps all 16 channels every 80 ms -> <=80 ms re-lock);
         * if a Wi-Fi channel is jammed >95 ms, jump +5 (coprime to 16) to escape the 20 MHz interference band. */
        if (!s_rx.bind_mode && !s_rf_ack_inflight &&
            (uint32_t)(now_us - s_last_hop_us) > RX_HOP_SCAN_INTERVAL_US) {
            s_cur_hop_idx = (uint8_t)((s_cur_hop_idx + 5u) & (C2_FHSS_NUM_CHANNELS - 1u));
            s_last_hop_us = now_us;
            rf_rearm_rx();
        }
    }

    /* Update 1-second rolling LQ (200 pkt/s = 100%) */
    if ((uint32_t)(now_us - s_lq_window_us) >= 500000u) {
        if (!s_rx.using_crsf) {
            uint32_t lq = (uint32_t)s_lq_pkt_cnt; /* 100 pkts per 0.5s = 100% */
            s_rx.lq_pct = (uint8_t)C2_MIN(lq, 100u);
        }
        s_lq_pkt_cnt   = 0;
        s_lq_window_us = now_us;
    }

    s_rx.link_alive = (s_rx.last_rx_us != 0u) &&
                      ((uint32_t)(now_us - s_rx.last_rx_us) < RX_FAILSAFE_TIMEOUT_US);
}

void rx_mgr_smooth_step(float dt_s) {
    C2_UNUSED(dt_s);
    s_rx.smooth          = s_rx.raw;
    s_rx.smooth.roll     = (int16_t)pt1_apply(&s_rc_lpf[0], (float)s_rx.raw.roll);
    s_rx.smooth.pitch    = (int16_t)pt1_apply(&s_rc_lpf[1], (float)s_rx.raw.pitch);
    s_rx.smooth.yaw      = (int16_t)pt1_apply(&s_rc_lpf[2], (float)s_rx.raw.yaw);
    float thr            = pt1_apply(&s_rc_lpf[3], (float)s_rx.raw.throttle);
    s_rx.smooth.throttle = (uint16_t)c2_clampf(thr, 0.0f, 1000.0f);
}

void rx_mgr_update_telemetry(uint16_t vbat_mv,
                             c2_fc_state_t state,
                             uint8_t fault_mask,
                             int8_t roll_deg,
                             int8_t pitch_deg,
                             uint8_t active_mode) {
    s_ack_pkt.vbat_mv     = vbat_mv;
    s_ack_pkt.fc_state    = (uint8_t)state;
    s_ack_pkt.fault_mask  = fault_mask;
    s_ack_pkt.fc_lq_pct   = s_rx.lq_pct;
    s_ack_pkt.roll_deg    = roll_deg;
    s_ack_pkt.pitch_deg   = pitch_deg;
    s_ack_pkt.active_mode = active_mode;
    c2_rf_pack_telem(&s_ack_pkt);

    if (s_rx.using_crsf) {
        /* Send CRSF battery telemetry frame back to external ELRS RX */
        uint8_t frame[12];
        int32_t pct = c2_map_i32((int32_t)vbat_mv, 6600, 8400, 0, 100);
        size_t len = crsf_build_battery_frame(frame, vbat_mv, (uint8_t)pct);
        hal_fc_uart1_write(frame, len);
    }
}

const rx_status_t *rx_mgr_get(void) {
    return &s_rx;
}

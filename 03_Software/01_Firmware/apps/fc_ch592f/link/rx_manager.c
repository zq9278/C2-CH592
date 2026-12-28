#include "link/rx_manager.h"
#include "fc_config.h"
#include "hal_fc_periph.h"
#include "ch592_core.h"
#include "protocol/crsf_protocol.h"
#include "math/fp_math.h"
#include "math/filter.h"
#include <string.h>

#define RX_FAILSAFE_TIMEOUT_US   300000u  /* 300 ms without valid packet */
#define RX_HOP_SCAN_INTERVAL_US   25000u  /* 25 ms per hop when searching */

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

/* ISR -> main loop RF RX handoff */
static volatile bool    s_rf_rx_ready   = false;
static volatile bool    s_rf_need_rearm = false;
static volatile uint8_t s_rf_rx_len     = 0;
static volatile int8_t  s_rf_rx_rssi    = -100;
static uint8_t          s_rf_rx_buf[32];

/* RC smoothing PT1 filters (200 Hz RC -> 800 Hz silky control) */
static pt1_filter_t s_rc_lpf[4];

static void rf_rearm_rx(void) {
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
                    s_rf_rx_rssi = (int8_t)rxBuf[0];
                    s_rf_rx_len  = len;
                    for (uint8_t i = 0; i < len; i++) {
                        s_rf_rx_buf[i] = rxBuf[i + 2u];
                    }
                    s_rf_rx_ready = true;
                }
            }
            s_rf_need_rearm = true;
            break;

        case RX_MODE_TX_FINISH:
        case RX_MODE_TX_FAIL:
            s_rf_need_rearm = true;
            break;

        default:
            break;
    }
}

static void rf_configure(uint32_t access_addr) {
    RF_Shut();
    rfConfig_t cfg;
    tmos_memset(&cfg, 0, sizeof(cfg));
    cfg.accessAddress = access_addr;
    cfg.CRCInit       = 0x555555u;
    cfg.Channel       = s_rx.bind_mode ? C2_BIND_RF_CHANNEL : s_hop_table[0];
    cfg.LLEMode       = LLE_MODE_AUTO | LLE_MODE_PHY_2M;
    cfg.rfStatusCB    = fc_rf_callback;
    cfg.RxMaxlen      = 64;
    cfg.HeartPeriod   = 4;
    RF_Config(&cfg);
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
        c2_rf_pack_bind(&s_bind_ack_pkt, C2_PKT_TYPE_BIND_ACK,
                        g_fc_cfg.rf_access_addr, g_fc_cfg.rf_fhss_seed, 0u);
        memset(&s_ack_pkt, 0, sizeof(s_ack_pkt));
        c2_rf_pack_telem(&s_ack_pkt);

        s_rx.bind_mode = (g_fc_cfg.rf_bound == 0u);
        rf_configure(s_rx.bind_mode ? C2_BIND_ACCESS_ADDR : g_fc_cfg.rf_access_addr);
        rf_rearm_rx();
    }

    s_last_hop_us  = c2_micros();
    s_lq_window_us = s_last_hop_us;
}

void rx_mgr_start_bind(void) {
    if (s_rx.using_crsf) return;
    s_rx.bind_mode = true;
    c2_rf_pack_bind(&s_bind_ack_pkt, C2_PKT_TYPE_BIND_ACK,
                    g_fc_cfg.rf_access_addr, g_fc_cfg.rf_fhss_seed, 0u);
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
        /* Handle received CH592 RF_PHY packet */
        if (s_rf_rx_ready) {
            s_rf_rx_ready = false;
            if (s_rx.bind_mode && s_rf_rx_len == sizeof(c2_bind_pkt_t)) {
                c2_bind_pkt_t bp;
                memcpy(&bp, s_rf_rx_buf, sizeof(bp));
                if (c2_rf_verify_bind(&bp, C2_PKT_TYPE_BIND_REQ)) {
                    /* Hardware already auto-sent s_bind_ack_pkt; persist binding & switch to private FHSS */
                    g_fc_cfg.rf_bound = 1u;
                    fc_config_save();
                    s_rx.bind_mode = false;
                    s_cur_hop_idx  = 0;
                    rf_configure(g_fc_cfg.rf_access_addr);
                    rf_rearm_rx();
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

        if (s_rf_need_rearm) {
            s_rf_need_rearm = false;
            rf_rearm_rx();
        }

        /* If searching (no packet for >25ms), slowly scan FHSS channels to re-lock instantly */
        if (!s_rx.bind_mode && (uint32_t)(now_us - s_last_hop_us) > RX_HOP_SCAN_INTERVAL_US) {
            s_cur_hop_idx = (uint8_t)((s_cur_hop_idx + 1u) & (C2_FHSS_NUM_CHANNELS - 1u));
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

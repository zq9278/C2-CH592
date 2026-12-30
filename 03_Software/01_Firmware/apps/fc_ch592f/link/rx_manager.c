#include "link/rx_manager.h"
#include "fc_config.h"
#include "protocol/rf_power.h"
#include "hal_fc_periph.h"
#include "ch592_core.h"
#include "protocol/crsf_protocol.h"
#include "math/fp_math.h"
#include "math/filter.h"
#include <string.h>

#define RX_HOP_SCAN_INTERVAL_US   85000u  /* one 80 ms sweep plus one slot */

static rx_status_t    s_rx;
static bool           s_outputs_active;
static crsf_parser_t  s_crsf;
static uint8_t        s_hop_table[C2_FHSS_NUM_CHANNELS];
static uint8_t        s_cur_hop_idx = 0;
static uint32_t       s_last_hop_us = 0;
static uint8_t        s_track_slots = 0;
static uint32_t       s_retry_rx_us;
static uint8_t        s_rx_failures;
static bool           s_have_seq;
static uint8_t        s_expected_seq, s_tuned;
static bool           s_backup, s_control_tracking;
static uint32_t       s_last_map_us, s_previous_isr_us;
static volatile uint32_t s_rf_rx_isr_us;

uint8_t rx_mgr_channel(unsigned index) { return s_hop_table[index & 15u]; }

static uint8_t primary_index(void) {
    if (!s_control_tracking || !s_track_slots) return s_cur_hop_idx;
    return c2_rf_primary(s_cur_hop_idx, s_expected_seq, s_rx.radio.applied);
}

/* Only score synchronized slots. Never blacklist the whole band on loss
 * of sync. Require a full echo before making any further map changes. */
static void score_primary(uint8_t i, bool good, uint32_t now) {
    rf_diag_t *d = &s_rx.radio;
    rf_channel_t *ch = &d->ch[i];
    if (ch->ok >= 60000u || ch->missed >= 60000u) {
        ch->ok >>= 1;
        ch->missed >>= 1;
    }
    if (good) ++ch->ok;
    else ++ch->missed;
    uint16_t bit = (uint16_t)(1u << i);
    bool probing = (d->requested & bit) != 0;
    if (!good) ++ch->bad;
    if (++ch->trials < (probing ? 6u : 24u)) return;
    bool change = probing ? ch->bad <= 1u : ch->bad >= 9u;
    ch->bad = ch->trials = 0;
    if (change && d->applied == d->requested && now - s_last_map_us >= 1000000u &&
        c2_rf_mask_valid(d->requested ^ bit)) {
        d->requested ^= bit;
        ++d->changes;
        s_last_map_us = now;
    }
}

static void next_slot(void) {
    s_cur_hop_idx = (s_cur_hop_idx+1u)&15u;
    ++s_expected_seq;
    s_backup = false;
}

static void note_control(const c2_rc_pkt_t *pkt, uint32_t now) {
    rf_diag_t *d = &s_rx.radio;
    bool retry = (pkt->flags & C2_RC_FLAG_RETRY) != 0;
    if (s_have_seq) {
        d->interval_us = s_rf_rx_isr_us - s_previous_isr_us;
        if (d->interval_us > d->longest_us) d->longest_us = d->interval_us;
    }
    s_previous_isr_us = s_rf_rx_isr_us;
    if (pkt->retries < d->retries) d->recovered = 0;
    d->retries = pkt->retries;
    if (retry) ++d->recovered;
    d->return_lq = pkt->ack_lq;
    d->return_rssi = pkt->ack_rssi;
    d->applied = pkt->avoid;
    if (s_control_tracking && s_track_slots && pkt->seq == s_expected_seq &&
        pkt->hop_idx == s_cur_hop_idx) {
        uint8_t idx = primary_index();
        if (retry || idx == s_tuned) score_primary(idx, !retry, now);
    }
    s_control_tracking = true;
    s_cur_hop_idx = pkt->hop_idx;
    s_expected_seq = pkt->seq;
    next_slot();
    /* Time the following hop from the nominal primary, even after a retry. */
    s_last_hop_us = s_rf_rx_isr_us - (retry ? C2_RETRY_US : 0u);
    s_track_slots = 16;
}

static uint32_t       s_lq_window_us = 0;
static uint16_t       s_lq_pkt_cnt   = 0;

/* Pre-built Telemetry ACK payload (transmitted automatically by LLE_MODE_AUTO on RX) */
static c2_telem_pkt_t s_ack_pkt;
static _Alignas(4) c2_telem_pkt_t s_ack_active;
static c2_bind_pkt_t  s_bind_ack_pkt;

/* ISR -> main loop RF RX handoff (waits for LLE_MODE_AUTO ACK TX to finish before RF_Shut) */
static volatile bool     s_rf_rx_pending    = false;
static volatile bool     s_rf_rx_ready      = false;
static volatile bool     s_rf_need_rearm    = false;
static volatile bool     s_rf_ack_inflight  = false;

static volatile uint8_t  s_rf_rx_len        = 0;
static volatile int8_t   s_rf_rx_rssi       = -100;
static uint8_t           s_rf_rx_buf[32];
static bool              s_bind_closing     = false;
static uint32_t          s_bind_close_at_us = 0;

/* Multi-device bind: lock to ONE nearby remote (rc_uid) and derive a unique per-pair RF identity */
#define BIND_RSSI_MIN_DBM   (-90)        /* Bench-safe RSSI threshold (PCB antenna near USB/SWD probes) */
#define BIND_TIMEOUT_US     60000000u    /* Exit bind after 60 s if already bound before */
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
static int32_t s_rc_lpf[4], s_rc_k;

static void rf_rearm_rx(void) {
    s_rf_ack_inflight = false;
    RF_Shut();
    if (!s_outputs_active && !s_rx.bind_mode && g_fc_cfg.fc_power != C2_PWR_HIGH &&
        s_rx.fc_power != g_fc_cfg.fc_power &&
        (!s_rx.link_alive || (!s_rx.raw.arm && s_rx.raw.throttle <= 50u)) &&
        c2_power_apply(g_fc_cfg.fc_power)) {
        s_rx.fc_power = g_fc_cfg.fc_power;
    }
    if (s_rx.bind_mode) {
        RF_SetChannel(C2_BIND_RF_CHANNEL);
        s_rx.dbg_rx_rc = RF_Rx((uint8_t *)&s_bind_ack_pkt, sizeof(s_bind_ack_pkt), 0xFF, 0xFF);
    } else {
        uint8_t first = primary_index();
        s_tuned = s_backup ? c2_rf_backup(s_hop_table, first, s_rx.radio.applied, s_expected_seq) : first;
        RF_SetChannel(s_hop_table[s_tuned]);
        /* Freeze the full ACK, including the latest sequence and its CRC, until RF_Shut. */
        s_ack_active = s_ack_pkt;
        s_ack_active.avoid = s_rx.radio.requested;
        if (s_ack_active.fc_state == C2_FC_STATE_DISARMED && !s_outputs_active &&
            s_rx.link_alive && !s_rx.last_cal_us && !s_rx.raw.arm && s_rx.raw.throttle <= 50u &&
            c2_power_valid(s_rx.rc_power) && g_fc_cfg.rc_power != s_rx.rc_power &&
            c2_power_valid(g_fc_cfg.rc_power) && c2_micros() - s_rx.last_rx_us < 50000u) {
            c2_rf_pack_power_ack(&s_ack_active, g_fc_cfg.rc_power);
        } else {
            c2_rf_pack_telem(&s_ack_active);
        }
        s_rx.dbg_rx_rc = RF_Rx((uint8_t *)&s_ack_active, sizeof(s_ack_active), 0xFF, 0xFF);
    }
    /* RF_Rx can return busy without a subsequent callback, even in bind mode. */
    if (s_rx.dbg_rx_rc != 0u) {
        s_rx.rx_start_errors++;
        if (s_rx_failures < 4u) ++s_rx_failures;
        s_retry_rx_us = c2_micros() + (s_rx_failures < 4u ? 1000u : 10000u);
    } else {
        s_rx_failures = 0;
    }
}

static void fc_rf_callback(uint8_t sta, uint8_t crc, uint8_t *rxBuf) {
    switch (sta) {
        case RX_MODE_RX_DATA:
            if (crc == 0 && rxBuf != NULL) {
                uint8_t len = rxBuf[1];
                s_rx.dbg_cb_ok++;
                s_rx.dbg_last_rssi = (int8_t)rxBuf[0];
                s_rx.dbg_last_len  = len;
                s_rx.dbg_last_hdr  = (len > 0) ? rxBuf[2] : 0;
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
                s_rx.dbg_cb_crc++;
                if (!s_rx.bind_mode && s_rx.radio.ch[s_tuned].crc < 65535u)
                    ++s_rx.radio.ch[s_tuned].crc;
                s_rx.dbg_last_rsr = crc;
                if (rxBuf != NULL) {
                    s_rx.dbg_last_rssi = (int8_t)rxBuf[0];
                    s_rx.dbg_last_len  = rxBuf[1];
                    s_rx.dbg_last_hdr  = (rxBuf[1] > 0) ? rxBuf[2] : 0;
                    for (uint8_t i = 0; i < 16u; i++) {
                        s_rx.dbg_raw[i] = rxBuf[i];
                    }
                }
                s_rf_need_rearm = true;
            }
            break;

        case RX_MODE_TX_FINISH:
        case RX_MODE_TX_FAIL:
            s_rx.dbg_cb_tx++;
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
    s_track_slots = 0;
    s_backup = s_control_tracking = false;
    memset(&s_rx.radio, 0, sizeof(s_rx.radio));
    s_rx.radio.return_lq = C2_RF_NO_ACK;
    s_last_map_us = c2_micros();
    s_rx_failures = 0;
    s_rx.link_alive = false;
    s_have_seq = false;
    s_rx.last_cal_us = 0;
    s_rx.lq_pct = 0;
    s_lq_pkt_cnt = 0;
    s_rf_rx_ready = false;
    s_rf_need_rearm = false;
    s_rf_ack_inflight = false;
    s_rf_rx_pending   = false;
    RF_Shut();
    rfConfig_t cfg;
    tmos_memset(&cfg, 0, sizeof(cfg));
    cfg.accessAddress = access_addr;
    cfg.CRCInit       = 0x555555u;
    cfg.Channel       = s_rx.bind_mode ? C2_BIND_RF_CHANNEL : s_hop_table[0];
    cfg.LLEMode       = LLE_MODE_AUTO | C2_AIR_PHY;
    cfg.rfStatusCB    = fc_rf_callback;
    cfg.RxMaxlen      = 64;
    cfg.HeartPeriod   = 4;
    s_rx.dbg_cfg_rc = c2_core_rf_config(&cfg);
    s_rx.rc_power = 0;
    uint8_t power = g_fc_cfg.fc_power;
    bool applied = power == C2_PWR_HIGH ? c2_core_rf_high_active() : c2_power_apply(power);
    s_rx.fc_power = applied && !s_rx.dbg_cfg_rc ? power : 0;
}

void rx_mgr_init(void) {
    memset(&s_rx, 0, sizeof(s_rx));
    crsf_init(&s_crsf);

    pt1_filter_t rc_filter;
    pt1_init(&rc_filter, 45.0f, 1.0f / 800.0f);
    s_rc_k = (int32_t)(rc_filter.k * 65536.0f + 0.5f);
    memset(s_rc_lpf, 0, sizeof(s_rc_lpf));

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

        /* Paired units never accept a new peer on normal startup. */
        s_rx.bind_mode = !g_fc_cfg.rf_bound;
        s_bind_timeout_us = BIND_TIMEOUT_US;
        s_bind_closing = false;
        s_cur_hop_idx = 0;
        memset(&s_ack_pkt, 0, sizeof(s_ack_pkt));

        rf_configure(s_rx.bind_mode ? C2_BIND_ACCESS_ADDR : g_fc_cfg.rf_access_addr);
        rf_rearm_rx();
    }

    s_last_hop_us  = c2_micros();
    s_lq_window_us = s_last_hop_us;
}

/* The SDK's periodic HAL_REG_INIT_EVENT synchronously calibrates RF and
 * the RC oscillator (~10 ms). Leave TMOS and packet processing running,
 * but defer just that maintenance event until motor outputs are off.
 * Preserve the original deadline across short arm/disarm cycles. */
void rx_mgr_set_outputs_active(bool active) {
    s_outputs_active = active;
#if BLE_CALIBRATION_ENABLE
    static bool paused;
    static tmosTimer remaining;
    static uint32_t paused_at;
    if (active == paused) return;
    uint32_t now = TMOS_GetSystemClock();
    if (active) {
        remaining = tmos_get_task_timer(halTaskID, HAL_REG_INIT_EVENT);
        paused_at = now;
        tmos_stop_task(halTaskID, HAL_REG_INIT_EVENT);
        tmos_clear_event(halTaskID, HAL_REG_INIT_EVENT);
        paused = true;
    } else {
        uint32_t elapsed = now - paused_at;
        tmosTimer delay = (elapsed < remaining) ? remaining - elapsed : 1u;
        /* Retry on the next safety tick if the SDK timer pool was full. */
        if (tmos_start_task(halTaskID, HAL_REG_INIT_EVENT, delay)) paused = false;
    }
#else
    C2_UNUSED(active);
#endif
}

void rx_mgr_start_bind(void) {
    if (s_rx.using_crsf || s_outputs_active || s_rx.bind_mode) return;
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
                s_rx.link_alive = true;
                s_rx.lq_pct     = s_crsf.lq_pct;
                s_rx.rssi_dbm   = s_crsf.rssi_dbm;
                s_lq_pkt_cnt++;
            }
        }
    } else {
        /* Guard against missed TX_FINISH in LLE_MODE_AUTO (>2.5 ms) */
        if (s_rf_ack_inflight && (int32_t)(now_us - s_rf_rx_isr_us) > 2500) {
            ++s_rx.ack_timeouts;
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
                    s_last_hop_us = s_rf_rx_isr_us;
                    s_backup = s_control_tracking = false;
                    s_track_slots = 6;
                }
            } else if (!s_rx.bind_mode && s_rf_rx_len == sizeof(c2_rc_pkt_t)) {
                c2_rc_pkt_t pkt;
                c2_rc_cmd_t cmd;
                memcpy(&pkt, s_rf_rx_buf, sizeof(pkt));
                /* Poll time may precede the ISR if the interrupt landed inside
                 * this poll. A delayed callback must not renew an old command. */
                int32_t queued = (int32_t)(now_us - s_rf_rx_isr_us);
                if (queued < 30000 && c2_rf_unpack_rc(&pkt, &cmd)) {
                    /* A duplicate must not refresh either clock or steer FHSS. */
                    if (s_have_seq && cmd.seq == s_rx.raw.seq) {
                        ++s_rx.duplicates;
                    } else {
                        note_control(&pkt, now_us);
                        s_rx.last_cal_us = 0;
                        s_have_seq = true;
                        s_rx.raw = cmd;
                        s_rx.rc_power = pkt.ch_packed[5] >> 4;
                        s_rx.last_rx_us = queued < 0 ? now_us : s_rf_rx_isr_us;
                        s_rx.link_alive = true;
                        s_rx.rssi_dbm = s_rf_rx_rssi;
                        s_ack_pkt.ack_seq = cmd.seq;
                        ++s_lq_pkt_cnt;
                    }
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

        /* The 800 Hz control loop can keep the cooperative poll busy for
         * ~1 ms. Open the second window ahead of the 2450 us retry. */
        if (!s_rx.bind_mode && !s_rf_ack_inflight && !s_rf_rx_ready && s_track_slots) {
            int32_t elapsed = (int32_t)(now_us - s_last_hop_us);
            if (elapsed >= (int32_t)(C2_RF_PERIOD_US + 3450u)) {
                if (s_control_tracking && s_track_slots >= 14u)
                    score_primary(primary_index(), false, now_us);
                s_last_hop_us += C2_RF_PERIOD_US;
                next_slot();
                if (!--s_track_slots && s_control_tracking) {
                    /* After one missed sweep, park on a known reliable,
                     * non-excluded primary. Retain the 300 ms loss limit. */
                    uint32_t best = 0;
                    for (unsigned k = 0; k < 16; ++k) {
                        const rf_channel_t *c = &s_rx.radio.ch[k];
                        if ((s_rx.radio.applied | s_rx.radio.requested) & (1u<<k)) continue;
                        uint32_t score = ((uint32_t)c->ok + 1u)*10000u /
                                         (c->ok + c->missed + 2u);
                        if (score > best) { best = score; s_cur_hop_idx = k; }
                    }
                    s_last_hop_us = now_us;
                    s_control_tracking = false;
                }
                ++s_rx.missed_slots;
                s_rf_need_rearm = true;
            } else if (s_control_tracking && !s_backup &&
                       elapsed >= (int32_t)(C2_RF_PERIOD_US + 950u)) {
                s_backup = true;
                s_rf_need_rearm = true;
            }
        }
        /* Step by 5 (coprime to 16). Do not park on channels that the
         * transmitter only probes once every four sweeps. */
        if (!s_rx.bind_mode && !s_rf_ack_inflight && !s_rf_rx_ready &&
            (int32_t)(now_us - s_last_hop_us) > (int32_t)RX_HOP_SCAN_INTERVAL_US) {
            for (unsigned n=0; n<16; ++n) {
                s_cur_hop_idx = (s_cur_hop_idx + 5u)&15u;
                if (!((s_rx.radio.applied | s_rx.radio.requested) & (1u << s_cur_hop_idx))) break;
            }
            s_last_hop_us = now_us;
            s_rf_need_rearm = true;
        }
        if (!s_rf_ack_inflight && !s_rf_rx_ready &&
            (s_rf_need_rearm || (s_rx_failures && (int32_t)(now_us - s_retry_rx_us) >= 0))) {
            s_rf_need_rearm = false;
            rf_rearm_rx();
        }
    }

    /* 500 ms LQ window at 200 packets/s. */
    if ((uint32_t)(now_us - s_lq_window_us) >= 500000u) {
        if (!s_rx.using_crsf) {
            uint32_t lq = (uint32_t)s_lq_pkt_cnt; /* 100 pkts per 0.5s = 100% */
            s_rx.lq_pct = (uint8_t)C2_MIN(lq, 100u);
        }
        s_lq_pkt_cnt   = 0;
        s_lq_window_us = now_us;
    }

    /* Only a newly decoded control can revive the link, never timer wrap. */
    uint32_t age = now_us - s_rx.last_rx_us;
    if (s_rx.link_alive && age >= 30000u && s_rx.radio.stage < 2u) ++s_rx.radio.warnings;
    if (s_rx.link_alive && age >= 100000u && s_rx.radio.stage < 3u) ++s_rx.radio.levels;
    if (s_rx.link_alive && age >= C2_RF_LOSS_US) {
        ++s_rx.radio.outages;
        s_rx.radio.requested = s_rx.radio.applied = 0;
        s_rx.radio.return_lq = C2_RF_NO_ACK;
        s_rx.link_alive = false;
        s_rx.lq_pct = 0;
        s_lq_pkt_cnt = 0;
    }
    s_rx.radio.stage = !s_rx.link_alive ? 4u : age >= 100000u ? 3u :
                       age >= 30000u ? 2u : age >= 10000u ? 1u : 0u;
    if (s_rx.last_cal_us && now_us - s_rx.last_cal_us >= 150000u) s_rx.last_cal_us = 0;
}

/* Soften stale attitude inputs without raising throttle or changing the
 * arm switch. Full loss and idle cut are owned by the safety state machine. */
void rx_mgr_guard_command(c2_rc_cmd_t *cmd, uint32_t age_us) {
    if (age_us < 30000u) return;
    if (age_us < 100000u) {
        int32_t k = (int32_t)(100000u - age_us);
        cmd->roll = cmd->roll * k / 70000;
        cmd->pitch = cmd->pitch * k / 70000;
        cmd->yaw = cmd->yaw * k / 70000;
    } else {
        cmd->roll = cmd->pitch = cmd->yaw = 0;
        cmd->headless = false;
        cmd->mode = C2_MODE_ANGLE_LOW;
    }
}

static int16_t smooth_channel(unsigned axis, int32_t value) {
    int32_t delta = value * 65536 - s_rc_lpf[axis];
    s_rc_lpf[axis] += (int32_t)(((int64_t)delta * s_rc_k + 32768) >> 16);
    return (int16_t)(s_rc_lpf[axis] / 65536);
}

void rx_mgr_smooth_step(float dt_s) {
    C2_UNUSED(dt_s);
    s_rx.smooth          = s_rx.raw;
    s_rx.smooth.roll = smooth_channel(0, s_rx.raw.roll);
    s_rx.smooth.pitch = smooth_channel(1, s_rx.raw.pitch);
    s_rx.smooth.yaw = smooth_channel(2, s_rx.raw.yaw);
    int16_t thr = smooth_channel(3, s_rx.raw.throttle);
    s_rx.smooth.throttle = (uint16_t)C2_CLAMP(thr, 0, 1000);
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

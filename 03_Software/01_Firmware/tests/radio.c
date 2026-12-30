/* Both radios use the actual packet codec. Simulate SDK callbacks and time only. */
#include "ch592_core.h"
#include "fc_config.h"
#include "rc_config.h"
#include "protocol/rf_power.h"
#include "link/rx_manager.h"
#include "link/tx_rf_phy.h"
#include "core/scheduler.h"
#include "hal_fc_periph.h"
#include <string.h>
#include <assert.h>

fc_config_t g_fc_cfg;
rc_config_t g_rc_cfg;
static pfnRFStatusCB_t callback;
static uint32_t now, rx_calls, tx_calls, ticks;
static uint8_t busy;
static c2_telem_pkt_t last_ack;
static uint8_t remote_level;
static bool remote_arm;
tmosTaskID halTaskID;
static uint32_t timer, stops, clears;
static bool timer_available = true;
uint32_t TMOS_GetSystemClock(void) { return now; }
tmosTimer tmos_get_task_timer(tmosTaskID task, tmosEvents e) { return timer; }
bStatus_t tmos_stop_task(tmosTaskID task, tmosEvents e) {
    if (task == halTaskID && e == HAL_REG_INIT_EVENT) { ++stops; timer = 0; }
    return 0;
}
bStatus_t tmos_clear_event(tmosTaskID task, tmosEvents e) { ++clears; return 0; }
BOOL tmos_start_task(tmosTaskID task, tmosEvents e, tmosTimer delay) {
    if (!timer_available) return FALSE;
    timer = delay;
    return TRUE;
}
uint32_t c2_micros(void) { return now; }
uint32_t c2_millis(void) { return now / 1000u; }
uint8_t c2_core_rf_config(rfConfig_t *cfg) { assert((cfg->LLEMode & LLE_MODE_PHY_MODE_MASK) == C2_AIR_PHY); callback = cfg->rfStatusCB; return 0; }
void c2_get_mac(uint8_t mac[6]) { memset(mac,0,6); }
void tmos_memset(void *p, uint8_t v, uint32_t n) { memset(p,v,n); }
bool fc_config_save(void) { return true; }
bool rc_config_save(void) { return true; }
void hal_fc_uart1_write(const uint8_t *data, size_t len) { (void)data; (void)len; }
void hal_fc_uart1_init(uint32_t baud) { (void)baud; }
bool hal_fc_uart1_pop_byte(uint8_t *b) { (void)b; return false; }
static uint8_t last_level = LL_TX_PWR_9_DBM;
bool c2_core_rf_high_active(void) { return last_level == LL_TX_PWR_9_DBM; }
bStatus_t LL_SetTxPowerLevel(uint8_t value) { last_level = value; return 0; }
bStatus_t RF_Shut(void) { return 0; }
static uint32_t channel;
static uint8_t sent_seq, sent_hop;
void RF_SetChannel(uint32_t ch) { channel = ch; }
bStatus_t RF_Rx(uint8_t *b, uint8_t n, uint8_t a, uint8_t c) {
    if (n == sizeof(last_ack)) memcpy(&last_ack, b, n);
    ++rx_calls;
    return busy;
}
bStatus_t RF_Tx(uint8_t *b, uint8_t n, uint8_t a, uint8_t c) {
    static c2_rc_pkt_t previous;
    if (n == sizeof(previous)) {
        const c2_rc_pkt_t *current = (const c2_rc_pkt_t *)b;
        sent_seq = current->seq;
        sent_hop = current->hop_idx;
        static uint32_t prev_ch;
        if (current->flags & C2_RC_FLAG_RETRY) {
            assert(prev_ch != channel && current->seq == previous.seq);
            previous.flags |= C2_RC_FLAG_RETRY;
            ++previous.retries;
            c2_rf_seal_control(&previous);
            assert(!memcmp(&previous, current, n));
        }
        prev_ch = channel;
        previous = *current;
    }
    ++tx_calls;
    return 0;
}
static void receive(uint8_t seq, bool valid, bool ack) {
    uint8_t bytes[2+sizeof(c2_rc_pkt_t)] = { (uint8_t)-45, sizeof(c2_rc_pkt_t) };
    c2_rc_cmd_t cmd = { .seq = seq, .hop_idx = seq & 15u };
    cmd.arm = remote_arm;
    c2_rf_pack_rc_power((c2_rc_pkt_t *)(bytes + 2), &cmd, 3900, remote_level);
    if (!valid) bytes[7] ^= 1;
    callback(RX_MODE_RX_DATA, 0, bytes);
    if (ack) callback(RX_MODE_TX_FINISH, 0, NULL);
    rx_mgr_poll(now);
}
static void exercise_relock(void) {
    uint8_t table[16];
    c2_rf_build_hop_table(g_fc_cfg.rf_fhss_seed, table);
    for (unsigned gap=1; gap<=66; ++gap) {
        rx_mgr_init();
        const rx_status_t *r=rx_mgr_get();
        now=UINT32_MAX-41000u;
        receive(240, true, true);
        uint32_t base=now;
        bool back=false;
        for (unsigned slot=1; slot<=gap+32; ++slot) {
            uint8_t seq=(uint8_t)(240u+slot);
            now=base+slot*C2_RF_PERIOD_US;
            rx_mgr_poll(now);
            if (slot>gap && channel==table[seq&15]) {
                receive(seq,true,true);
                assert(r->link_alive && r->raw.seq==seq);
                assert(slot-gap <= 21);
                if (gap<16) assert(slot==gap+1);
                back=true;
                break;
            }
            now+=1200u;
            rx_mgr_poll(now);
            now+=2400u;
            rx_mgr_poll(now);
        }
        assert(back);
        if (gap<=16) assert(!r->radio.outages);
        if (gap>=60) assert(r->radio.outages==1);
    }
}
static void exercise_link(void) {
    rx_mgr_init();
    const rx_status_t *r = rx_mgr_get();
    uint8_t table[16];
    c2_rf_build_hop_table(g_fc_cfg.rf_fhss_seed, table);
    uint16_t applied = 0;
    uint32_t slot = now;
    bool avoided = false, probed = false, missed_map = false;
    assert(!r->bind_mode && !c2_rf_mask_valid(31) && c2_rf_mask_valid(15));
    for (unsigned n=0; n<1150; ++n) {
        slot += 5000;
        now = slot;
        uint8_t hop = n&15u, seq = (uint8_t)n;
        uint8_t first = c2_rf_primary(hop,seq,applied);
        if (n && applied == r->radio.applied) assert(channel == table[first]);
        bool skip = n < 510 && first == 7;
        if (applied && first==7) probed=true;
        if (skip) {
            now += 1100u; rx_mgr_poll(now);
            assert(channel == table[c2_rf_backup(table,first,applied,seq)] && channel != table[first]);
            now = slot + C2_RETRY_US;
        }
        uint8_t data[2+sizeof(c2_rc_pkt_t)] = { (uint8_t)-54, sizeof(c2_rc_pkt_t) };
        c2_rc_pkt_t *pkt = (c2_rc_pkt_t *)(data+2);
        c2_rc_cmd_t cmd = { .seq=seq, .hop_idx=hop };
        c2_rf_pack_rc_power(pkt, &cmd, 3800, C2_PWR_HIGH);
        pkt->avoid=applied;
        if (skip) pkt->flags |= C2_RC_FLAG_RETRY;
        c2_rf_seal_control(pkt);
        uint16_t requested=last_ack.avoid;
        callback(RX_MODE_RX_DATA,0,data);
        callback(RX_MODE_TX_FINISH,0,NULL);
        rx_mgr_poll(now);
        assert(r->raw.seq == seq && r->link_alive);
        if (requested && !missed_map) missed_map=true;
        else applied=requested;
        if (n==500) avoided = r->radio.applied == (1u<<7);
    }
    assert(avoided && probed && missed_map && !r->radio.requested && !r->radio.applied);
    assert(r->radio.ch[7].missed>=24 && r->radio.changes==2 && !r->radio.outages);
    assert(r->radio.recovered>=24 && !r->duplicates);
    for (unsigned stage=1;stage<=4;stage++) {
        const unsigned delays[]={0,10000,30000,100000,300000};
        now=slot+delays[stage];
        rx_mgr_poll(now);
        assert(r->radio.stage==stage);
    }
    assert(r->radio.warnings==1 && r->radio.levels==1 && r->radio.outages==1);
    c2_rc_cmd_t c={.arm=true,.roll=-800,.pitch=600,.yaw=1000,.throttle=333,.mode=C2_MODE_ACRO};
    rx_mgr_guard_command(&c,29999);
    assert(c.roll==-800);
    rx_mgr_guard_command(&c,65000);
    assert(c.roll==-400 && c.pitch==300 && c.yaw==500 && c.throttle==333);
    rx_mgr_guard_command(&c,100000);
    assert(!c.roll && !c.pitch && !c.yaw && c.mode==C2_MODE_ANGLE_LOW && c.throttle==333 && c.arm);
}
static void tick(uint32_t t) { (void)t; ++ticks; }
int main(void) {
    uint8_t pool[16];
    c2_rf_build_hop_table(0x1234, pool);
    for (unsigned i=0; i<16; ++i) {
        uint16_t used = 0;
        for (unsigned j=0; j<256; j+=16) {
            uint8_t b = c2_rf_backup(pool, i, 0, j);
            assert(b != i && b < 16 && C2_ABS((int)pool[b]-pool[i])>=12);
            used |= 1u<<b;
            b = c2_rf_backup(pool, i, 0xA005, j);
            assert(b != i && !(0xA005 & (1u<<b)));
        }
        assert(used & (used-1u));
    }
    now = UINT32_MAX - 99u;
    timer = 300;
    rx_mgr_set_outputs_active(false);
    assert(stops == 0 && timer == 300);
    rx_mgr_set_outputs_active(true);
    rx_mgr_set_outputs_active(true);
    assert(stops == 1 && clears == 1 && !timer);
    now = 100;
    rx_mgr_set_outputs_active(false);
    assert(timer == 100);
    rx_mgr_set_outputs_active(true);
    now += 1000;
    timer_available = false;
    rx_mgr_set_outputs_active(false);
    assert(!timer);
    timer_available = true;
    rx_mgr_set_outputs_active(false);
    assert(timer == 1);
    now = 0;
    g_fc_cfg.fc_power = g_fc_cfg.rc_power = C2_PWR_DEFAULT;
    g_fc_cfg.rf_bound = 1;
    busy = 2;
    rx_mgr_init();
    const rx_status_t *rx = rx_mgr_get();
    assert(!rx->bind_mode && rx_calls == 1 && rx->rx_start_errors == 1);
    now = 999; rx_mgr_poll(now);
    assert(rx_calls == 1);
    busy = 0;
    now = 1000; rx_mgr_poll(now);
    assert(rx_calls == 2);
    now = 6000001; rx_mgr_poll(now);
    assert(!rx->bind_mode && !rx->link_alive);
    now = UINT32_MAX - 4999u;
    receive(255, true, true);
    assert(rx->link_alive && rx->raw.seq == 255);
    now += 5000;
    receive(0, true, true);
    assert(rx->link_alive && rx->raw.seq == 0 && rx->last_rx_us == 0);
    now = 5000; receive(0, true, true);
    assert(rx->duplicates == 1 && rx->last_rx_us == 0);
    now = 10000; receive(1, false, true);
    assert(rx->last_rx_us == 0 && rx->raw.seq == 0);
    now = C2_RF_LOSS_US-1; rx_mgr_poll(now);
    assert(rx->link_alive);
    now++; rx_mgr_poll(now);
    assert(!rx->link_alive && !rx->lq_pct);
    now = 300; rx_mgr_poll(now);
    assert(!rx->link_alive);
    receive(0,true,true);
    assert(!rx->link_alive);
    receive(1,true,false);
    assert(!rx->link_alive);
    now += 2501; rx_mgr_poll(now);
    assert(rx->link_alive && rx->ack_timeouts == 1);
    uint32_t last_good = rx->last_rx_us;
    now += 5000; receive(2,true,false);
    now += 30100; rx_mgr_poll(now);
    assert(rx->raw.seq==1 && rx->last_rx_us==last_good);
    /* FC requests only with a verified capable remote and both ends locked. */
    g_fc_cfg.rc_power = c2_power_code(-5);
    rx_mgr_update_telemetry(7600, C2_FC_STATE_DISARMED, 0, 0, 0, 0);
    receive(2, true, true);
    assert(c2_rf_verify_telem(&last_ack));
    remote_level = C2_PWR_DEFAULT;
    remote_arm = true;
    receive(3, true, true);
    assert(c2_rf_verify_telem(&last_ack));
    remote_arm = false;
    rx_mgr_set_outputs_active(true);
    receive(4, true, true);
    assert(c2_rf_verify_telem(&last_ack));
    rx_mgr_set_outputs_active(false);
    receive(5, true, true);
    assert(c2_rf_verify_power_ack(&last_ack));
    assert(last_ack.active_mode == g_fc_cfg.rc_power && last_ack.ack_seq == 5);
    remote_level = g_fc_cfg.rc_power;
    receive(6, true, true);
    assert(c2_rf_verify_telem(&last_ack) && rx->rc_power == remote_level);
    exercise_relock();
    exercise_link();
    rx_mgr_set_outputs_active(true);
    rx_mgr_start_bind();
    assert(!rx->bind_mode);
    rx_mgr_set_outputs_active(false);
    rx_mgr_start_bind();
    assert(!rx->link_alive && rx->bind_mode && !rx->lq_pct);
    rc_rf_init(true);
    c2_rc_cmd_t cmd = {0};
    for (int i = 1; i <= 270; i++) {
        rc_rf_send_200hz(&cmd, 3800, i*5);
        assert(tx_calls == (uint32_t)i/10u);
    }
    uint8_t ack[2+sizeof(c2_telem_pkt_t)] = {(uint8_t)-60, sizeof(c2_bind_pkt_t)};
    c2_rf_pack_bind((c2_bind_pkt_t *)(ack+2), C2_PKT_TYPE_BIND_ACK, 0x487e8919, 41, g_rc_cfg.rc_uid);
    callback(TX_MODE_RX_DATA, 0, ack);
    rc_rf_poll(1400); rc_rf_poll(1401);
    assert(rc_rf_take_bind_ok() && !rc_rf_take_bind_ok());
    memset(ack+2, 0, sizeof(c2_telem_pkt_t));
    ack[1] = sizeof(c2_telem_pkt_t);
    c2_rf_pack_telem((c2_telem_pkt_t *)(ack+2));
    callback(TX_MODE_RX_DATA, 0, ack);
    rc_rf_poll(UINT32_MAX-9);
    rc_rf_poll(289);
    assert(rc_rf_get_status()->linked);
    rc_rf_poll(290);
    assert(!rc_rf_get_status()->linked);
    assert(last_level == LL_TX_PWR_9_DBM && !c2_power_apply(C2_PWR_HIGH));
    assert(!c2_power_code(5) && !c2_power_code(-21) && !c2_power_valid(14) && c2_power_code(9)==13);
    c2_rc_pkt_t packet;
    c2_rc_cmd_t unpacked;
    cmd.throttle = 1000;
    for (uint8_t i = 1; i <= 13; ++i) {
        c2_rf_pack_rc_power(&packet, &cmd, 3800, i);
        assert(c2_rf_unpack_rc(&packet, &unpacked) && unpacked.throttle == 1000);
        assert((packet.ch_packed[5] >> 4) == i);
        packet.ch_packed[5] ^= 0x10;
        assert(!c2_rf_unpack_rc(&packet, &unpacked));
    }
    c2_telem_pkt_t *p = (c2_telem_pkt_t *)(ack+2);
    p->fc_state = C2_FC_STATE_DISARMED;
    p->ack_seq = 0;
    c2_rf_pack_power_ack(p, c2_power_code(-5));
    assert(!c2_rf_verify_telem(p) && c2_rf_verify_power_ack(p));
    for (unsigned i=0; i<4; ++i) {
        if (i == 2) p->crc16 ^= 1;
        callback(TX_MODE_RX_DATA, 0, ack);
        rc_rf_poll(500+i*5);
        cmd.arm = (i == 1);
        cmd.throttle = i == 0 ? 1000 : 0;
        rc_rf_send_200hz(&cmd, 3800, 501+i*5);
        assert(last_level == (i < 3 ? LL_TX_PWR_9_DBM : LL_TX_PWR_MINUS_5_DBM));
        if (i == 2) p->crc16 ^= 1;
    }
    for (unsigned i=0; i<10; ++i) {
        p->ack_seq = 3+i;
        c2_rf_pack_power_ack(p, C2_PWR_HIGH);
        callback(TX_MODE_RX_DATA, 0, ack);
        rc_rf_poll(530+i*5);
        cmd.arm = (i==3);
        rc_rf_send_200hz(&cmd,3800,531+i*5);
        assert(rc_rf_get_status()->power_restart == (i==9));
        assert(last_level == LL_TX_PWR_MINUS_5_DBM);
    }
    last_level = LL_TX_PWR_9_DBM;
    rc_rf_init(false);
    uint32_t sent = tx_calls;
    now = UINT32_MAX-500;
    rc_rf_send_200hz(&cmd, 3800, 600);
    now += C2_RETRY_US-1u; rc_rf_poll(601);
    assert(tx_calls == sent+1);
    now++; rc_rf_poll(601); rc_rf_poll(601);
    assert(tx_calls == sent+2);
    now += 5000u-C2_RETRY_US; rc_rf_send_200hz(&cmd,3800,605);
    now += C2_RETRY_END_US; rc_rf_poll(607);
    assert(tx_calls == sent+3);
    now += 5000u-C2_RETRY_END_US; rc_rf_send_200hz(&cmd,3800,610);
    c2_rf_pack_telem(p);
    callback(TX_MODE_RX_DATA, 0, ack);
    now += C2_RETRY_US; rc_rf_poll(611);
    assert(tx_calls == sent+4);
    uint32_t anchor = UINT32_MAX-8000u;
    uint8_t hop = sent_hop, seq = sent_seq;
    rc_rf_sync_slots(anchor+5600u, &anchor);
    assert(anchor == UINT32_MAX-8000u);
    rc_rf_sync_slots(anchor+12600u, &anchor);
    assert(anchor==1999u);
    now=6999; rc_rf_send_200hz(&cmd,3800,615);
    assert(sent_hop==((hop+3)&15) && sent_seq==(uint8_t)(seq+3));
    timer=150; now=300;
    rc_rf_flight(true);
    assert(!timer);
    now=400; rc_rf_flight(false);
    assert(timer==50);
    rc_rf_flight(true); now+=500;
    timer_available=false; rc_rf_flight(false); assert(!timer);
    timer_available=true; rc_rf_flight(false); assert(timer==1);
    c2_scheduler_t sched;
    c2_sched_init(&sched);
    now = UINT32_MAX-99;
    assert(c2_sched_add(&sched, "test", tick, 0) < 0);
    assert(c2_sched_add(&sched, "test", tick, 5000) == 0);
    c2_sched_run(&sched, 5050);
    c2_sched_run(&sched, 9900);
    assert(ticks == 2);
    c2_sched_run(&sched, 39900);
    c2_sched_run(&sched, 39901);
    assert(ticks == 3);
    return 0;
}

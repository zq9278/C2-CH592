/* Host test. Link the real calibration, math and RF codec with mock ADC/flash. */
#include "input/stick_input.h"
#include "rc_config.h"
#include "protocol/msp_cli.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

rc_config_t g_rc_cfg;
static uint16_t adc[4];
static bool flash_ok;
static int writes;
void hal_rc_adc_read_sticks(uint16_t out[4]) { memcpy(out, adc, sizeof(adc)); }
bool rc_config_save(void) { writes++; return flash_ok; }

static const c2_cal_pkt_t *sample(int n, uint16_t axes, uint16_t thr, bool arm) {
    adc[0] = adc[1] = adc[2] = axes;
    adc[3] = thr;
    const c2_cal_pkt_t *p = NULL;
    while (n--) p = rc_stick_cal_sample(arm);
    return p;
}
static size_t bytes;
static void capture(const char *s, size_t n) {
    assert(s[n-1] == '\n');
    bytes = n;
}

int main(void) {
    g_rc_cfg.rf_bound = 1;
    g_rc_cfg.trim_roll_d10 = -5;
    rc_config_t old = g_rc_cfg;
    rc_stick_cal_begin();
    assert(!rc_stick_cal_finish_and_save());
    assert(sample(105,2350,1600,true)->center_count == 0);
    sample(70,2350,1600,false);
    assert(sample(2,2600,1600,false)->center_count == 0);
    assert(sample(99,2350,1600,false)->phase == C2_CAL_CENTER);
    assert(sample(1,2350,1600,false)->phase == C2_CAL_SWEEP);
    sample(1,4095,4095,false);
    assert(sample(3,2350,1600,false)->high[0] == 2350);
    assert(sample(20,3100,3100,false)->complete_mask == 8);
    assert(!rc_stick_cal_finish_and_save());
    assert(sample(20,1600,3100,false)->complete_mask == 15);
    assert(sample(60,2350,2900,false)->phase == C2_CAL_RETURN);
    assert(!rc_stick_cal_finish_and_save());
    sample(60,2350,1600,true);
    assert(!rc_stick_cal_finish_and_save() && writes == 0);
    const c2_cal_pkt_t *p = sample(45,2350,1600,false);
    assert(p->phase == C2_CAL_READY);
    assert(!rc_stick_cal_finish_and_save() && p->phase == C2_CAL_WRITE_ERROR);
    assert(!memcmp(&old,&g_rc_cfg,sizeof(old)));
    flash_ok = true;
    assert(rc_stick_cal_finish_and_save() && p->phase == C2_CAL_SAVED);
    assert(!rc_stick_cal_finish_and_save() && writes == 2);
    assert(g_rc_cfg.rf_bound && g_rc_cfg.trim_roll_d10 == -5);
    assert(g_rc_cfg.stick_mid[0] == 2350 && g_rc_cfg.stick_mid[3] == 2350);
    rc_stick_state_t sticks;
    rc_stick_init();
    rc_stick_update_200hz(&sticks);
    assert(!sticks.roll && !sticks.pitch && !sticks.yaw && !sticks.throttle);
    c2_cal_pkt_t packet = *p;
    c2_rf_pack_cal(&packet,15);
    assert(c2_rf_verify_cal(&packet));
    packet.low[2]++;
    assert(!c2_rf_verify_cal(&packet));
    c2_cli_printf(capture,"%0250d\n",1);
    assert(bytes == 251);
    puts("PASS: calibration, interlocks, flash retry, RC mapping, RF status and CLI");
    return 0;
}

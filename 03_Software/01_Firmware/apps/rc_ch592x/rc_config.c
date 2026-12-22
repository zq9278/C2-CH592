#include "rc_config.h"
#include "ch592_core.h"
#include "core/kv_store.h"
#include "protocol/rf_protocol.h"
#include <string.h>

rc_config_t g_rc_cfg;

void rc_config_set_defaults(rc_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));

    uint8_t mac[6];
    c2_get_mac(mac);
    cfg->rf_bound       = 0u;
    cfg->rf_access_addr = C2_BIND_ACCESS_ADDR;
    cfg->rf_fhss_seed   = 0x1234u;
    cfg->rc_uid         = (uint16_t)(((uint16_t)mac[4] << 8) | mac[5]);

    /*
     * CH592 ADC -12 dB (1/4 PGA) nominal 0..3.3V range spans roughly ~1536..3150 counts
     * (center ~2340). Users should run the built-in Stick Calibration Wizard (TRIM_OK + PWR).
     * Note JS1 (Left) and JS2 (Right) are mounted 180 deg opposite on C2-Remoter V2.0 PCB.
     */
    for (int i = 0; i < 4; i++) {
        cfg->stick_min[i] = 1600u;
        cfg->stick_mid[i] = 2350u;
        cfg->stick_max[i] = 3100u;
    }
    cfg->stick_invert[0] = 0u; /* Roll  (JS2 X) */
    cfg->stick_invert[1] = 1u; /* Pitch (JS2 Y) */
    cfg->stick_invert[2] = 1u; /* Yaw   (JS1 X) */
    cfg->stick_invert[3] = 0u; /* Thr   (JS1 Y) */

    cfg->deadband         = 30u;
    cfg->expo_pct         = 30u;
    cfg->trim_roll_d10    = 0;
    cfg->trim_pitch_d10   = 0;
    cfg->default_mode     = C2_MODE_ANGLE_LOW;
    cfg->default_led_mode = C2_LED_MODE_STATUS;
}

bool rc_config_load(void) {
    rc_config_set_defaults(&g_rc_cfg);
    return c2_kv_load(RC_CFG_MAGIC, RC_CFG_SCHEMA_VER, &g_rc_cfg, sizeof(g_rc_cfg));
}

bool rc_config_save(void) {
    return c2_kv_save(RC_CFG_MAGIC, RC_CFG_SCHEMA_VER, &g_rc_cfg, sizeof(g_rc_cfg));
}

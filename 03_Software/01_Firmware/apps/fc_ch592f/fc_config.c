#include "fc_config.h"
#include "board_fc_v2.h"
#include "ch592_core.h"
#include "core/kv_store.h"
#include "protocol/rf_protocol.h"
#include <string.h>
#include <stddef.h>
#include "protocol/rf_power.h"

fc_config_t g_fc_cfg;

void fc_config_set_defaults(fc_config_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));

    /* Derive factory unique RF identity from CH592 MAC */
    uint8_t mac[6];
    c2_get_mac(mac);
    cfg->rf_bound       = 0u;
    cfg->rf_access_addr = c2_rf_derive_access_addr(mac);
    cfg->rf_fhss_seed   = (uint16_t)(((uint16_t)mac[4] << 8) | mac[5]);
    cfg->rx_src         = C2_RX_SRC_RF_PHY; /* Default to internal RF_PHY + UART1 115200 telemetry */

    /* Hardware V2.0 defaults (WS2812 D5 = Nose) */
    cfg->imu_align     = FC_DEFAULT_IMU_ALIGN;
    cfg->motor_map[0]  = FC_MOTOR_IDX_M1_FL; /* Logical FL -> M1 (PB4) */
    cfg->motor_map[1]  = FC_MOTOR_IDX_M2_RL; /* Logical RL -> M2 (PB7) */
    cfg->motor_map[2]  = FC_MOTOR_IDX_M3_FR; /* Logical FR -> M3 (PA9) */
    cfg->motor_map[3]  = FC_MOTOR_IDX_M4_RR; /* Logical RR -> M4 (PA11) */
    cfg->yaw_props_out = 0u;
    cfg->fc_power = cfg->rc_power = C2_PWR_DEFAULT;
    cfg->ws2812_count  = FC_WS2812_DEFAULT_LEDS;

    /* Filters */
    cfg->gyro_lpf_hz   = 100u;
    cfg->dterm_lpf_hz  = 70u;
    cfg->acc_lpf_hz    = 20u;

    /* Starting PID gains tuned for 190mm 2S brushed coreless quad (output scale: +/-1000) */
    cfg->rate_roll  = (fc_pid_gains_t){ .kp = 1.65f, .ki = 1.20f, .kd = 0.022f, .kff = 0.15f, .i_limit = 220.0f };
    cfg->rate_pitch = (fc_pid_gains_t){ .kp = 1.75f, .ki = 1.25f, .kd = 0.024f, .kff = 0.15f, .i_limit = 220.0f };
    cfg->rate_yaw   = (fc_pid_gains_t){ .kp = 2.80f, .ki = 1.80f, .kd = 0.000f, .kff = 0.10f, .i_limit = 250.0f };

    cfg->angle_kp           = 4.5f;
    cfg->max_angle_low_deg  = 20.0f;
    cfg->max_angle_high_deg = 40.0f;
    cfg->max_rate_acro_dps  = 450.0f;
    cfg->max_rate_yaw_dps   = 240.0f;

    /* 2S Brushed Power & Protection */
    cfg->motor_idle_duty = 120u;  /* 6% of 2000 */
    cfg->vbat_comp_en    = 1u;
    cfg->vbat_nom_mv     = 7400u;
    cfg->vbat_warn_mv    = 7000u;
    cfg->vbat_crit_mv    = 6600u;
    cfg->vbat_scale_pm   = 1000u;
}

bool fc_config_load(void) {
    fc_config_set_defaults(&g_fc_cfg);
    bool ok = c2_kv_load(FC_CFG_MAGIC, FC_CFG_SCHEMA_VER, &g_fc_cfg, sizeof(g_fc_cfg));
    if (!ok) {
        ok = c2_kv_load(FC_CFG_MAGIC, 2u, &g_fc_cfg, offsetof(fc_config_t, fc_power));
    }
    /* Older v2/v3 records used D5 alone. Migrate in RAM without a flash write. */
    if (g_fc_cfg.ws2812_count <= 1u || g_fc_cfg.ws2812_count > FC_WS2812_MAX_LEDS)
        g_fc_cfg.ws2812_count = FC_WS2812_DEFAULT_LEDS;
    if (!c2_power_valid(g_fc_cfg.fc_power)) g_fc_cfg.fc_power = C2_PWR_DEFAULT;
    if (!c2_power_valid(g_fc_cfg.rc_power)) g_fc_cfg.rc_power = C2_PWR_DEFAULT;
    /* Lock RX source to internal RF_PHY so UART1 (J9) is always dedicated to 115200 telemetry/CLI */
    g_fc_cfg.rx_src = C2_RX_SRC_RF_PHY;
    return ok;
}

bool fc_config_save(void) {
    return c2_kv_save(FC_CFG_MAGIC, FC_CFG_SCHEMA_VER, &g_fc_cfg, sizeof(g_fc_cfg));
}

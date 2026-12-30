#ifndef C2_RF_POWER_H
#define C2_RF_POWER_H
#include "ch592_core.h"

/* Stable 4-bit wire IDs. Zero is reserved for older firmware / no confirmation. */
#define C2_PWR_HIGH 13u
#define C2_PWR_DEFAULT C2_PWR_HIGH
/* ID 13 is configured in the WCH HAL at boot only. */
static const int8_t c2_power_dbm[] = {0, -20, -15, -10, -8, -5, -3, -1, 0, 1, 2, 3, 4, 9};
static inline bool c2_power_valid(uint8_t code) {
    return code && code < sizeof(c2_power_dbm);
}
static inline uint8_t c2_power_code(int dbm) {
    for (uint8_t i = 1; i < sizeof(c2_power_dbm); ++i)
        if (dbm == c2_power_dbm[i]) return i;
    return 0;
}
/* Change only between RF_Shut and starting the next RX or TX. */
static inline bool c2_power_apply(uint8_t code) {
    static const uint8_t levels[] = {
        0, LL_TX_PWR_MINUS_20_DBM, LL_TX_PWR_MINUS_15_DBM, LL_TX_PWR_MINUS_10_DBM,
        LL_TX_PWR_MINUS_8_DBM, LL_TX_PWR_MINUS_5_DBM, LL_TX_PWR_MINUS_3_DBM,
        LL_TX_PWR_MINUS_1_DBM, LL_TX_PWR_0_DBM, LL_TX_PWR_1_DBM, LL_TX_PWR_2_DBM,
        LL_TX_PWR_3_DBM, LL_TX_PWR_4_DBM
    };
    _Static_assert(sizeof(levels) + 1u == sizeof(c2_power_dbm), "power table size");
    return code > 0 && code < C2_PWR_HIGH && LL_SetTxPowerLevel(levels[code]) == 0;
}
#endif

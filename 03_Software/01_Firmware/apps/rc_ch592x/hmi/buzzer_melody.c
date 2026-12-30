#include "hmi/buzzer_melody.h"
#include "hal_rc_periph.h"

/* Keep ordinary trim and mode sounds muted. Power events are explicit feedback. */
#define RC_POWER_SOUNDS_ONLY  1

typedef struct {
    uint16_t freq_hz;
    uint16_t dur_ms;
} buzz_note_t;

/* Notes centered around BZ1 1207 passive piezo peak efficiency (2.6 ~ 4.4 kHz) */
static const buzz_note_t s_mel_pwr_on[]    = { {2637, 80}, {3136, 80}, {3951, 140}, {0, 0} };
static const buzz_note_t s_mel_pwr_off[]   = { {3951, 80}, {3136, 80}, {2637, 160}, {0, 0} };
static const buzz_note_t s_mel_arm[]       = { {3136, 70}, {0, 30}, {4186, 120}, {0, 0} };
static const buzz_note_t s_mel_disarm[]    = { {4186, 70}, {0, 30}, {2960, 120}, {0, 0} };
static const buzz_note_t s_mel_mode1[]     = { {3520, 60}, {0, 0} };
static const buzz_note_t s_mel_mode2[]     = { {3520, 60}, {0, 50}, {3520, 60}, {0, 0} };
static const buzz_note_t s_mel_mode3[]     = { {3520, 60}, {0, 50}, {3520, 60}, {0, 50}, {4186, 80}, {0, 0} };
static const buzz_note_t s_mel_click[]     = { {4000, 30}, {0, 0} };
static const buzz_note_t s_mel_trim[]      = { {3700, 25}, {0, 0} };
static const buzz_note_t s_mel_trim_ctr[]  = { {4200, 110}, {0, 0} };
static const buzz_note_t s_mel_trim_lim[]  = { {2200, 100}, {0, 0} };
static const buzz_note_t s_mel_bind_ok[]   = { {3136, 60}, {3520, 60}, {3951, 60}, {4435, 140}, {0, 0} };
static const buzz_note_t s_mel_warn[]      = { {2400, 80}, {0, 60}, {2400, 80}, {0, 60}, {2400, 80}, {0, 0} };
static const buzz_note_t s_mel_low_rc[]    = { {3000, 120}, {0, 0} };
static const buzz_note_t s_mel_low_fc[]    = { {4000, 70}, {0, 50}, {4000, 70}, {0, 0} };
static const buzz_note_t s_mel_crit_fc[]   = { {4200, 60}, {0, 40}, {4200, 60}, {0, 40}, {4200, 80}, {0, 0} };

static const buzz_note_t *s_cur_seq    = NULL;
static uint8_t            s_note_idx   = 0;
static uint32_t           s_note_end   = 0;

void rc_buzzer_init(void) {
    s_cur_seq = NULL;
    hal_rc_buzzer_tone(0);
}

void rc_buzzer_play(rc_melody_id_t id) {
#if RC_POWER_SOUNDS_ONLY
    if (id != BUZZ_POWER_ON && id != BUZZ_POWER_OFF && id != BUZZ_POWER_DENIED) return;
#endif
    switch (id) {
        case BUZZ_POWER_ON:       s_cur_seq = s_mel_pwr_on;   break;
        case BUZZ_POWER_OFF:      s_cur_seq = s_mel_pwr_off;  break;
        case BUZZ_ARM:            s_cur_seq = s_mel_arm;      break;
        case BUZZ_DISARM:         s_cur_seq = s_mel_disarm;   break;
        case BUZZ_MODE_1:         s_cur_seq = s_mel_mode1;    break;
        case BUZZ_MODE_2:         s_cur_seq = s_mel_mode2;    break;
        case BUZZ_MODE_3:         s_cur_seq = s_mel_mode3;    break;
        case BUZZ_CLICK:          s_cur_seq = s_mel_click;    break;
        case BUZZ_TRIM_STEP:      s_cur_seq = s_mel_trim;     break;
        case BUZZ_TRIM_CENTER:    s_cur_seq = s_mel_trim_ctr; break;
        case BUZZ_TRIM_LIMIT:     s_cur_seq = s_mel_trim_lim; break;
        case BUZZ_BIND_OK:        s_cur_seq = s_mel_bind_ok;  break;
        case BUZZ_POWER_DENIED:
        case BUZZ_WARN_INTERLOCK: s_cur_seq = s_mel_warn;     break;
        case BUZZ_LOW_BAT_RC:     s_cur_seq = s_mel_low_rc;   break;
        case BUZZ_LOW_BAT_FC:     s_cur_seq = s_mel_low_fc;   break;
        case BUZZ_CRIT_BAT_FC:    s_cur_seq = s_mel_crit_fc;  break;
        default:                  s_cur_seq = NULL; hal_rc_buzzer_tone(0); return;
    }
    s_note_idx = 0;
    s_note_end = 0; /* Start immediately on next update */
}

void rc_buzzer_update_50hz(uint32_t now_ms) {
    if (!s_cur_seq) return;

    if (s_note_end == 0u || (int32_t)(now_ms - s_note_end) >= 0) {
        const buzz_note_t *n = &s_cur_seq[s_note_idx];
        if (n->dur_ms == 0u) {
            s_cur_seq = NULL;
            hal_rc_buzzer_tone(0);
            return;
        }
        hal_rc_buzzer_tone(n->freq_hz);
        s_note_end = now_ms + n->dur_ms;
        s_note_idx++;
    }
}

bool rc_buzzer_is_busy(void) {
    return (s_cur_seq != NULL);
}

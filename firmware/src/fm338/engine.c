/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <stddef.h>

enum { FM_BASS_A, FM_BASS_B, FM_808, FM_909, FM_TRACKS };
enum { FM_STEPS = 16, FM_BANKS = 4, FM_PATTERNS = 8, FM_ROWS = 256, FM_LEGACY_ROWS = 16, FM_ARRANGE_ROWS = 16 };
enum { FM_WAVE_SAW, FM_WAVE_SQUARE, FM_WAVE_TRIANGLE, FM_WAVE_SINE, FM_WAVE_COUNT };
enum { FM_GATE = 1, FM_ACCENT = 2, FM_SLIDE = 4, FM_TIE = 8 };
enum { FM_808_ACC = 16, FM_909_LANES = 11 };
enum { FM_PATTERN, FM_SONG };
enum { FM_SAVE_SONG_SPACE = -20 };
enum { FM_CH_ON = 1, FM_CH_DIST = 2 };
enum { FM_FX_DELAY = 1, FM_FX_COMP = 2, FM_FX_MASTER = 4 };
enum { FM_DLY_SIZE = 16384 };
enum { FM_PCF_FREQ_DEFAULT = 32, FM_PCF_Q_DEFAULT = 28, FM_PCF_DEC_DEFAULT = 76,
       FM_COMP_THRESHOLD_DEFAULT = 58, FM_909_ATTACK_DEFAULT = 64, FM_909_SNAP_DEFAULT = 64 };

typedef struct { uint8_t note, flags; } fm_bass_step_t;
typedef struct { uint16_t hit, strong, flam; } fm_909_step_t;
typedef struct {
    fm_bass_step_t bass[2][FM_PATTERNS][FM_STEPS];
    uint32_t drum808[FM_PATTERNS][FM_STEPS];
    fm_909_step_t drum909[FM_PATTERNS][FM_STEPS];
    uint8_t length[FM_TRACKS][FM_PATTERNS];
} fm_bank_t;
typedef struct { uint8_t cut, res, env, decay, accent, wave; int8_t tune; } fm_acid_t;
typedef struct { uint8_t level, send, drive, pcf; int8_t pan; } fm_channel_t;
typedef struct { uint8_t level, decay, tone; int8_t tune; } fm_drum_param_t;
typedef struct {
    uint16_t bpm;
    uint8_t swing, delay_steps, feedback, comp, flam_ms, pcf_rate, pcf_depth, accent808;
    /* Keep the original save layout and automation parameter IDs stable. */
    uint8_t legacy_arrangement[FM_LEGACY_ROWS][FM_TRACKS], legacy_bars;
    fm_acid_t bass[2];
    fm_channel_t channel[FM_TRACKS];
    fm_drum_param_t drums[2][16];
    uint8_t pcf_freq, pcf_q, pcf_decay, pcf_mode, pcf_pattern;
    int8_t delay_pan;
    uint8_t delay_triplet, dist_shape[FM_TRACKS], comp_threshold, kick909_attack, snare909_snap;
    /* Zero selects the built-in PCF pattern. Track sources are numbered 1–4. */
    uint8_t pcf_source[FM_TRACKS];
    uint8_t channel_switch[FM_TRACKS], fx_switch;
} fm_settings_t;
typedef struct {
    fm_settings_t settings;
    fm_bank_t bank[FM_BANKS];
    uint8_t arrangement[FM_ROWS][FM_TRACKS];
    uint16_t bars;
    uint8_t selected[FM_TRACKS], queued[FM_TRACKS], play_step[FM_TRACKS];
    uint8_t playing, mode, bar, row, auto_arm;
    uint8_t song_pattern[FM_TRACKS], song_queue[FM_TRACKS], song_pending, song_performed;
    uint32_t frames_left, ticks;
} fm_song_t;

#ifdef __APPLE__
#define FM_POOL
#else
#define FM_POOL __attribute__((section(".pool")))
#endif
static fm_song_t fm FM_POOL;
static const char *const FM_LANES[2][17] = {
    {"BD", "SD", "LT", "MT", "HT", "RS", "CP", "CB", "CY", "OH", "CH", "LC", "MC", "HC", "CL", "MA", "AC"},
    {"BD", "SD", "LT", "MT", "HT", "RS", "CP", "CH", "OH", "CR", "RD"},
};

typedef struct {
    const int8_t *pcm, *secondary;
    uint16_t count, secondary_count;
} fm338_sample_t;
#include "fm338_drums.h"

typedef struct {
    int32_t increment, target, pole[4], envelope, amp, accent_env, dc;
    uint32_t phase, gate_frames;
} fm_osc_t;
typedef struct {
    uint32_t pos, increment;
    int32_t tone, level;
    uint16_t flam;
    uint8_t velocity;
} fm_hit_t;

static fm_osc_t fm_osc[2];
static fm_hit_t fm_hit[2][16];
static uint32_t fm_active[2];
static int16_t fm_delay[FM_DLY_SIZE] FM_POOL;
static uint32_t fm_delay_pos, fm_delay_clock;
static int32_t fm_delay_out, fm_comp_env, fm_comp_gain;
static int32_t fm_pcf_low[FM_TRACKS], fm_pcf_band[FM_TRACKS], fm_pcf_env[FM_TRACKS];
static uint32_t fm_pcf_last[FM_TRACKS], fm_pcf_hits;
static uint8_t fm_pcf_last_source[FM_TRACKS];
static uint8_t fm_bass_hold[2], fm_bass_gate[2], fm_midi_note[2];
#define FM_HELD_GATE UINT32_MAX
/* Published once per audio block for the Master and Compressor meters. */
static volatile uint16_t fm_peak[2];
static volatile uint8_t fm_reduction;

static int32_t fm_limit(int32_t value, int32_t low, int32_t high)
{
    return value < low ? low : value > high ? high : value;
}

#include "automation.c"
#include "step_fx.c"

static int fm_channel_enabled(uint32_t track)
{
    return (fm.settings.channel_switch[track] & FM_CH_ON) != 0;
}

static void fm_switch_defaults(fm_settings_t *s, int legacy)
{
    for (uint32_t track = 0; track < FM_TRACKS; track++)
        s->channel_switch[track] = FM_CH_ON | (legacy ? FM_CH_DIST : 0);
    s->fx_switch = FM_FX_MASTER | FM_FX_DELAY | (legacy ? FM_FX_COMP : 0);
}

static fm_bank_t *fm_pattern_bank(uint32_t pattern) { return &fm.bank[pattern / FM_PATTERNS]; }
static uint32_t fm_pattern_slot(uint32_t pattern) { return pattern % FM_PATTERNS; }

static void fm_effect_defaults(fm_settings_t *s)
{
    s->pcf_freq = FM_PCF_FREQ_DEFAULT;
    s->pcf_q = FM_PCF_Q_DEFAULT;
    s->pcf_decay = FM_PCF_DEC_DEFAULT;
    s->pcf_mode = s->pcf_pattern = 0;
    s->delay_pan = 0;
    s->delay_triplet = 0;
    memset(s->dist_shape, 0, sizeof s->dist_shape);
    s->comp_threshold = FM_COMP_THRESHOLD_DEFAULT;
    s->kick909_attack = FM_909_ATTACK_DEFAULT;
    s->snare909_snap = FM_909_SNAP_DEFAULT;
}

static void fm_pcf_reset_envelopes(void)
{
    memset(fm_pcf_env, 0, sizeof fm_pcf_env);
    memset(fm_pcf_last, 0xFF, sizeof fm_pcf_last);
    memset(fm_pcf_last_source, 0xFF, sizeof fm_pcf_last_source);
    fm_pcf_hits = 0;
}

static void fm_reset_patterns(void)
{
    memset(fm.bank, 0, sizeof fm.bank);
    memset(fm_locks, 0, sizeof fm_locks);
    for (uint32_t bank = 0; bank < FM_BANKS; bank++) {
        memset(fm.bank[bank].length, FM_STEPS, sizeof fm.bank[bank].length);
        for (uint32_t track = 0; track < 2; track++)
            for (uint32_t p = 0; p < FM_PATTERNS; p++)
                for (uint32_t step = 0; step < FM_STEPS; step++)
                    fm.bank[bank].bass[track][p][step].note = 36;
    }
}

static void fm_reset(void)
{
    memset(&fm, 0, sizeof fm);
    fm_automation.count = 0;
    memset(fm_osc, 0, sizeof fm_osc);
    memset(fm_hit, 0, sizeof fm_hit);
    memset(fm_active, 0, sizeof fm_active);
    memset(fm_delay, 0, sizeof fm_delay);
    fm_delay_pos = fm_delay_clock = 0;
    fm_delay_out = fm_comp_env = 0;
    fm_comp_gain = 128;
    fm_peak[0] = fm_peak[1] = fm_reduction = 0;
    memset(fm_pcf_low, 0, sizeof fm_pcf_low);
    memset(fm_pcf_band, 0, sizeof fm_pcf_band);
    fm_pcf_reset_envelopes();
    memset(fm_bass_hold, 0, sizeof fm_bass_hold);
    memset(fm_bass_gate, 0, sizeof fm_bass_gate);
    memset(fm_midi_note, 0xFF, sizeof fm_midi_note);
    fm_effect_defaults(&fm.settings);
    fm_switch_defaults(&fm.settings, 0);
    fm.settings.bpm = 128;
    fm.settings.swing = 0;
    fm.settings.delay_steps = 3;
    fm.settings.feedback = 48;
    fm.settings.flam_ms = 20;
    fm.settings.accent808 = 31;
    fm.settings.pcf_rate = 1;
    fm.settings.pcf_depth = 56;
    fm.bars = 4;
    fm.settings.bass[0] = (fm_acid_t){47, 89, 75, 58, 85, 0, 0};
    fm.settings.bass[1] = (fm_acid_t){30, 76, 59, 49, 73, 1, 0};
    for (uint32_t track = 0; track < FM_TRACKS; track++)
        fm.settings.channel[track] = (fm_channel_t){(uint8_t)(track == FM_BASS_B ? 66 : 93),
            (uint8_t)(track == FM_BASS_A ? 32 : 0), 0, 0, (int8_t)(track == FM_BASS_B ? 13 : 0)};
    for (uint32_t kit = 0; kit < 2; kit++)
        for (uint32_t lane = 0; lane < 16; lane++)
            fm.settings.drums[kit][lane] = (fm_drum_param_t){92, 127, 85, 0};
    fm_reset_patterns();
    fm_auto_rewind();
}

static void fm_transport(uint32_t playing)
{
    fm.playing = (uint8_t)(playing != 0);
    fm.ticks = fm.frames_left = fm_step_frames = 0;
    fm_pcf_reset_envelopes();
    fm_auto_rewind();
    fm.bar = fm.row;
    fm.song_pending = fm.song_performed = 0;
    memcpy(fm.song_pattern, fm.arrangement[fm.bar], sizeof fm.song_pattern);
    for (uint32_t track = 0; track < FM_TRACKS; track++) {
        fm.selected[track] = fm.queued[track];
        fm.play_step[track] = FM_STEPS - 1;
    }
    for (uint32_t track = 0; track < FM_808; track++)
        if (fm_osc[track].gate_frames != FM_HELD_GATE)
            memset(&fm_osc[track], 0, sizeof fm_osc[track]);
    memset(fm_bass_hold, 0, sizeof fm_bass_hold);
    memset(fm_bass_gate, 0, sizeof fm_bass_gate);
    memset(fm_midi_note, 0xFF, sizeof fm_midi_note);
    memset(fm_active, 0, sizeof fm_active);
}

static uint32_t fm_current_pattern(uint32_t track)
{
    return fm.mode == FM_SONG ? fm.song_pattern[track] : fm.selected[track];
}

static uint8_t fm_shift_pattern(uint32_t pattern, int32_t delta, int banks)
{
    if (banks) {
        uint32_t bank = (uint32_t)fm_limit((int32_t)(pattern / FM_PATTERNS) + delta, 0, FM_BANKS - 1);
        return (uint8_t)(bank * FM_PATTERNS + fm_pattern_slot(pattern));
    }
    return (uint8_t)fm_limit((int32_t)pattern + delta, 0, FM_BANKS * FM_PATTERNS - 1);
}

static void fm_queue_song_pattern(uint32_t track, int32_t delta, int banks)
{
    uint32_t bit = 1u << track;
    uint8_t current = fm.song_pending & bit ? fm.song_queue[track] : fm.song_pattern[track];
    uint8_t next = fm_shift_pattern(current, delta, banks);
    if (next != current) {
        fm.song_queue[track] = next;
        fm.song_pending |= (uint8_t)bit;
    }
}

static uint32_t fm_song_edit_pattern(uint32_t bar, uint32_t track)
{
    uint32_t bit = 1u << track;
    if (bar == fm.bar)
        return fm.song_pattern[track];
    if (bar == (fm.bar + 1u) % fm.bars) {
        if (fm.song_pending & bit)
            return fm.song_queue[track];
        if (bar && (fm.song_performed & bit))
            return fm.song_pattern[track];
    }
    return fm.arrangement[bar][track];
}

static void fm_song_start_bar(uint32_t tick)
{
    if (tick) {
        fm.bar = (uint8_t)((fm.bar + 1u) % fm.bars);
        if (!fm.bar)
            fm.song_performed = 0;
    }
    for (uint32_t track = 0; track < FM_TRACKS; track++) {
        uint32_t bit = 1u << track;
        uint8_t *slot = &fm.arrangement[fm.bar][track];
        if (fm.song_pending & bit) {
            fm.song_pattern[track] = fm.song_queue[track];
            if (fm.auto_arm)
                fm.song_performed |= (uint8_t)bit;
        } else if (!(fm.song_performed & bit)) {
            fm.song_pattern[track] = *slot;
        }
        if (fm.auto_arm && (fm.song_performed & bit))
            *slot = fm.song_pattern[track];
    }
    fm.song_pending = 0;
}

static const fm_settings_t *fm_lock_sound(void)
{
    const fm_settings_t *base = fm_sounding();
    const fm_settings_t *result = base;
    if (!fm.playing || !fm.ticks) return result;
    for (uint32_t track = 0; track < FM_TRACKS; track++) {
        uint32_t pattern = fm_current_pattern(track);
        const fm_lock_bank_t *bank = &fm_locks[pattern / FM_PATTERNS];
        uint32_t pos = fm_lock_position(pattern, fm.play_step[track]);
        for (uint32_t i = fm_lock_find(bank, pos, 0);
             i < bank->count && bank->points[i].position == pos; i++) {
            const fm_lock_t *lock = &bank->points[i];
            if (fm_lock_track(lock->target) != (int32_t)track)
                continue;
            if (result == base) {
                fm_step_sound = *base;
                result = &fm_step_sound;
            }
            ((uint8_t *)&fm_step_sound)[lock->target] = lock->value;
        }
    }
    return result;
}

static int32_t fm_pitch(int32_t note)
{
    /* 2^32 * the frequency of MIDI note 0..11 / 44100, then octave scaling. */
    static const uint32_t base[] = {796254,843623,893788,946937,1003262,1062930,
                                   1126134,1193145,1264106,1339310,1418942,1503316};
    note = fm_limit(note, 0, 95);
    return (int32_t)(base[note % 12] << (note / 12));
}

static void fm_acid_note(const fm_settings_t *s, uint32_t track, const fm_bass_step_t *step, uint32_t frames, uint32_t slide)
{
    fm_osc_t *osc = &fm_osc[track];
    const fm_acid_t *param = &s->bass[track];
    osc->target = fm_pitch(step->note + param->tune);
    if (!slide || !osc->increment) {
        osc->increment = osc->target;
        osc->envelope = 32767;
    }
    if (step->flags & FM_ACCENT) {
        int32_t hit = param->accent * 256;
        osc->accent_env = fm_limit(osc->accent_env + hit, 0, 32767);
    }
    osc->gate_frames = !(step->flags & FM_GATE) ? 0 : step->flags & FM_SLIDE ? frames : frames * 3u / 4u;
}

static void fm_play_held_note(uint32_t track, uint8_t pitch, uint32_t velocity)
{
    fm_bass_step_t note = {pitch, (uint8_t)(FM_GATE | (velocity >= 105u ? FM_ACCENT : 0u))};
    fm_osc_t *osc = &fm_osc[track];
    fm_acid_note(fm_sounding(), track, &note, 0, osc->gate_frames == FM_HELD_GATE);
    osc->gate_frames = FM_HELD_GATE;
    fm_bass_gate[track] = fm_bass_hold[track] = 0;
    fm_midi_note[track] = 0xFFu;
}

static void fm_release_held_note(uint32_t track)
{
    if (track < FM_808 && fm_osc[track].gate_frames == FM_HELD_GATE)
        fm_osc[track].gate_frames = 0;
}

static fm_hit_t *fm_trigger(const fm_settings_t *s, uint32_t kit, uint32_t lane, uint32_t velocity, uint32_t flam)
{
    fm_hit_t *v = &fm_hit[kit][lane];
    const fm_drum_param_t *param = &s->drums[kit][lane];
    uint32_t other = kit == 0 ? 9u : 8u;
    if (lane == (kit == 0 ? 10u : 7u)) {
        fm_active[kit] &= ~(1u << other);
        fm_hit[kit][other].flam = 0;
    }
    /* Position Q12, 11.025 kHz base sample rate. */
    static const uint16_t pitch_ratio[] = {512, 542, 575, 609, 645, 683, 724, 767, 813, 861, 912, 967,
                                          1024,1085,1149,1218,1290,1367,1448,1534,1625,1722,1825,1933,2048};
    v->pos = 0;
    v->increment = pitch_ratio[param->tune + 12];
    v->velocity = (uint8_t)velocity;
    v->tone = 0;
    v->level = (int32_t)param->level * (int32_t)velocity;
    v->flam = flam ? (uint16_t)(s->flam_ms * 441u / 10u) : 0;
    fm_active[kit] |= 1u << lane;
    return v;
}

static void fm_midi_message(uint32_t status, uint32_t key, uint32_t value)
{
    if (status == 0xFAu || status == 0xFCu) {
        fm_transport(status == 0xFAu);
        return;
    }
    uint32_t track = status & 15u, command = status & 0xF0u;
    if (track >= FM_TRACKS)
        return;
    if (command == 0xB0u && (key == 120u || key == 123u)) {
        if (track < FM_808) {
            fm_osc[track].gate_frames = 0;
            fm_midi_note[track] = 0xFFu;
        } else {
            fm_active[track - FM_808] = 0;
        }
    } else if (command == 0xC0u && key < FM_BANKS * FM_PATTERNS) {
        fm.queued[track] = (uint8_t)key;
        if (!fm.playing)
            fm.selected[track] = (uint8_t)key;
    } else if (command == 0x90u && value) {
        if (track < FM_808 && !fm.playing && fm_osc[track].gate_frames != FM_HELD_GATE) {
            fm_bass_step_t note = {(uint8_t)key, (uint8_t)(FM_GATE | (value >= 105u ? FM_ACCENT : 0u))};
            fm_acid_note(fm_sounding(), track, &note, 44100u * 30u, 0);
            fm_midi_note[track] = (uint8_t)key;
        } else if (track >= FM_808) {
            static const uint8_t keys[2][16] = {
                {36, 38, 41, 45, 48, 37, 39, 56, 49, 46, 42, 64, 63, 62, 75, 70},
                {36, 38, 41, 45, 48, 37, 39, 42, 46, 49, 51}
            };
            uint32_t kit = track - FM_808, lanes = kit ? FM_909_LANES : 16;
            for (uint32_t lane = 0; lane < lanes; lane++)
                if (keys[kit][lane] == key) {
                    fm_trigger(fm_sounding(), kit, lane, value, 0);
                    break;
                }
        }
    } else if (track < FM_808 && fm_midi_note[track] == key &&
               (command == 0x80u || command == 0x90u)) {
        fm_osc[track].gate_frames = 0;
        fm_midi_note[track] = 0xFFu;
    }
}

static const fm_settings_t *fm_tick(void)
{
    uint32_t tick = fm.ticks++;
    uint32_t pair = 44100u * 30u / fm.settings.bpm;
    const fm_settings_t *s = fm_sounding();
    if (fm.mode == FM_SONG && tick % FM_STEPS == 0)
        fm_song_start_bar(tick);
    uint32_t phase = fm_song_step_phase(fm.bar, tick % FM_STEPS);
    int song = fm.mode == FM_SONG;
    if (song)
        fm_auto_play(phase);
    uint32_t long_step = pair / 2u + (pair * s->swing) / 400u;
    uint32_t frames = tick % 2u ? pair - long_step : long_step;
    fm.frames_left = fm_step_frames = frames;
    fm_pcf_hits = 0;
    for (uint32_t track = 0; track < FM_TRACKS; track++) {
        uint32_t pattern = fm_current_pattern(track), slot = fm_pattern_slot(pattern);
        const fm_bank_t *bank = fm_pattern_bank(pattern);
        uint32_t step = (uint32_t)fm.play_step[track] + 1u;
        if (step >= bank->length[track][slot] || (fm.mode == FM_SONG && tick % FM_STEPS == 0)) {
            step = 0;
            if (fm.mode == FM_PATTERN) {
                fm.selected[track] = fm.queued[track];
                pattern = fm.selected[track];
                slot = fm_pattern_slot(pattern);
                bank = fm_pattern_bank(pattern);
            }
        }
        fm.play_step[track] = (uint8_t)step;
    }
    s = fm_lock_sound();
    for (uint32_t track = 0; track < FM_TRACKS; track++) {
        uint32_t pattern = fm_current_pattern(track), slot = fm_pattern_slot(pattern);
        const fm_bank_t *bank = fm_pattern_bank(pattern);
        uint32_t step = fm.play_step[track];
        if (track < FM_808) {
            if (fm_osc[track].gate_frames == FM_HELD_GATE)
                continue;
            const fm_bass_step_t *steps = bank->bass[track][slot];
            fm_bass_step_t current = song ? fm_song_bass(steps[step], phase, track) : steps[step];
            const fm_bass_step_t *note = &current;
            uint32_t next = (step + 1u) % bank->length[track][slot];
            uint32_t next_tied = steps[next].flags & FM_TIE;
            if (song && tick % FM_STEPS + 1u < FM_STEPS)
                next_tied = fm_song_bass(steps[next], phase + FM_AUTO_RES, track).flags & FM_TIE;
            if (note->flags & FM_TIE) {
                if (fm_bass_gate[track])
                    fm_osc[track].gate_frames = next_tied || fm_bass_hold[track] ? frames : frames * 3u / 4u;
            } else {
                fm_bass_gate[track] = (note->flags & FM_GATE) && note->note;
                if (fm_bass_gate[track]) {
                    fm_pcf_hits |= 1u << track;
                    fm_acid_note(s, track, note, frames, fm_bass_hold[track]);
                } else
                    fm_osc[track].gate_frames = 0;
                fm_bass_hold[track] = fm_bass_gate[track] && (note->flags & FM_SLIDE);
                if (fm_bass_gate[track] && next_tied)
                    fm_osc[track].gate_frames = frames;
            }
        } else if (track == FM_808) {
            uint32_t mask = bank->drum808[slot][step];
            if (song)
                mask = fm_song_808(mask, phase);
            uint32_t velocity = 84u + (mask & (1u << FM_808_ACC) ? s->accent808 : 0u);
            mask &= 0xFFFFu;
            if (mask) fm_pcf_hits |= 1u << track;
            while (mask) {
                uint32_t lane = (uint32_t)__builtin_ctz(mask);
                fm_trigger(s, 0, lane, velocity, 0);
                mask &= mask - 1u;
            }
        } else {
            fm_909_step_t hits = bank->drum909[slot][step];
            if (song)
                hits = fm_song_909(hits, phase);
            const fm_909_step_t *hit = &hits;
            uint32_t mask = hit->hit;
            if (mask & (1u << 7))
                mask &= ~(1u << 8);
            if (mask) fm_pcf_hits |= 1u << track;
            while (mask) {
                uint32_t lane = (uint32_t)__builtin_ctz(mask);
                uint32_t bit = 1u << lane;
                fm_trigger(s, 1, lane, hit->strong & bit ? 120 : 72, hit->flam & bit);
                mask &= mask - 1u;
            }
        }
    }
    return s;
}

/* Polynomial correction around each discontinuity. Only the edge samples
 * divide, so the oscillator remains inexpensive at bass-line pitches. */
static int32_t fm_blep(uint32_t phase, uint32_t increment)
{
    uint32_t scale = increment >> 8;
    if (!scale)
        return 0;
    if (phase < increment) {
        int32_t d = 256 - fm_limit((int32_t)(phase / scale), 0, 256);
        return -(d * d / 2);
    }
    uint32_t end = UINT32_MAX - phase;
    if (end < increment) {
        int32_t d = 256 - fm_limit((int32_t)(end / scale), 0, 256);
        return d * d / 2;
    }
    return 0;
}

static int32_t fm_render_bass(const fm_settings_t *s, uint32_t track)
{
    fm_osc_t *osc = &fm_osc[track];
    const fm_acid_t *p = &s->bass[track];
    int32_t accent = osc->accent_env;
    osc->accent_env -= (accent + 4095) >> 12;
    int32_t target_amp = osc->gate_frames ? 21200 + (accent >> 2) : 0;
    if (osc->gate_frames && osc->gate_frames != FM_HELD_GATE)
        osc->gate_frames--;
    osc->amp += (target_amp - osc->amp) >> 7;
    if (osc->amp <= 0)
        return 0;
    osc->increment += (osc->target - osc->increment) >> 9;
    uint32_t inc = (uint32_t)osc->increment;
    osc->phase += inc;
    uint32_t phase = osc->phase;
    int32_t edge = fm_blep(phase, inc);
    int32_t wave;
    if (p->wave == FM_WAVE_SQUARE) {
        uint32_t duty = 0x8C000000u - inc * 2u;
        int32_t pulse = (phase < duty ? 32767 : -32768) + edge - fm_blep(phase - duty, inc);
        wave = pulse / 2;
    } else if (p->wave == FM_WAVE_SAW) {
        wave = ((int32_t)(phase >> 16) - 32768 - edge) / 2;
    } else {
        int32_t ramp = (int32_t)(phase >> 16) - 32768;
        wave = 16384 - (ramp < 0 ? -ramp : ramp);
        if (p->wave == FM_WAVE_SINE) {
            int32_t magnitude = wave < 0 ? -wave : wave;
            wave = (wave * (32768 - magnitude)) >> 14;
        }
    }
    int32_t env = osc->envelope;
    osc->envelope -= (env * (137 - p->decay) + 65535) >> 16;
    int32_t cut = 84 + p->cut * p->cut / 2 + ((env * p->env) >> 10) +
        ((accent * (45 + p->res)) >> 11);
    cut = fm_limit(cut, 84, 15500);
    /* Asymmetric input saturation and four coupled low-pass stages in feedback
     * approximate the character of the diode ladder without a circuit solver. */
    int32_t feedback = osc->pole[3] * (p->res * 119) >> 12;
    int32_t v = fm_limit(wave + ((wave * p->res) >> 9) - feedback, -29000, 29000);
    int32_t knee = v < 0 ? -v : v;
    v -= ((v >> 6) * (knee >> 6) * (knee >> 9)) >> 10;
    for (uint32_t pole = 0; pole < 4; pole++) {
        int32_t input = v;
        if (pole != 3)
            input += (osc->pole[pole + 1] - osc->pole[pole]) >> 4;
        v = osc->pole[pole] += ((input - osc->pole[pole]) * cut) >> 15;
    }
    osc->dc += (v - osc->dc) >> 10;
    return ((v - osc->dc) * osc->amp) >> 15;
}

static int32_t fm_render_drums(const fm_settings_t *s, uint32_t kit)
{
    uint32_t mask = fm_active[kit];
    int32_t out = 0;
    while (mask) {
        uint32_t lane = (uint32_t)__builtin_ctz(mask);
        uint32_t bit = 1u << lane;
        fm_hit_t *v = &fm_hit[kit][lane];
        const fm338_sample_t *sample = &fm338_samples[kit][lane];
        const fm_drum_param_t *p = &s->drums[kit][lane];
        uint32_t at = v->pos >> 12;
        if (v->flam && !--v->flam) {
            v->pos = 0;
            v->level = (int32_t)p->level * v->velocity;
            at = 0;
        }
        if (at < sample->count && v->level > 0) {
            int32_t input = sample->pcm[at] * 256;
            uint32_t fraction = v->pos & 4095u;
            /* Smooth the resampling of analog-modeled voices. The 909's
             * metal path keeps the ROM-style sample-and-hold steps. */
            if (!(kit && lane >= 7u) && at + 1u < sample->count)
                input += ((sample->pcm[at + 1u] - sample->pcm[at]) * (int32_t)fraction) >> 4;
            uint32_t snappy808 = !kit && lane == 1u;
            if (at < sample->secondary_count) {
                uint32_t amount = snappy808 ? p->tone :
                    lane == 0 ? s->kick909_attack : s->snare909_snap;
                input += (sample->secondary[at] * (int32_t)amount) * 2;
            }
            int32_t color = snappy808 ? 85 : p->tone;
            v->tone += ((input - v->tone) * (16 + color)) >> 7;
            out += (v->tone * v->level) >> 14;
            v->pos += v->increment;
            if (p->decay != 127u && (v->pos >> 12) != at)
                v->level -= (v->level * (127 - p->decay) + 262143) >> 18;
        } else if (!v->flam) {
            fm_active[kit] &= ~bit;
        }
        mask &= mask - 1u;
    }
    return out;
}

static uint32_t fm_pcf_pattern_level(uint32_t pattern, uint32_t pulse)
{
    static const uint8_t patterns[8][8] = {
        {112, 20, 79, 30, 127, 53, 92, 37}, {127, 111, 90, 69, 48, 34, 20, 8},
        {8, 20, 34, 48, 69, 90, 111, 127}, {127, 0, 77, 0, 104, 0, 61, 0},
        {127, 63, 31, 15, 113, 56, 28, 14}, {20, 75, 127, 75, 20, 53, 90, 53},
        {127, 95, 0, 35, 72, 0, 127, 56}, {110, 10, 10, 75, 10, 100, 10, 45},
    };
    uint32_t phase = pattern / 8u * 2u;
    return patterns[pattern % 8u][(pulse + phase) % 8u];
}

static int32_t fm_pcf_filter(uint32_t track, int32_t dry, int32_t cutoff, int32_t damp, uint32_t bandpass)
{
    int32_t low = fm_pcf_low[track], band = fm_pcf_band[track];
    /* Bounded state-variable filter. The knob maps to a conservative coefficient
     * range for stability even when a different kit drives the filter hard. */
    low = fm_limit(low + ((cutoff * band) >> 15), -28000, 28000);
    int32_t high = fm_limit(dry, -32768, 32767) - low - ((damp * band) >> 15);
    band = fm_limit(band + ((cutoff * high) >> 15), -28000, 28000);
    fm_pcf_low[track] = low;
    fm_pcf_band[track] = band;
    return bandpass ? band : low;
}

static int32_t fm_distort(int32_t input, uint32_t drive, uint32_t shape)
{
    int32_t x = (input * (128 + (int32_t)drive * 3)) >> 7;
    int32_t hard = fm_limit(x, -14000, 14000);
    if (!shape)
        return hard;
    int32_t magnitude = x < 0 ? -x : x;
    int32_t knee = fm_limit(magnitude - 7000, 0, 14000);
    int32_t soft = magnitude <= 7000 ? magnitude : 7000 + knee - knee * knee / 28000;
    if (x < 0)
        soft = -soft;
    return hard + (((soft - hard) * (int32_t)shape) >> 7);
}

static void fm_pcf_update(const fm_settings_t *s)
{
    uint32_t pulse = (fm.ticks ? fm.ticks - 1u : 0u) / s->pcf_rate;
    for (uint32_t track = 0; track < FM_TRACKS; track++) {
        uint32_t source = s->pcf_source[track];
        if (!s->channel[track].pcf || source != fm_pcf_last_source[track]) {
            fm_pcf_env[track] = 0;
            fm_pcf_last[track] = UINT32_MAX;
            fm_pcf_last_source[track] = (uint8_t)source;
        }
        if (!s->channel[track].pcf)
            continue;
        uint32_t key = source ? fm.ticks : pulse * 32u + s->pcf_pattern;
        if (key == fm_pcf_last[track])
            continue;
        fm_pcf_last[track] = key;
        if (!source)
            fm_pcf_env[track] = (int32_t)fm_pcf_pattern_level(s->pcf_pattern, pulse) * 256;
        else if (fm_pcf_hits & (1u << (source - 1u)))
            fm_pcf_env[track] = 127 * 256;
    }
}

static void fm_render(int32_t *out, uint32_t count, uint32_t master)
{
    if (fm.playing && fm.mode == FM_SONG && fm.frames_left)
        fm_auto_play(fm_auto_phase());
    const fm_settings_t *s = fm_lock_sound();
    int delay_enabled = fm.settings.fx_switch & FM_FX_DELAY;
    if (!(fm.settings.fx_switch & FM_FX_MASTER))
        master = 0;
    uint32_t delay_clock = 44100u * 15u / fm.settings.bpm / 4u;
    int32_t peak_l = 0, peak_r = 0, reduction_show = 0;
    uint32_t pcf_tick = UINT32_MAX;
    int32_t pcf_base = 0, pcf_damp = 0;
    master = (uint32_t)fm_limit((int32_t)master, 0, 4096);
    for (uint32_t i = 0; i < count; i++) {
        if (fm.playing) {
            if (!fm.frames_left)
                s = fm_tick();
            fm.frames_left--;
        }
        if (pcf_tick != fm.ticks) {
            pcf_tick = fm.ticks;
            fm_pcf_update(s);
            pcf_base = 42 + s->pcf_freq * s->pcf_freq / 3;
            pcf_damp = 30000 - s->pcf_q * 205;
        }
        int32_t l = 0, r = 0, send = 0;
        for (uint32_t t = 0; t < FM_TRACKS; t++) {
            const fm_channel_t *p = &s->channel[t];
            int32_t v = t < FM_808 ? fm_render_bass(s, t) : fm_render_drums(s, t - FM_808);
            int32_t cutoff = pcf_base;
            if (p->pcf) {
                fm_pcf_env[t] -= (fm_pcf_env[t] * (128 - s->pcf_decay) + 262143) >> 18;
                cutoff += (fm_pcf_env[t] * s->pcf_depth) >> 11;
            }
            if (!fm_channel_enabled(t))
                continue;
            if ((fm.settings.channel_switch[t] & FM_CH_DIST) && p->drive)
                v = fm_distort(v, p->drive, s->dist_shape[t]);
            if (p->pcf)
                v = fm_pcf_filter(t, v, cutoff, pcf_damp, s->pcf_mode);
            v = (v * p->level) >> 8;
            l += (v * (64 - p->pan)) >> 6;
            r += (v * (64 + p->pan)) >> 6;
            send += (v * p->send) >> 7;
        }
        if (++fm_delay_clock == 4u) {
            fm_delay_clock = 0;
            uint32_t delay = delay_clock * s->delay_steps;
            if (s->delay_triplet)
                delay = delay * 2u / 3u;
            if (delay >= FM_DLY_SIZE)
                delay = FM_DLY_SIZE - 1u;
            fm_delay_out = fm_delay[(fm_delay_pos - delay) & (FM_DLY_SIZE - 1u)];
            fm_delay[fm_delay_pos++ & (FM_DLY_SIZE - 1u)] =
                delay_enabled ? (int16_t)fm_limit(send + ((fm_delay_out * s->feedback) >> 7), -16000, 16000) : 0;
        }
        if (delay_enabled) {
            /* Use the same centre gain as the dry mixer, so a full send
             * returns the first echo at the original level. */
            l += (fm_delay_out * (64 - s->delay_pan)) >> 6;
            r += (fm_delay_out * (64 + s->delay_pan)) >> 6;
        }
        if ((fm.settings.fx_switch & FM_FX_COMP) && s->comp) {
            int32_t peak = l < 0 ? -l : l, right = r < 0 ? -r : r;
            if (right > peak)
                peak = right;
            fm_comp_env += (peak - fm_comp_env) >> (peak > fm_comp_env ? 4 : 10);
            if ((i & 3u) == 0) {
                int32_t threshold = 700 + s->comp_threshold * 50;
                if (fm_comp_env > threshold) {
                    /* Ratio spans 1:1 to about 17:1. Compress the excess only. */
                    int32_t above = (fm_comp_env - threshold) * 8 / (8 + s->comp);
                    fm_comp_gain = (threshold + above) * 128 / fm_comp_env;
                } else {
                    fm_comp_gain = 128;
                }
            }
            reduction_show = 128 - fm_comp_gain;
            l = (l * fm_comp_gain) >> 7;
            r = (r * fm_comp_gain) >> 7;
        }
        l = (fm_limit(l, -30000, 30000) * (int32_t)master) >> 12;
        r = (fm_limit(r, -30000, 30000) * (int32_t)master) >> 12;
        out[2u * i] = l;
        out[2u * i + 1u] = r;
        l = l < 0 ? -l : l;
        r = r < 0 ? -r : r;
        if (l > peak_l) peak_l = l;
        if (r > peak_r) peak_r = r;
    }
    uint32_t old_l = fm_peak[0], old_r = fm_peak[1];
    fm_peak[0] = (uint16_t)(peak_l > (int32_t)old_l ? peak_l : (int32_t)(old_l - (old_l + 63u) / 64u));
    fm_peak[1] = (uint16_t)(peak_r > (int32_t)old_r ? peak_r : (int32_t)(old_r - (old_r + 63u) / 64u));
    fm_reduction = (uint8_t)reduction_show;
}

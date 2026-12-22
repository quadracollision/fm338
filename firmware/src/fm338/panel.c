/* SPDX-License-Identifier: GPL-3.0-only */
enum {
    FM_RACK, FM_EDIT, FM_SOUND, FM_ENV, FM_MIX, FM_MASTER, FM_PCF, FM_DELAY,
    FM_DIST, FM_COMP, FM_CLOCK, FM_ARRANGE
};

static struct {
    uint8_t track, page, lane[2], cursor[FM_TRACKS], flam_edit, options;
    uint16_t clear_bar;
    int8_t pitch_octave[FM_TRACKS];
    uint8_t live_keys[27], live_count;
    uint32_t keys_down;
#ifdef KT_ROWKEYS
    uint32_t velocity_pending, velocity_overlap, velocity_start[KT_ROWKEYS];
#endif
    uint8_t rack_start[FM_TRACKS];
    uint8_t take_focus;
    uint16_t take_phase[2];
    uint8_t step_fx, clear_project, copy_ready, copy_track, copy_pattern, copy_dest;
    uint8_t dirty, last_step, last_bar, last_playing, last_pattern, last_frame;
    const char *message;
    uint32_t message_until, clear_project_until;
} fm_ui = {.dirty = 1};

static const char *const FM_WAVE_NAMES[] = {"SAW", "SQR", "TRI", "SINE"};

enum { FM_RACK_BASS_KNOBS = 6, FM_RACK_VISIBLE_DRUMS = 8, FM_RACK_EDIT_KNOBS = 3 };
static const char *const FM_RACK_BASS_NAMES[FM_RACK_BASS_KNOBS] = {"TUNE", "CUT", "RES", "ENV", "DEC", "ACC"};
static const uint8_t FM_RACK_DRUM_LANES[2][FM_808_ACC + 1] = {
    {0, 1, 2, 3, 5, 6, 9, 10, 4, 7, 8, 11, 12, 13, 14, 15, FM_808_ACC},
    {0, 1, 2, 3, 6, 7, 8, 10, 4, 5, 9}
};

static const char *const FM_NAMES[FM_TRACKS] = {"ACID A", "ACID B", "TR-808", "TR-909"};
static const char *const FM_PAGES[] = {
    "RACK", "STEP EDIT", "SOUND", "ENVELOPE", "MIXER", "MASTER", "PCF",
    "DELAY", "DISTORTION", "COMPRESSOR", "TRANSPORT", "SONG"
};
static const uint16_t FM_TINT[FM_TRACKS] = {
    RGB(165, 219, 157), RGB(95, 203, 198), RGB(255, 153, 103), RGB(246, 211, 129)
};

static int fm338_save(uint32_t bank);
static int fm338_save_new_project(void);

static uint32_t fm_edit_pattern(void)
{
    return fm.mode == FM_SONG ? fm.arrangement[fm.row][fm_ui.track] : fm.queued[fm_ui.track];
}

static uint32_t fm_lane(void) { return fm_ui.lane[fm_ui.track == FM_909]; }

static fm_bass_step_t *fm_edit_note(uint32_t step)
{
    uint32_t pattern = fm_edit_pattern();
    return &fm_pattern_bank(pattern)->bass[fm_ui.track][fm_pattern_slot(pattern)][step];
}

enum { FM_STEP_REST, FM_STEP_NOTE };

static const char *const FM_TIMING_NAMES[] = {"REST", "NOTE"};

static uint32_t fm_step_timing(const fm_bass_step_t *step)
{
    return step->flags & (FM_GATE | FM_TIE) ? FM_STEP_NOTE : FM_STEP_REST;
}

static void fm_set_timing(fm_bass_step_t *step, uint32_t timing)
{
    step->flags = (uint8_t)((step->flags & ~(FM_GATE | FM_TIE)) | (timing == FM_STEP_NOTE ? FM_GATE : 0));
    if (timing == FM_STEP_NOTE && !step->note)
        step->note = 36;
}

static int fm_bass_note_entry(void)
{
    return fm_ui.track < FM_808 && (fm_ui.page == FM_EDIT || fm_ui.page == FM_ENV);
}

static uint8_t fm_key_pitch(uint32_t key)
{
    return (uint8_t)fm_limit(29 + (int32_t)key + fm_ui.pitch_octave[fm_ui.track] * 12, 12, 95);
}

static uint32_t fm_edit_length(void)
{
    uint32_t pattern = fm_edit_pattern();
    return fm_pattern_bank(pattern)->length[fm_ui.track][fm_pattern_slot(pattern)];
}

static void fm_notice(const char *message);

static int fm_recording_grid(void)
{
    return fm_auto_recording() && fm_ui.page >= FM_EDIT && fm_ui.page <= FM_ENV;
}

static uint32_t fm_grid_bar(void)
{
    uint32_t track = fm_ui.track;
    if (track < FM_808 && (fm_ui.take_focus & (1u << track)))
        return fm_ui.take_phase[track] / FM_AUTO_BAR;
    return fm.bar;
}

static uint32_t fm_grid_pattern(void)
{
    return fm_recording_grid() ? fm_song_edit_pattern(fm_grid_bar(), fm_ui.track) : fm_edit_pattern();
}

static uint32_t fm_grid_length(void)
{
    return fm_recording_grid() ? FM_STEPS : fm_edit_length();
}

static fm_bass_step_t fm_grid_note(uint32_t step)
{
    if (!fm_recording_grid())
        return *fm_edit_note(step);
    uint32_t pattern = fm_grid_pattern(), track = fm_ui.track, slot = fm_pattern_slot(pattern);
    const fm_bank_t *bank = fm_pattern_bank(pattern);
    uint32_t base_step = step % bank->length[track][slot];
    return fm_song_bass(bank->bass[track][slot][base_step], fm_song_step_phase(fm_grid_bar(), step), track);
}

static void fm_record_step_value(uint32_t step, uint32_t target, uint32_t value)
{
    if (!fm_auto_record(fm_song_step_phase(fm_grid_bar(), step), target, (int32_t)value))
        fm_notice("AUTOMATION FULL");
}

static void fm_record_key(uint32_t key)
{
    uint32_t track = fm_ui.track, step = fm.ticks % FM_STEPS, bar = fm.bar;
    if (fm.ticks && !step)
        bar = (bar + 1u) % fm.bars;
    uint32_t phase = fm_song_step_phase(bar, step);
    if (fm_auto_record_note(phase, track, fm_key_pitch(key))) {
        fm_ui.take_phase[track] = (uint16_t)phase;
        fm_ui.take_focus |= (uint8_t)(1u << track);
        fm_ui.cursor[track] = (uint8_t)step;
    } else {
        fm_notice("AUTOMATION FULL");
    }
}

static uint32_t fm_909_state(const fm_909_step_t *hits, uint32_t bit)
{
    return (hits->hit & bit ? 1u : 0) | (hits->strong & bit ? 2u : 0) | (hits->flam & bit ? 4u : 0);
}

static uint32_t fm_next_909_state(uint32_t state)
{
    if (fm_ui.flam_edit)
        return state & 1u ? state ^ 4u : state;
    return !(state & 1u) ? 1u : !(state & 2u) ? state | 2u : 0;
}

static void fm_record_drum_step(uint32_t step)
{
    uint32_t track = fm_ui.track, lane = fm_lane(), bit = 1u << lane;
    uint32_t pattern = fm_grid_pattern(), slot = fm_pattern_slot(pattern);
    const fm_bank_t *bank = fm_pattern_bank(pattern);
    uint32_t phase = fm_song_step_phase(fm.bar, step);
    uint32_t base = step % bank->length[track][slot];
    if (track == FM_808) {
        uint32_t hits = fm_song_808(bank->drum808[slot][base], phase);
        fm_record_step_value(step, FM_AUTO_808 + lane, !(hits & bit));
    } else {
        fm_909_step_t hits = fm_song_909(bank->drum909[slot][base], phase);
        uint32_t state = fm_909_state(&hits, bit);
        uint32_t next = fm_next_909_state(state);
        if (next != state)
            fm_record_step_value(step, FM_AUTO_909 + lane, next);
    }
}

static uint32_t fm_step_value(uint32_t track, uint32_t pattern, uint32_t step)
{
    const fm_bank_t *bank = fm_pattern_bank(pattern);
    uint32_t slot = fm_pattern_slot(pattern);
    if (track < FM_808)
        return bank->bass[track][slot][step].flags;
    if (track == FM_808)
        return track == fm_ui.track ? (bank->drum808[slot][step] >> fm_lane()) & 1u :
            (bank->drum808[slot][step] & 0xFFFFu) != 0;
    const fm_909_step_t *v = &bank->drum909[slot][step];
    uint32_t bit = track == fm_ui.track ? 1u << fm_lane() : 0xFFFFu;
    return fm_909_state(v, bit);
}

static void fm_edit_step(uint32_t step)
{
    uint32_t pattern = fm_edit_pattern(), slot = fm_pattern_slot(pattern), track = fm_ui.track;
    fm_bank_t *bank = fm_pattern_bank(pattern);
    if (step >= fm_grid_length())
        return;
    if (fm_recording_grid()) {
        fm_ui.cursor[track] = (uint8_t)step;
        if (track >= FM_808) {
            fm_record_drum_step(step);
        } else {
            fm_ui.take_focus &= (uint8_t)~(1u << track);
            fm_bass_step_t note = fm_grid_note(step);
            fm_record_step_value(step, FM_AUTO_GATE + track, fm_step_timing(&note) == FM_STEP_REST);
        }
        return;
    }
    uint32_t bit = 1u << fm_lane();
    fm_ui.cursor[fm_ui.track] = (uint8_t)step;
    if (track < FM_808) {
        fm_bass_step_t *note = fm_edit_note(step);
        fm_set_timing(note, fm_step_timing(note) == FM_STEP_NOTE ? FM_STEP_REST : FM_STEP_NOTE);
    } else if (track == FM_808) {
        bank->drum808[slot][step] ^= bit;
    } else {
        fm_909_step_t *v = &bank->drum909[slot][step];
        uint32_t state = fm_next_909_state(fm_909_state(v, bit));
        v->hit = (uint16_t)((v->hit & ~bit) | (state & 1u ? bit : 0));
        v->strong = (uint16_t)((v->strong & ~bit) | (state & 2u ? bit : 0));
        v->flam = (uint16_t)((v->flam & ~bit) | (state & 4u ? bit : 0));
    }
}

enum { FM_K_U8, FM_K_I8, FM_K_U16, FM_K_ACCENT, FM_K_SLIDE, FM_K_MODE, FM_K_TIMING, FM_K_STEP_NOTE };
typedef struct { const char *label; int16_t value, lo, hi; void *param; uint8_t type; } fm_knob_t;
#define FM_KNOB(n, p, lo, hi, t) (fm_knob_t){n, (p), lo, hi, &(p), t}

static uint32_t fm_808_partner(uint32_t lane)
{
    static const uint8_t paired[] = {0, 1, 11, 12, 13, 14, 15, 7, 8, 9, 10, 2, 3, 4, 5, 6, 16};
    return paired[lane];
}

static fm_knob_t fm_808_control(uint32_t lane, uint32_t which)
{
    if (lane == FM_808_ACC)
        return which == 0 ? FM_KNOB("LEVEL", fm.settings.accent808, 0, 43, 0) : (fm_knob_t){0};
    fm_drum_param_t *d = &fm.settings.drums[0][lane];
    if (which == 0)
        return FM_KNOB("LEVEL", d->level, 0, 127, 0);
    if (which == 1) {
        if (lane == 0 || lane == 8)
            return FM_KNOB("TONE", d->tone, 0, 127, 0);
        if ((lane >= 1 && lane <= 4) || (lane >= 11 && lane <= 13))
            return FM_KNOB("TUNE", d->tune, -12, 12, 1);
        if (lane == 9)
            return FM_KNOB("DECAY", d->decay, 0, 127, 0);
    }
    if (which == 2) {
        if (lane == 0 || lane == 8)
            return FM_KNOB("DECAY", d->decay, 0, 127, 0);
        if (lane == 1)
            return FM_KNOB("SNAPPY", d->tone, 0, 127, 0);
    }
    return (fm_knob_t){0};
}

static uint32_t fm_rack_knob_count(uint32_t track)
{
    if (track < FM_808)
        return FM_RACK_BASS_KNOBS;
    return track == FM_808 ? FM_808_ACC + 1u : FM_909_LANES;
}

static void fm_rack_focus_voice(void)
{
    uint32_t track = fm_ui.track;
    if (track < FM_808)
        return;
    uint32_t kit = track - FM_808;
    for (uint32_t i = 0; i < fm_rack_knob_count(track); i++)
        if (FM_RACK_DRUM_LANES[kit][i] == fm_ui.lane[kit]) {
            fm_ui.rack_start[track] = (uint8_t)i;
            return;
        }
}

static fm_knob_t fm_rack_control(uint32_t track, uint32_t index)
{
    if (track >= FM_808) {
        uint32_t kit = track - FM_808, lane = FM_RACK_DRUM_LANES[kit][index];
        if (lane == FM_808_ACC)
            return FM_KNOB("ACC", fm.settings.accent808, 0, 43, 0);
        return FM_KNOB(FM_LANES[kit][lane], fm.settings.drums[kit][lane].level, 0, 127, 0);
    }
    fm_acid_t *acid = &fm.settings.bass[track];
    const char *name = FM_RACK_BASS_NAMES[index];
    switch (index) {
    case 0: return FM_KNOB(name, acid->tune, -12, 12, 1);
    case 1: return FM_KNOB(name, acid->cut, 0, 127, 0);
    case 2: return FM_KNOB(name, acid->res, 0, 127, 0);
    case 3: return FM_KNOB(name, acid->env, 0, 127, 0);
    case 4: return FM_KNOB(name, acid->decay, 0, 127, 0);
    default: return FM_KNOB(name, acid->accent, 0, 127, 0);
    }
}

static fm_knob_t fm_wave_control(uint32_t track)
{
    return FM_KNOB("WAVE", fm.settings.bass[track].wave, 0, FM_WAVE_COUNT - 1, 0);
}

static fm_knob_t fm_control_base(uint32_t which)
{
    uint32_t track = fm_ui.track;
    fm_acid_t *acid = &fm.settings.bass[track & 1u];
    fm_channel_t *mix = &fm.settings.channel[track];
    if (fm_ui.options && fm_ui.page != FM_EDIT) {
        if (fm_ui.page == FM_RACK && which)
            return fm_rack_control(track, (fm_ui.rack_start[track] + which - 1u) % fm_rack_knob_count(track));
        if (fm_ui.page == FM_PCF) {
            if (which == 0) {
                fm_knob_t pattern = FM_KNOB("PATTERN", fm.settings.pcf_pattern, 1, 32, 0);
                pattern.value++;
                return pattern;
            }
            if (which == 1) return FM_KNOB("RATE", fm.settings.pcf_rate, 1, 8, 0);
            if (which == 2) return FM_KNOB("LP / BP", fm.settings.pcf_mode, 0, 1, 0);
            if (which == 3) return FM_KNOB("SOURCE", fm.settings.pcf_source[track], 0, FM_TRACKS, 0);
        }
        if (fm_ui.page == FM_DELAY && which == 0)
            return FM_KNOB("TRIPLET", fm.settings.delay_triplet, 0, 1, 0);
        if (fm_ui.page == FM_ARRANGE && which == 0)
            return FM_KNOB("BARS", fm.bars, 1, FM_ROWS, FM_K_U16);
        return (fm_knob_t){0};
    }
    if (fm_ui.page == FM_SOUND || fm_ui.page == FM_ENV) {
        if (track == FM_909) {
            uint32_t lane = fm_lane();
            fm_drum_param_t *d = &fm.settings.drums[1][lane];
            if (lane <= 4u) {
                switch (which) {
                case 0: return FM_KNOB("TUNE", d->tune, -12, 12, 1);
                case 1: return FM_KNOB("LEVEL", d->level, 0, 127, 0);
                case 2:
                    if (lane == 0) return FM_KNOB("ATTACK", fm.settings.kick909_attack, 0, 127, 0);
                    if (lane == 1) return FM_KNOB("TONE", d->tone, 0, 127, 0);
                    return FM_KNOB("DECAY", d->decay, 0, 127, 0);
                default:
                    if (lane == 0) return FM_KNOB("DECAY", d->decay, 0, 127, 0);
                    if (lane == 1) return FM_KNOB("SNAPPY", fm.settings.snare909_snap, 0, 127, 0);
                    return (fm_knob_t){0};
                }
            }
            if (lane == 7u)
                return which == 0 ? FM_KNOB("DECAY", d->decay, 0, 127, 0) : (fm_knob_t){0};
            if (which == 0)
                return FM_KNOB("LEVEL", d->level, 0, 127, 0);
            if (which == 1 && lane == 8u)
                return FM_KNOB("DECAY", d->decay, 0, 127, 0);
            if (which == 1 && lane >= 9u)
                return FM_KNOB("TUNE", d->tune, -12, 12, 1);
            return (fm_knob_t){0};
        }
        if (track == FM_808)
            return fm_808_control(fm_lane(), which);
        if (fm_ui.page == FM_SOUND) {
            switch (which) {
            case 0: return FM_KNOB("TUNE", acid->tune, -12, 12, 1);
            case 1: return FM_KNOB("ACCENT", acid->accent, 0, 127, 0);
            case 2: return fm_wave_control(track);
            default: return (fm_knob_t){0};
            }
        }
        switch (which) {
        case 0: return FM_KNOB("CUTOFF", acid->cut, 0, 127, 0);
        case 1: return FM_KNOB("RESO", acid->res, 0, 127, 0);
        case 2: return FM_KNOB("ENV.MOD", acid->env, 0, 127, 0);
        default: return FM_KNOB("DECAY", acid->decay, 0, 127, 0);
        }
    }
    if (fm_ui.page == FM_MASTER)
        return FM_KNOB(FM_NAMES[which], fm.settings.channel[which].level, 0, 127, 0);
    if (fm_ui.page == FM_PCF) {
        switch (which) {
        case 0: return FM_KNOB("FREQ", fm.settings.pcf_freq, 0, 127, 0);
        case 1: return FM_KNOB("Q", fm.settings.pcf_q, 0, 127, 0);
        case 2: return FM_KNOB("AMT", fm.settings.pcf_depth, 0, 127, 0);
        default: return FM_KNOB("DEC", fm.settings.pcf_decay, 0, 127, 0);
        }
    }
    if (fm_ui.page == FM_DELAY) {
        switch (which) {
        case 0: return FM_KNOB("STEPS", fm.settings.delay_steps, 1, 6, 0);
        case 1: return FM_KNOB("PAN", fm.settings.delay_pan, -64, 63, 1);
        case 2: return FM_KNOB("F.BACK", fm.settings.feedback, 0, 115, 0);
        default: return FM_KNOB("SEND", mix->send, 0, 127, 0);
        }
    }
    if (fm_ui.page == FM_DIST) {
        if (which == 0) return FM_KNOB("AMOUNT", mix->drive, 0, 127, 0);
        if (which == 1) return FM_KNOB("SHAPE", fm.settings.dist_shape[track], 0, 127, 0);
        return (fm_knob_t){0};
    }
    if (fm_ui.page == FM_COMP) {
        if (which == 0) return FM_KNOB("RATIO", fm.settings.comp, 0, 127, 0);
        if (which == 1) return FM_KNOB("THRES", fm.settings.comp_threshold, 0, 127, 0);
        return (fm_knob_t){0};
    }
    if (fm_ui.page == FM_MIX) {
        switch (which) {
        case 0: return FM_KNOB("LEVEL", mix->level, 0, 127, 0);
        case 1: return FM_KNOB("PAN", mix->pan, -64, 63, 1);
        case 2: return FM_KNOB("SEND", mix->send, 0, 127, 0);
        default: return FM_KNOB("DRIVE", mix->drive, 0, 127, 0);
        }
    }
    if (fm_ui.page == FM_CLOCK) {
        switch (which) {
        case 0: return FM_KNOB("BPM", fm.settings.bpm, 40, 240, 2);
        case 1: return FM_KNOB("SWING", fm.settings.swing, 0, 100, 0);
        case 3: return FM_KNOB("MODE", fm.mode, FM_PATTERN, FM_SONG, FM_K_MODE);
        default: return (fm_knob_t){0};
        }
    }
    if (fm_ui.page == FM_ARRANGE) {
        uint8_t *slots = fm.arrangement[fm.row];
        return FM_KNOB(FM_NAMES[which], slots[which], 0, 31, 0);
    }
    if (fm_ui.page == FM_EDIT) {
        uint32_t pattern = fm_edit_pattern();
        if (which == 3 && (track >= FM_808 || fm_ui.options)) {
            uint8_t *length = &fm_pattern_bank(pattern)->length[track][fm_pattern_slot(pattern)];
            return FM_KNOB("LENGTH", *length, 1, 16, 0);
        }
        if (track < FM_808) {
            fm_bass_step_t *step = fm_edit_note(fm_ui.cursor[track]);
            fm_bass_step_t display = fm_grid_note(fm_ui.cursor[track]);
            if (which == 0) return (fm_knob_t){"NOTE", display.note, 12, 95, &step->note, FM_K_STEP_NOTE};
            if (which == 1) return (fm_knob_t){"ACCENT", !!(display.flags & FM_ACCENT), 0, 1, &step->flags, FM_K_ACCENT};
            if (which == 2) return (fm_knob_t){"SLIDE", !!(display.flags & FM_SLIDE), 0, 1, &step->flags, FM_K_SLIDE};
            return (fm_knob_t){"GATE", (int16_t)fm_step_timing(&display), FM_STEP_REST, FM_STEP_NOTE, step, FM_K_TIMING};
        }
        if (track == FM_909) {
            if (which == 0) return FM_KNOB("FLAM MS", fm.settings.flam_ms, 5, 45, 0);
            if (which == 1) return FM_KNOB("FLAM EDIT", fm_ui.flam_edit, 0, 1, 0);
        }
    }
    return (fm_knob_t){0};
}
#undef FM_KNOB

static int fm_step_fx_page(void)
{
    return fm_ui.page == FM_SOUND || fm_ui.page == FM_ENV ||
           fm_ui.page == FM_MIX || fm_ui.page == FM_DIST;
}

static int fm_step_fx_target(int target)
{
    return fm_ui.step_fx && fm_step_fx_page() && target >= 0 &&
           fm_lock_track((uint32_t)target) == (int32_t)fm_ui.track;
}

static fm_knob_t fm_control(uint32_t which)
{
    fm_knob_t knob = fm_control_base(which);
    int target = fm_auto_target(knob.param);
    if (target < 0)
        return knob;
    if (fm_step_fx_target(target)) {
        const fm_lock_t *lock = fm_lock_get(fm_edit_pattern(), fm_ui.cursor[fm_ui.track], (uint32_t)target);
        if (lock)
            knob.value = (int16_t)fm_auto_value(lock->value);
    } else if (fm.playing && fm.mode == FM_SONG) {
        knob.value = (int16_t)fm_auto_value(((const uint8_t *)&fm_live)[target]) +
                     (knob.param == &fm.settings.pcf_pattern);
    }
    return knob;
}

static void fm_page(uint32_t page)
{
    fm_ui.page = (uint8_t)page;
    if (page != FM_RACK) fm_ui.copy_ready = fm_ui.clear_project = 0;
    fm_ui.clear_bar = fm_ui.options = 0;
}

static int fm_copy_song_destination(uint32_t track)
{
    return fm_ui.page == FM_RACK && fm.mode == FM_SONG && fm_ui.copy_ready && fm_ui.copy_track == track;
}

static void fm_pattern_change(int32_t delta, int banks)
{
    uint32_t track = fm_ui.track;
    if (fm.playing && fm.mode == FM_SONG) {
        fm_queue_song_pattern(track, delta, banks);
        return;
    }
    if (fm_copy_song_destination(track)) {
        fm_ui.copy_dest = fm_shift_pattern(fm_ui.copy_dest, delta, banks);
        return;
    }
    uint8_t *value = fm.mode == FM_SONG ? &fm.arrangement[fm.row][track] : &fm.queued[track];
    *value = fm_shift_pattern(*value, delta, banks);
    if (!fm.playing)
        fm.selected[track] = fm.queued[track];
}

static void fm_notice(const char *message)
{
    fm_ui.message = message;
    fm_ui.message_until = fm1_ms + 1700u;
}

static void fm_toggle_record(void)
{
    fm.auto_arm ^= 1u;
    fm_ui.take_focus = 0;
    if (!fm.auto_arm)
        fm.song_performed = 0;
    fm_notice(fm.auto_arm ? (fm.mode == FM_SONG ? "AUTOMATION ARMED" : "REC ARMED FOR SONG") :
                            "AUTOMATION DISARMED");
    fm_ui.dirty = 1;
}

static void fm_copy_or_paste(int paste)
{
    uint32_t track = fm_ui.track;
    uint32_t pattern = fm_copy_song_destination(track) ? fm_ui.copy_dest : fm_edit_pattern();
    if (fm.playing) {
        fm_notice("STOP TO COPY OR PASTE");
        return;
    }
    if (!paste) {
        fm_ui.copy_ready = 1;
        fm_ui.copy_track = (uint8_t)track;
        fm_ui.copy_dest = fm_ui.copy_pattern = (uint8_t)pattern;
        fm_notice("COPIED   SELECT THEN HOME + REC");
        return;
    }
    if (!fm_ui.copy_ready || fm_ui.copy_track != track) {
        fm_notice("COPY THIS TRACK WITH HOME + EDIT");
        return;
    }
    uint32_t source = fm_ui.copy_pattern;
    if (!fm_lock_copy(track, source, pattern)) {
        fm_notice("DESTINATION STEP FX FULL");
        return;
    }
    fm_bank_t *from = fm_pattern_bank(source), *to = fm_pattern_bank(pattern);
    uint32_t src = fm_pattern_slot(source), dst = fm_pattern_slot(pattern);
    if (source != pattern) {
        if (track < FM_808)
            memcpy(to->bass[track][dst], from->bass[track][src], sizeof to->bass[track][dst]);
        else if (track == FM_808)
            memcpy(to->drum808[dst], from->drum808[src], sizeof to->drum808[dst]);
        else
            memcpy(to->drum909[dst], from->drum909[src], sizeof to->drum909[dst]);
        to->length[track][dst] = from->length[track][src];
    }
    fm_notice(source == pattern ? "SELECT ANOTHER PATTERN" : "PATTERN PASTED");
}

static void fm_set_control(fm_knob_t knob, int32_t value)
{
    if (value == knob.value)
        return;
    if (fm.playing && (knob.type == FM_K_MODE || knob.param == &fm.bars)) {
        fm_notice(knob.type == FM_K_MODE ? "STOP TO CHANGE MODE" : "STOP TO SET SONG LENGTH");
        return;
    }
    if (fm_recording_grid() && fm_ui.track < FM_808) {
        uint32_t field = knob.type == FM_K_STEP_NOTE ? FM_AUTO_NOTE :
            knob.type == FM_K_ACCENT ? FM_AUTO_ACCENT :
            knob.type == FM_K_SLIDE ? FM_AUTO_SLIDE :
            knob.type == FM_K_TIMING ? FM_AUTO_GATE : FM_AUTO_STEP_END;
        if (field != FM_AUTO_STEP_END) {
            fm_record_step_value(fm_ui.cursor[fm_ui.track], field + fm_ui.track, (uint32_t)value);
            return;
        }
    }
    if (knob.param == &fm.settings.pcf_pattern)
        value--;
    int target = fm_auto_target(knob.param);
    if (fm_step_fx_target(target)) {
        if (!fm_lock_set(fm_edit_pattern(), fm_ui.cursor[fm_ui.track], (uint32_t)target, value))
            fm_notice("STEP FX BANK FULL");
        return;
    }
    if (target >= 0 && fm.playing && fm.mode == FM_SONG) {
        if (fm.auto_arm) {
            if (!fm_auto_record(fm_auto_phase(), (uint32_t)target, value))
                fm_notice("AUTOMATION FULL");
            return;
        }
        ((uint8_t *)&fm_live)[target] = (uint8_t)value;
    }
    if (knob.type == FM_K_U16) *(uint16_t *)knob.param = (uint16_t)value;
    else if (knob.type == FM_K_I8) *(int8_t *)knob.param = (int8_t)value;
    else if (knob.type == FM_K_TIMING) fm_set_timing(knob.param, (uint32_t)value);
    else if (knob.type == FM_K_ACCENT || knob.type == FM_K_SLIDE) {
        uint8_t bit = knob.type == FM_K_ACCENT ? FM_ACCENT : FM_SLIDE;
        uint8_t *flags = knob.param;
        *flags = (uint8_t)((*flags & ~bit) | (value ? bit : 0));
    } else *(uint8_t *)knob.param = (uint8_t)value;
    if (knob.param == &fm.bars) {
        if (fm.row >= fm.bars) fm.row = (uint8_t)(fm.bars - 1u);
        if (fm.bar >= fm.bars) fm.bar = 0;
    }
}

static int32_t fm_wrap_control(int32_t index, int32_t delta, int32_t count)
{
    return (index + delta % count + count) % count;
}

static void fm_rack_preset(int32_t delta)
{
    uint32_t track = fm_ui.track;
    if (track >= FM_808) {
        fm_rack_focus_voice();
        uint8_t *start = &fm_ui.rack_start[track];
        *start = (uint8_t)fm_wrap_control(*start, delta, (int32_t)fm_rack_knob_count(track));
        uint32_t kit = track - FM_808;
        fm_ui.lane[kit] = FM_RACK_DRUM_LANES[kit][*start];
    } else {
        fm_knob_t wave = fm_wave_control(track);
        wave.value = fm_sounding()->bass[track].wave;
        fm_set_control(wave, fm_wrap_control(wave.value, delta, FM_WAVE_COUNT));
    }
}

static int fm_module_enabled(uint32_t page, uint32_t track)
{
    switch (page) {
    case FM_MASTER: return (fm.settings.fx_switch & FM_FX_MASTER) != 0;
    case FM_PCF: return fm_sounding()->channel[track].pcf;
    case FM_DELAY: return (fm.settings.fx_switch & FM_FX_DELAY) != 0;
    case FM_DIST: return (fm.settings.channel_switch[track] & FM_CH_DIST) != 0;
    case FM_COMP: return (fm.settings.fx_switch & FM_FX_COMP) != 0;
    default: return fm_channel_enabled(track);
    }
}

static void fm_toggle_module(uint32_t page, uint32_t track)
{
    switch (page) {
    case FM_MASTER: fm.settings.fx_switch ^= FM_FX_MASTER; break;
    case FM_DELAY: fm.settings.fx_switch ^= FM_FX_DELAY; break;
    case FM_DIST: fm.settings.channel_switch[track] ^= FM_CH_DIST; break;
    case FM_COMP: fm.settings.fx_switch ^= FM_FX_COMP; break;
    case FM_PCF: {
        fm_knob_t route = {"PCF", fm_sounding()->channel[track].pcf, 0, 1,
                            &fm.settings.channel[track].pcf, FM_K_U8};
        fm_set_control(route, !route.value);
        break;
    }
    default: fm.settings.channel_switch[track] ^= FM_CH_ON; break;
    }
}

static void fm_clear_bar(void)
{
    if (fm.playing)
        fm_notice("STOP TO CLEAR MOVES");
    else if (fm_ui.clear_bar == fm.row + 1u) {
        fm_auto_clear_bar(fm.row);
        fm_ui.clear_bar = 0;
        fm_notice("BAR MOVES CLEARED");
    } else {
        fm_ui.clear_bar = (uint16_t)(fm.row + 1u);
        fm_notice("WHITE 1 AGAIN CLEARS BAR MOVES");
    }
}

static void fm_rack_release_keys(uint32_t track)
{
    fm_release_held_note(track);
    fm_ui.live_count = 0;
#ifdef KT_ROWKEYS
    fm_ui.velocity_pending = 0;
    fm_ui.velocity_overlap = 0;
#endif
}

static void fm_rack_keyboard(uint32_t notes, uint32_t held, int transpose)
{
    uint32_t track = fm_ui.track, count = fm_ui.live_count;
    uint32_t last = count ? fm_ui.live_keys[count - 1u] : 27u;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t key = fm_ui.live_keys[i];
        if ((held & ~notes) & (1u << key))
            fm_ui.live_keys[kept++] = (uint8_t)key;
    }
    int legato = kept != 0;
#ifdef KT_ROWKEYS
    for (uint32_t presses = notes & ((1u << KT_ROWKEYS) - 1u); presses; presses &= presses - 1u) {
        uint32_t key = (uint32_t)__builtin_ctz(presses);
        kt_dn[key] = 0;
        fm_ui.velocity_start[key] = fm1_ms;
        fm_ui.velocity_pending |= 1u << key;
        if (legato)
            fm_ui.velocity_overlap |= 1u << key;
        else
            fm_ui.velocity_overlap &= ~(1u << key);
    }
    notes |= fm_ui.velocity_pending;
#endif
    uint32_t bass_velocity = 100u;
    int played = 0;
    while (notes) {
        uint32_t key = (uint32_t)__builtin_ctz(notes), bit = 1u << key;
        notes &= notes - 1u;
        uint32_t velocity = 100u;
#ifdef KT_ROWKEYS
        if (fm_ui.velocity_pending & bit) {
            if ((held & bit) && kt_dn[key] < 2u && fm1_ms - fm_ui.velocity_start[key] < 7u)
                continue;
            fm_ui.velocity_pending &= ~bit;
            if ((fm_ui.velocity_overlap & held) & bit)
                legato = 1;
            fm_ui.velocity_overlap &= ~bit;
            if (kt_dn[key] && kt_d[key] < 1023u) {
                /* Driven ADC readings decrease with the force of the landing. */
                int32_t force = fm_limit(1000 - (int32_t)kt_d[key], 0, 400);
                velocity = 24u + (uint32_t)force * 103u / 400u;
            }
        }
#endif
        if (track < FM_808) {
            if (held & bit) {
                fm_ui.live_keys[kept++] = (uint8_t)key;
                bass_velocity = velocity;
                played = 1;
            } else if (!kept) {
                fm_release_held_note(track);
                fm_bass_step_t tap = {fm_key_pitch(key), (uint8_t)(FM_GATE | (velocity >= 105u ? FM_ACCENT : 0u))};
                fm_acid_note(fm_sounding(), track, &tap, 3400u, 0);
            }
        } else if (!key_black(key)) {
            uint32_t kit = track - FM_808, lane = key_place(key);
            if (lane < (kit ? FM_909_LANES : FM_808_ACC)) {
                fm_hit_t *hit = fm_trigger(fm_sounding(), kit, lane, velocity, 0);
                int32_t octave = fm_ui.pitch_octave[track];
                hit->increment = octave < 0 ? hit->increment >> -octave : hit->increment << octave;
            }
        }
    }
    if (track < FM_808) {
#ifdef KT_ROWKEYS
        if (!kept && count && (fm_ui.velocity_pending & fm_ui.velocity_overlap & held))
            return;
#endif
        if (kept) {
            uint32_t current = fm_ui.live_keys[kept - 1u];
            if (!legato)
                fm_release_held_note(track);
            if (played || current != last || transpose)
                fm_play_held_note(track, fm_key_pitch(current), bass_velocity);
        } else if (count) {
            fm_release_held_note(track);
        }
    }
    fm_ui.live_count = (uint8_t)kept;
}

static void fm338_input(void)
{
    uint32_t pressed = fm1_input_edges(0), notes = fm1_input_note_edges();
    uint32_t held = fm1_in.notes, released = fm_ui.keys_down & ~held;
    fm_ui.keys_down = held;
    int32_t enc[NE];
    for (uint32_t i = 0; i < NE; i++)
        enc[i] = panel_enc(i);
    uint32_t buttons = 0, moved = 0, save = 0, clear_project = 0;
    for (uint32_t i = 0; i < NB; i++)
        buttons |= ((pressed >> panel.btn[i]) & 1u) << i;
    for (uint32_t i = 0; i < NE; i++)
        moved |= enc[i] != 0;
    uint32_t keyboard_work = fm_ui.live_count && released;
#ifdef KT_ROWKEYS
    keyboard_work |= fm_ui.velocity_pending;
#endif
    if (!(buttons || notes || moved || keyboard_work))
        return;
    if (buttons || notes || moved)
        fm_ui.dirty = 1;
    fm1_irq_off();
    if (buttons & (1u << B_HOME)) fm_page(FM_RACK);
    int home_held = (fm1_in.buttons & (1u << panel.btn[B_HOME])) != 0;
    int32_t track_delta = fm_ui.page == FM_RACK ? enc[EN_ALGO] : enc[EN_SELECT];
    uint8_t prior_track = fm_ui.track;
    fm_ui.track = (uint8_t)fm_limit(fm_ui.track + track_delta, 0, FM_TRACKS - 1);
    if (fm_ui.page == FM_RACK && (fm_ui.track != prior_track || (buttons & (1u << B_HOME))))
        fm_rack_focus_voice();
    if (moved || notes || (buttons & ~((1u << B_HOME) | (1u << B_SAVE))))
        fm_ui.clear_project = 0;
    if (home_held && fm_ui.page == FM_RACK) {
        if (buttons & (1u << B_EDIT)) {
            fm_copy_or_paste(0);
            buttons &= ~(1u << B_EDIT);
        }
        if (buttons & (1u << B_REC)) {
            fm_copy_or_paste(1);
            buttons &= ~(1u << B_REC);
        }
        if (buttons & (1u << B_SAVE)) {
            if (fm.playing) {
                fm_ui.clear_project = 0;
                fm_notice("STOP TO CLEAR PROJECT");
            } else if (fm_ui.clear_project && (int32_t)(fm_ui.clear_project_until - fm1_ms) > 0) {
                clear_project = 1;
            } else {
                fm_ui.clear_project = 1;
                fm_notice("HOME + SAVE AGAIN TO CLEAR");
                fm_ui.message_until = fm_ui.clear_project_until = fm1_ms + 4000u;
            }
            buttons &= ~(1u << B_SAVE);
        }
    }
    if (buttons & (1u << B_SEQ)) {
        if (!fm.playing) fm.mode = FM_SONG;
        fm_page(FM_ARRANGE);
    }
    if (buttons & (1u << B_ARP)) fm_page(FM_EDIT);
    if (fm_ui.page == FM_EDIT && fm_ui.track >= FM_808) fm_ui.options = 0;
    if (buttons & (1u << B_EDIT)) fm_page(FM_SOUND);
    if (buttons & (1u << B_ENV)) fm_page(FM_ENV);
    if (buttons & (1u << B_GLO)) fm_page(FM_CLOCK);
    if (buttons & (1u << B_FX)) fm_page(FM_MIX);
    if (buttons & (1u << B_LFO)) {
        if (fm_step_fx_page()) {
            fm_ui.step_fx ^= 1u;
            fm_notice(fm_ui.step_fx ? "STEP FX ON" : "STEP FX OFF   BASE SOUND");
        } else if (fm_ui.page == FM_RACK || fm_ui.page == FM_PCF ||
                   fm_ui.page == FM_DELAY || fm_ui.page == FM_ARRANGE ||
                   (fm_ui.page == FM_EDIT && fm_ui.track < FM_808)) {
            fm_ui.options ^= 1u;
            fm_ui.clear_bar = 0;
            fm_ui.message = 0;
        }
    }
    if (buttons & (1u << B_PLAY)) {
        if (!fm.playing && fm_ui.page == FM_ARRANGE)
            fm.mode = FM_SONG;
        fm_transport(!fm.playing);
        fm_ui.take_focus = 0;
    }
    if (enc[EN_ALGO] && fm_recording_grid())
        fm_ui.take_focus &= (uint8_t)~(1u << fm_ui.track);
    if (enc[EN_ALGO] && fm_ui.page != FM_RACK) {
        if (fm_ui.step_fx && fm_step_fx_page()) {
            fm_ui.cursor[fm_ui.track] = (uint8_t)fm_limit(fm_ui.cursor[fm_ui.track] + enc[EN_ALGO], 0, (int32_t)fm_grid_length() - 1);
        } else if (fm_ui.page >= FM_MIX && fm_ui.page <= FM_COMP) {
            fm_page((uint32_t)fm_limit(fm_ui.page + enc[EN_ALGO], FM_MIX, FM_COMP));
        } else if (fm_ui.page == FM_ARRANGE) {
            fm.row = (uint8_t)fm_limit(fm.row + enc[EN_ALGO], 0, fm.bars - 1);
            fm_ui.clear_bar = 0;
        } else if (fm_ui.track >= FM_808) {
            uint32_t kit = fm_ui.track - FM_808;
            fm_ui.lane[kit] = (uint8_t)fm_limit(fm_ui.lane[kit] + enc[EN_ALGO], 0, kit ? FM_909_LANES - 1 : FM_808_ACC);
        } else
            fm_ui.cursor[fm_ui.track] = (uint8_t)fm_limit(fm_ui.cursor[fm_ui.track] + enc[EN_ALGO], 0, (int32_t)fm_grid_length() - 1);
    }
    int32_t pattern_delta = enc[EN_PRESET];
    if (fm_ui.page == FM_RACK) {
        if (enc[EN_PRESET] && (fm_ui.track >= FM_808 || fm_ui.options))
            fm_rack_preset(enc[EN_PRESET]);
        pattern_delta = enc[EN_SELECT];
    } else if (fm_ui.step_fx && fm_ui.page >= FM_MIX && fm_ui.page <= FM_COMP) {
        if (enc[EN_PRESET])
            fm_page((uint32_t)fm_limit(fm_ui.page + enc[EN_PRESET], FM_MIX, FM_COMP));
        pattern_delta = 0;
    }
    if (pattern_delta)
        fm_pattern_change(pattern_delta, 0);
    int32_t oct = (int32_t)((buttons >> B_OCTUP) & 1u) - (int32_t)((buttons >> B_OCTDN) & 1u);
    if (oct && fm_ui.page == FM_ARRANGE) {
        if (fm_ui.options) {
            fm_knob_t bars = fm_control(0);
            fm_set_control(bars, fm_limit(bars.value + oct * FM_ARRANGE_ROWS, 1, FM_ROWS));
        } else {
            fm.row = (uint8_t)fm_limit(fm.row + oct * FM_ARRANGE_ROWS, 0, fm.bars - 1);
        }
        fm_ui.clear_bar = 0;
    } else if (oct && fm_ui.page == FM_RACK && home_held) {
        fm_pattern_change(oct, 1);
    } else if (oct && (fm_ui.page == FM_RACK || fm_bass_note_entry())) {
        int8_t *octave = &fm_ui.pitch_octave[fm_ui.track];
        int32_t low = fm_ui.track < FM_808 ? -1 : -2;
        int32_t high = fm_ui.track < FM_808 ? 3 : 2;
        *octave = (int8_t)fm_limit(*octave + oct, low, high);
        if (fm_ui.page == FM_RACK) {
            static const char *const labels[] = {"OCTAVE -2", "OCTAVE -1", "OCTAVE 0", "OCTAVE +1", "OCTAVE +2", "OCTAVE +3"};
            fm_notice(labels[*octave + 2]);
        }
    }
    fm_ui.cursor[fm_ui.track] = (uint8_t)fm_limit(fm_ui.cursor[fm_ui.track], 0, (int32_t)fm_grid_length() - 1);
    if (buttons & (1u << B_SCL)) {
        fm_toggle_module(fm_ui.page, fm_ui.track);
        if (fm_ui.page < FM_MIX || fm_ui.page > FM_COMP)
            fm_notice(fm_channel_enabled(fm_ui.track) ? "CHANNEL ON" : "CHANNEL OFF");
    }
    if (buttons & (1u << B_REC)) {
        if (fm_step_fx_page() && (fm1_in.buttons & (1u << panel.btn[B_LFO]))) {
            fm_lock_clear(fm_ui.track, fm_edit_pattern(), fm_ui.cursor[fm_ui.track], 1);
            fm_ui.step_fx = 1;
            fm_notice("STEP FX CLEARED");
        } else {
            fm_toggle_record();
        }
    }
    if (fm_ui.page != FM_RACK || fm_ui.track != prior_track)
        fm_rack_release_keys(prior_track);
    if (fm_ui.page == FM_RACK) {
        fm_rack_keyboard(notes, held, oct && !home_held);
        notes = 0;
    }
    for (uint32_t k = 0; k < 27; k++) {
        if (!((notes >> k) & 1u))
            continue;
        if (fm_ui.page >= FM_MIX && fm_ui.page <= FM_COMP) {
            if (!key_black(k) && key_place(k) < 6u)
                fm_page(FM_MIX + key_place(k));
        } else if (fm_ui.page == FM_ARRANGE) {
            if (!key_black(k)) {
                uint32_t row = key_place(k);
                uint32_t bar = (fm.row / FM_ARRANGE_ROWS) * FM_ARRANGE_ROWS + row;
                if (fm_ui.options && row == 0)
                    fm_clear_bar();
                else if (!fm_ui.options && bar < fm.bars) {
                    fm.row = (uint8_t)bar;
                    fm_ui.clear_bar = 0;
                }
            }
        } else if (fm_bass_note_entry() && fm_auto_recording()) {
            fm_record_key(k);
        } else if (fm_bass_note_entry()) {
            uint8_t *cursor = &fm_ui.cursor[fm_ui.track];
            fm_bass_step_t *step = fm_edit_note(*cursor);
            step->note = fm_key_pitch(k);
            fm_set_timing(step, FM_STEP_NOTE);
            if (!fm.playing)
                fm_acid_note(fm_sounding(), fm_ui.track, step, 3400, 0);
            if (*cursor + 1u < fm_edit_length())
                (*cursor)++;
        } else if (fm_ui.page == FM_CLOCK) {
            continue;
        } else if (fm_ui.track >= FM_808 && fm_ui.step_fx && fm_step_fx_page()) {
            if (!key_black(k) && key_place(k) < fm_grid_length())
                fm_ui.cursor[fm_ui.track] = (uint8_t)key_place(k);
        } else if (!key_black(k)) {
            fm_edit_step(key_place(k));
        } else if (fm_ui.track < FM_808) {
            if (!fm.playing) {
                fm_bass_step_t note = {(uint8_t)(29u + k), FM_GATE};
                fm_acid_note(fm_sounding(), fm_ui.track, &note, 3400, 0);
            }
        } else {
            uint32_t kit = fm_ui.track - FM_808;
            uint32_t lane = key_place(k);
            if (fm_ui.page == FM_SOUND || fm_ui.page == FM_ENV || fm_ui.page == FM_EDIT)
                fm_ui.lane[kit] = (uint8_t)lane;
            if (!fm.playing && fm_lane() != FM_808_ACC)
                fm_trigger(fm_sounding(), kit, fm_lane(), 108, 0);
        }
    }
    if (fm_ui.page == FM_RACK && fm_ui.options && fm_ui.track < FM_808 && enc[EN_K1]) {
        uint8_t *start = &fm_ui.rack_start[fm_ui.track];
        *start = (uint8_t)fm_wrap_control(*start, enc[EN_K1], FM_RACK_BASS_KNOBS);
    }
    for (uint32_t k = 0; k < 4; k++) {
        if (!enc[EN_K1 + k])
            continue;
        fm_knob_t knob = fm_control(k);
        if (knob.param) {
            int32_t delta = enc[EN_K1 + k];
            if (knob.hi - knob.lo >= 35 && knob.type != FM_K_STEP_NOTE && knob.param != &fm.bars)
                delta *= 2;
            fm_set_control(knob, fm_limit(knob.value + delta, knob.lo, knob.hi));
        }
    }
    fm_ui.cursor[fm_ui.track] = (uint8_t)fm_limit(fm_ui.cursor[fm_ui.track], 0, (int32_t)fm_grid_length() - 1);
    if (buttons & (1u << B_SAVE))
        save = 1;
    uint32_t save_pattern = fm_copy_song_destination(fm_ui.track) ? fm_ui.copy_dest : fm_edit_pattern();
    if (clear_project) {
        fm_reset();
        memset(&fm_ui, 0, sizeof fm_ui);
        fm_ui.dirty = 1;
    }
    fm1_irq_on();
    if (clear_project) {
        fm_notice(fm338_save_new_project() == 0 ? "PROJECT CLEARED" : "CLEARED IN RAM   SAVE UNAVAILABLE");
    } else if (save) {
        if (fm.playing) {
            fm_notice("STOP TO SAVE");
        } else {
            int rc = fm338_save(save_pattern / FM_PATTERNS);
            if (rc == FM_SAVE_SONG_SPACE)
                fm_notice("SONG FLASH IN USE");
            else if (rc)
                fm_notice("SAVE UNAVAILABLE");
            else
                fm_notice(fm_ui.page == FM_ARRANGE ? "SONG AND MOVES SAVED" : "BANK SAVED");
        }
    }
}

#define FM_MUTED RGB(152, 172, 171)
#define FM_LED RGB(255, 94, 73)

static void fm_led_digit(int32_t x, int32_t y, uint32_t digit)
{
    static const uint8_t masks[] = {63, 6, 91, 79, 102, 109, 125, 7, 127, 111};
    static const int8_t line[7][4] = {
        {2, 0, 7, 2}, {9, 2, 2, 6}, {9, 10, 2, 6}, {2, 16, 7, 2},
        {0, 10, 2, 6}, {0, 2, 2, 6}, {2, 8, 7, 2}
    };
    for (uint32_t i = 0; i < 7; i++)
        cv_rect(x + line[i][0], y + line[i][1], line[i][2], line[i][3],
                masks[digit] & (1u << i) ? FM_LED : RGB(70, 26, 24));
}

static void fm_pattern_text(char text[3], uint32_t pattern)
{
    text[0] = (char)('A' + pattern / FM_PATTERNS);
    text[1] = (char)('1' + pattern % FM_PATTERNS);
    text[2] = 0;
}

static void fm_draw_number(char text[6], int32_t value)
{
    char digits[4];
    uint32_t n = 0, i = 0;
    if (value < 0) {
        text[i++] = '-';
        value = -value;
    }
    do {
        digits[n++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && n < sizeof digits);
    while (n)
        text[i++] = digits[--n];
    text[i] = 0;
}

#include "rack.c"
#include "instrument.c"
#include "arrangement.c"
#include "transport.c"

#ifdef FELUCCA_WEB
static void fm_click_screen(int32_t x, int32_t y)
{
    if (fm_ui.page == FM_PCF && fm_click_pcf_source(x, y))
        return;
    if (fm_ui.track < FM_808 && fm_ui.page >= FM_EDIT && fm_ui.page <= FM_ENV &&
        x >= FM_BASS_MIX_X && x < FM_BASS_MIX_X + FM_BASS_MIX_W &&
        y >= FM_BASS_STATUS_Y && y < FM_BASS_GRID_TOP) {
        fm_toggle_module(FM_MIX, fm_ui.track);
        fm_ui.dirty = 1;
        return;
    }
    if (!fm_bass_note_entry() ||
        y < FM_BASS_GRID_TOP || y >= FM_BASS_GRID_TOP + 5 * FM_BASS_GRID_ROW) {
        fm_press_switch(x, y);
        return;
    }
    for (uint32_t index = 0; index < fm_grid_length(); index++) {
        int32_t left = instrument_step_x(index);
        if (x < left || x >= left + FM_BASS_STEP_WIDTH)
            continue;
        fm_ui.cursor[fm_ui.track] = (uint8_t)index;
        uint32_t row = (uint32_t)(y - FM_BASS_GRID_TOP) / FM_BASS_GRID_ROW;
        if (fm_recording_grid()) {
            uint32_t track = fm_ui.track;
            fm_ui.take_focus &= (uint8_t)~(1u << track);
            fm_bass_step_t step = fm_grid_note(index);
            if (row == 2) fm_record_step_value(index, FM_AUTO_GATE + track, fm_step_timing(&step) == FM_STEP_REST);
            if (row == 3) fm_record_step_value(index, FM_AUTO_ACCENT + track, !(step.flags & FM_ACCENT));
            if (row == 4) fm_record_step_value(index, FM_AUTO_SLIDE + track, !(step.flags & FM_SLIDE));
            fm_ui.dirty = 1;
            break;
        }
        fm_bass_step_t *step = fm_edit_note(index);
        if (row == 2)
            fm_set_timing(step, fm_step_timing(step) == FM_STEP_NOTE ? FM_STEP_REST : FM_STEP_NOTE);
        if (row == 3) step->flags ^= FM_ACCENT;
        if (row == 4) step->flags ^= FM_SLIDE;
        fm_ui.dirty = 1;
        break;
    }
}
#endif

static void fm338_draw(void)
{
    uint32_t track = fm_ui.track, step = fm.play_step[track];
    uint32_t pattern = fm_edit_pattern();
    if (fm_ui.message && (int32_t)(fm1_ms - fm_ui.message_until) >= 0) {
        fm_ui.message = 0;
        fm_ui.clear_bar = 0;
        fm_ui.dirty = 1;
    }
    uint32_t meter_page = fm_ui.page == FM_MASTER || fm_ui.page == FM_COMP ||
        ((fm_ui.page == FM_PCF || fm_ui.page == FM_CLOCK) && fm.playing);
    uint32_t meter_update = meter_page && (uint8_t)(ui.frame - fm_ui.last_frame) >= 3;
    uint32_t rack_update = fm_ui.page == FM_RACK && fm.playing &&
        (uint8_t)(ui.frame - fm_ui.last_frame) >= 4;
    if (!(fm_ui.dirty || ui.force || step != fm_ui.last_step || fm.bar != fm_ui.last_bar ||
          fm.playing != fm_ui.last_playing || pattern != fm_ui.last_pattern || meter_update || rack_update))
        return;
    fm_ui.dirty = ui.force = 0;
    fm_ui.last_step = (uint8_t)step;
    fm_ui.last_bar = fm.bar;
    fm_ui.last_playing = fm.playing;
    fm_ui.last_pattern = (uint8_t)pattern;
    fm_ui.last_frame = (uint8_t)ui.frame;
    if (fm_ui.page == FM_RACK) {
        fm_draw_rack();
        return;
    }
    if (fm_ui.page == FM_ARRANGE) {
        fm_draw_arrangement();
        return;
    }
    if (fm_ui.page >= FM_MIX && fm_ui.page <= FM_COMP) {
        fm_draw_effect();
        return;
    }
    if (fm_ui.page >= FM_EDIT && fm_ui.page <= FM_ENV) {
        fm_draw_instrument();
        return;
    }
    if (fm_ui.page == FM_CLOCK)
        fm_draw_transport();
}

/* SPDX-License-Identifier: GPL-3.0-only */
/* Song motion. Each point has an absolute song subdivision and one parameter.
 * Writing the same position and parameter replaces its point; other moves survive. */
enum { FM_AUTO_RES = 8, FM_AUTO_BAR = FM_STEPS * FM_AUTO_RES, FM_AUTO_LEGACY_MAX = 384, FM_AUTO_MAX = 4096 };
_Static_assert(FM_AUTO_BAR * FM_ROWS - 1 <= UINT16_MAX, "Song positions fit the saved phase");
/* Song step events use IDs reserved inside the arrangement storage range.
 * They only apply at their exact sixteenth and never write to fm_live. */
enum {
    FM_AUTO_NOTE = offsetof(fm_settings_t, legacy_arrangement),
    FM_AUTO_GATE = FM_AUTO_NOTE + 2,
    FM_AUTO_ACCENT = FM_AUTO_GATE + 2,
    FM_AUTO_SLIDE = FM_AUTO_ACCENT + 2,
    FM_AUTO_808 = FM_AUTO_SLIDE + 2,
    FM_AUTO_909 = FM_AUTO_808 + FM_808_ACC + 1,
    FM_AUTO_STEP_END = FM_AUTO_909 + FM_909_LANES
};
_Static_assert(FM_AUTO_STEP_END <= offsetof(fm_settings_t, legacy_bars), "Song steps fit the reserved IDs");

static int fm_auto_is_step(uint32_t target)
{
    return target >= FM_AUTO_NOTE && target < FM_AUTO_STEP_END;
}

typedef struct { uint16_t phase; uint8_t target, value; } fm_auto_point_t;
typedef struct { uint16_t count, reserved; fm_auto_point_t point[FM_AUTO_MAX]; } fm_automation_t;

_Static_assert(offsetof(fm_settings_t, pcf_source) + FM_TRACKS <= 256, "Song automation targets use one byte");
static fm_automation_t fm_automation FM_POOL;
static fm_settings_t fm_live;
static uint32_t fm_auto_next, fm_auto_last, fm_step_frames;

static int fm_auto_range(uint32_t target, int32_t *lo, int32_t *hi)
{
    *lo = 0;
    *hi = 127;
    if (fm_auto_is_step(target)) {
        if (target < FM_AUTO_GATE) {
            *lo = 12;
            *hi = 95;
        } else {
            *hi = target < FM_AUTO_909 ? 1 : 7;
        }
        return 1;
    }
    if (target >= offsetof(fm_settings_t, bass) && target < offsetof(fm_settings_t, channel)) {
        uint32_t param = (target - offsetof(fm_settings_t, bass)) % sizeof(fm_acid_t);
        if (param == offsetof(fm_acid_t, tune)) { *lo = -12; *hi = 12; }
        if (param == offsetof(fm_acid_t, wave)) *hi = FM_WAVE_COUNT - 1;
        return 1;
    }
    if (target >= offsetof(fm_settings_t, channel) && target < offsetof(fm_settings_t, drums)) {
        uint32_t param = (target - offsetof(fm_settings_t, channel)) % sizeof(fm_channel_t);
        if (param == offsetof(fm_channel_t, pan)) { *lo = -64; *hi = 63; }
        if (param == offsetof(fm_channel_t, pcf)) *hi = 1;
        return 1;
    }
    if (target >= offsetof(fm_settings_t, drums) && target < offsetof(fm_settings_t, drums) + sizeof fm.settings.drums) {
        uint32_t param = (target - offsetof(fm_settings_t, drums)) % sizeof(fm_drum_param_t);
        if (param == offsetof(fm_drum_param_t, tune)) { *lo = -12; *hi = 12; }
        return 1;
    }
    if (target >= offsetof(fm_settings_t, dist_shape) &&
        target < offsetof(fm_settings_t, dist_shape) + sizeof fm.settings.dist_shape)
        return 1;
    if (target >= offsetof(fm_settings_t, pcf_source) &&
        target < offsetof(fm_settings_t, pcf_source) + FM_TRACKS) {
        *hi = FM_TRACKS;
        return 1;
    }
    switch (target) {
    case offsetof(fm_settings_t, swing): *hi = 100; break;
    case offsetof(fm_settings_t, delay_steps): *lo = 1; *hi = 6; break;
    case offsetof(fm_settings_t, feedback): *hi = 115; break;
    case offsetof(fm_settings_t, comp): break;
    case offsetof(fm_settings_t, flam_ms): *lo = 5; *hi = 45; break;
    case offsetof(fm_settings_t, pcf_rate): *lo = 1; *hi = 8; break;
    case offsetof(fm_settings_t, pcf_depth): break;
    case offsetof(fm_settings_t, accent808): *hi = 43; break;
    case offsetof(fm_settings_t, pcf_freq):
    case offsetof(fm_settings_t, pcf_q):
    case offsetof(fm_settings_t, pcf_decay):
    case offsetof(fm_settings_t, comp_threshold):
    case offsetof(fm_settings_t, kick909_attack):
    case offsetof(fm_settings_t, snare909_snap): break;
    case offsetof(fm_settings_t, pcf_mode):
    case offsetof(fm_settings_t, delay_triplet): *hi = 1; break;
    case offsetof(fm_settings_t, pcf_pattern): *hi = 31; break;
    case offsetof(fm_settings_t, delay_pan): *lo = -64; *hi = 63; break;
    default: return 0;
    }
    return 1;
}

static int fm_auto_target(const void *param)
{
    uintptr_t address = (uintptr_t)param, base = (uintptr_t)&fm.settings;
    if (address < base || address - base >= sizeof fm.settings)
        return -1;
    uint32_t offset = (uint32_t)(address - base);
    int32_t lo, hi;
    return !fm_auto_is_step(offset) && fm_auto_range(offset, &lo, &hi) ? (int)offset : -1;
}

static int32_t fm_auto_value(uint8_t value)
{
    return value < 128u ? (int32_t)value : (int32_t)value - 256;
}

static uint32_t fm_auto_key(const fm_auto_point_t *point)
{
    return (uint32_t)point->phase * 256u + point->target;
}

static int fm_auto_points_valid(const fm_auto_point_t *points, uint32_t count, uint32_t max, uint32_t bars)
{
    if (count > max)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        const fm_auto_point_t *point = &points[i];
        int32_t lo, hi, value = fm_auto_value(point->value);
        if (point->phase >= FM_AUTO_BAR * bars ||
            (fm_auto_is_step(point->target) && point->phase % FM_AUTO_RES) ||
            !fm_auto_range(point->target, &lo, &hi) || value < lo || value > hi || (i && fm_auto_key(point) <= fm_auto_key(point - 1)))
            return 0;
    }
    return 1;
}

static const fm_settings_t *fm_sounding(void)
{
    return fm.playing && fm.mode == FM_SONG ? &fm_live : &fm.settings;
}

static int fm_auto_recording(void)
{
    return fm.playing && fm.mode == FM_SONG && fm.auto_arm;
}

static uint32_t fm_song_step_phase(uint32_t bar, uint32_t step)
{
    return bar * FM_AUTO_BAR + step * FM_AUTO_RES;
}

static uint32_t fm_auto_phase(void)
{
    uint32_t step = fm.ticks ? (fm.ticks - 1u) % FM_STEPS : 0;
    uint32_t at = fm_step_frames ? (fm_step_frames - fm.frames_left) * FM_AUTO_RES / fm_step_frames : 0;
    if (at >= FM_AUTO_RES)
        at = FM_AUTO_RES - 1u;
    return fm.bar * FM_AUTO_BAR + step * FM_AUTO_RES + at;
}

static void fm_auto_rewind(void)
{
    fm_live = fm.settings;
    fm_auto_next = fm_auto_last = 0;
}

/* Replaying from a later bar catches up on earlier moves. A new loop starts
 * from the stored sound, then reapplies time-zero moves. */
static void fm_auto_play(uint32_t phase)
{
    if (phase < fm_auto_last)
        fm_auto_rewind();
    fm_auto_last = phase;
    while (fm_auto_next < fm_automation.count && fm_automation.point[fm_auto_next].phase <= phase) {
        const fm_auto_point_t *point = &fm_automation.point[fm_auto_next++];
        if (!fm_auto_is_step(point->target))
            ((uint8_t *)&fm_live)[point->target] = point->value;
    }
}

static uint32_t fm_auto_find(uint32_t phase, uint32_t target)
{
    uint32_t low = 0, high = fm_automation.count, key = phase * 256u + target;
    while (low < high) {
        uint32_t mid = (low + high) / 2u;
        if (fm_auto_key(&fm_automation.point[mid]) < key)
            low = mid + 1u;
        else
            high = mid;
    }
    return low;
}

static const fm_auto_point_t *fm_auto_get(uint32_t phase, uint32_t target)
{
    uint32_t index = fm_auto_find(phase, target);
    const fm_auto_point_t *point = &fm_automation.point[index];
    return index < fm_automation.count && point->phase == phase && point->target == target ? point : 0;
}

static int fm_auto_record(uint32_t phase, uint32_t target, int32_t value)
{
    fm_auto_point_t point = {(uint16_t)phase, (uint8_t)target, (uint8_t)value};
    uint32_t low = fm_auto_find(phase, target);
    if (low == fm_automation.count || fm_auto_key(&fm_automation.point[low]) != fm_auto_key(&point)) {
        if (fm_automation.count == FM_AUTO_MAX)
            return 0;
        for (uint32_t i = fm_automation.count++; i > low; i--)
            fm_automation.point[i] = fm_automation.point[i - 1u];
        if (low < fm_auto_next)
            fm_auto_next++;
    }
    fm_automation.point[low] = point;
    if (!fm_auto_is_step(target))
        ((uint8_t *)&fm_live)[target] = point.value;
    return 1;
}

static int fm_auto_record_note(uint32_t phase, uint32_t track, uint32_t note)
{
    uint32_t needed = (fm_auto_get(phase, FM_AUTO_NOTE + track) == 0) +
                      (fm_auto_get(phase, FM_AUTO_GATE + track) == 0);
    if (fm_automation.count + needed > FM_AUTO_MAX)
        return 0;
    fm_auto_record(phase, FM_AUTO_NOTE + track, (int32_t)note);
    fm_auto_record(phase, FM_AUTO_GATE + track, 1);
    return 1;
}

static fm_bass_step_t fm_song_bass(fm_bass_step_t step, uint32_t phase, uint32_t track)
{
    static const uint8_t targets[] = {FM_AUTO_GATE, FM_AUTO_ACCENT, FM_AUTO_SLIDE};
    static const uint8_t flags[] = {FM_GATE, FM_ACCENT, FM_SLIDE};
    const fm_auto_point_t *note = fm_auto_get(phase, FM_AUTO_NOTE + track);
    if (note)
        step.note = note->value;
    for (uint32_t i = 0; i < sizeof targets; i++) {
        const fm_auto_point_t *change = fm_auto_get(phase, targets[i] + track);
        if (change) {
            uint8_t mask = (uint8_t)(flags[i] | (i == 0 ? FM_TIE : 0));
            step.flags = (uint8_t)((step.flags & ~mask) | (change->value ? flags[i] : 0));
            if (i == 0 && change->value && !step.note)
                step.note = 36;
        }
    }
    return step;
}

static uint32_t fm_song_808(uint32_t hits, uint32_t phase)
{
    for (uint32_t i = fm_auto_find(phase, FM_AUTO_808); i < fm_automation.count; i++) {
        const fm_auto_point_t *point = &fm_automation.point[i];
        if (point->phase != phase || point->target >= FM_AUTO_909)
            break;
        uint32_t bit = 1u << (point->target - FM_AUTO_808);
        hits = (hits & ~bit) | (point->value ? bit : 0);
    }
    return hits;
}

static fm_909_step_t fm_song_909(fm_909_step_t hits, uint32_t phase)
{
    for (uint32_t i = fm_auto_find(phase, FM_AUTO_909); i < fm_automation.count; i++) {
        const fm_auto_point_t *point = &fm_automation.point[i];
        if (point->phase != phase || point->target >= FM_AUTO_STEP_END)
            break;
        uint16_t bit = (uint16_t)(1u << (point->target - FM_AUTO_909));
        hits.hit = (uint16_t)((hits.hit & ~bit) | (point->value & 1u ? bit : 0));
        hits.strong = (uint16_t)((hits.strong & ~bit) | (point->value & 2u ? bit : 0));
        hits.flam = (uint16_t)((hits.flam & ~bit) | (point->value & 4u ? bit : 0));
    }
    return hits;
}

static uint32_t fm_auto_clear_bar(uint32_t bar)
{
    uint32_t start = bar * FM_AUTO_BAR, end = start + FM_AUTO_BAR, kept = 0;
    uint32_t count = fm_automation.count;
    for (uint32_t i = 0; i < count; i++) {
        fm_auto_point_t point = fm_automation.point[i];
        if (point.phase < start || point.phase >= end)
            fm_automation.point[kept++] = point;
    }
    fm_automation.count = (uint16_t)kept;
    return count - kept;
}

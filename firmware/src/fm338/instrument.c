/* SPDX-License-Identifier: GPL-3.0-only */

static void instrument_note_name(char name[4], uint32_t note)
{
    static const char pitch[] = "CCDDEFFGGAAB";
    if (!note) {
        name[0] = '-';
        name[1] = 0;
        return;
    }
    uint32_t octave = note / 12u;
    uint32_t pc = note % 12u, n = 0;
    name[n++] = pitch[pc];
    if ((0x54Au >> pc) & 1u)
        name[n++] = '#';
    name[n++] = octave ? (char)('0' + octave - 1u) : '0';
    name[n] = 0;
}

static void instrument_faceplate(uint32_t track, uint32_t pattern, const char *line1, const char *line2)
{
    rack_instrument(4, track, pattern);
    rack_plate(208, 4, 28, RACK_FACE_HEIGHT, RACK_STEEL, RACK_BRIGHT);
    cv_rect(210, 7, 24, 10, RACK_BLACK);
    static const char *const tags[] = {"303 A", "303 B", "808", "909"};
    rack_label(212, 10, tags[track], FM_TINT[track]);
    rack_label(211, 23, line1, RACK_CREAM);
    rack_label(211, 33, line2, FM_MUTED);
}

static void instrument_finish(const char *hint)
{
    cv_text_in(4, 101, 232, &AF_S, fm_ui.message ? fm_ui.message : hint, FM_MUTED, RACK_BLACK);
    cv_blit(0, 120);
}

static void instrument_controls(int32_t y, int32_t height, uint16_t panel, uint16_t ink, uint16_t accent)
{
    rack_plate(5, y, 230, height, panel, RACK_BRIGHT);
    for (uint32_t k = 0; k < 4; k++) {
        fm_knob_t knob = fm_control(k);
        if (!knob.label)
            continue;
        char value[6];
        const char *display = value;
        if (knob.param == &fm.settings.bass[fm_ui.track & 1u].wave)
            display = FM_WAVE_NAMES[knob.value];
        else if (knob.type == FM_K_TIMING)
            display = FM_TIMING_NAMES[knob.value];
        else if (knob.type == FM_K_ACCENT || knob.type == FM_K_SLIDE)
            display = knob.value ? "ON" : "OFF";
        else if (fm_ui.track < FM_808 && knob.param == &fm_edit_note(fm_ui.cursor[fm_ui.track])->note)
            instrument_note_name(value, (uint32_t)knob.value);
        else
            fm_draw_number(value, knob.value);
        int32_t x = 9 + (int32_t)k * 55;
        uint32_t position = (uint32_t)fm_limit(knob.value - knob.lo, 0, knob.hi - knob.lo) *
            127u / (uint32_t)(knob.hi - knob.lo);
        cv_text_in(x, y + 1, 55, &AF_S, knob.label, ink, panel);
        if (height >= 58) {
            rack_dial(x + 28, y + 31, 10, position, ink, accent);
            fx_key(x + 42, y + 21, k);
            int target = fm_auto_target(knob.param);
            if (fm_step_fx_target(target) && fm_lock_get(fm_edit_pattern(), fm_ui.cursor[fm_ui.track], (uint32_t)target))
                cv_rect(x + 44, y + 32, 4, 3, RACK_LED);
            cv_text_in(x, y + height - 18, 55, &AF_M, display, ink, panel);
        } else {
            rack_dial(x + 43, y + 20, 5, position, ink, accent);
            cv_text_in(x, y + 14, 31, &AF_S, display, ink, panel);
            fx_key(x + 30, y + 14, k);
        }
    }
}

enum {
    FM_BASS_STATUS_Y = 32, FM_BASS_GRID_TOP = 49, FM_BASS_GRID_ROW = 13, FM_BASS_STEP_WIDTH = 11,
    FM_BASS_MIX_X = 134, FM_BASS_MIX_W = 47
};

static int32_t instrument_step_x(uint32_t step)
{
    return 32 + (int32_t)step * 12 + (int32_t)(step / 4u) * 3;
}

static void instrument_bass(uint32_t track)
{
    uint32_t pattern = fm_grid_pattern(), length = fm_grid_length();
    uint32_t cursor = fm_ui.cursor[track];
    uint32_t playhead = fm.playing && rack_pattern(track) == pattern ? fm.play_step[track] : FM_STEPS;
    int recording = fm_recording_grid();
    if (recording)
        playhead = fm.ticks && fm_grid_bar() == fm.bar ? (fm.ticks - 1u) % FM_STEPS : FM_STEPS;
    uint32_t editing = fm_ui.page == FM_EDIT;
    uint16_t plate = rack_face(track);
    uint16_t lamp = FM_TINT[track];
    int32_t grid_top = FM_BASS_GRID_TOP, row_height = FM_BASS_GRID_ROW;
    int32_t status = FM_BASS_STATUS_Y;
    cv_begin(240, 120, RACK_BLACK);
    {
        char pattern_text[3];
        fm_pattern_text(pattern_text, pattern);
        rack_plate(5, 4, 230, 25, plate, rack_face_edge(track));
        cv_text_on(12, 6, &AF_M, track ? "303 B" : "303 A", RACK_INK, plate);
        cv_text_on(74, 8, &AF_S, FM_PAGES[fm_ui.page], RACK_INK, plate);
        if (!editing) {
            uint32_t wave = fm_sounding()->bass[track].wave;
            rack_plate(147, 9, 50, 15, RACK_INK, RACK_BRIGHT);
            rack_label(160, 15, FM_WAVE_NAMES[wave], RACK_CREAM);
        }
        cv_rect(202, 9, 26, 14, RACK_BLACK);
        rack_label(211, 14, pattern_text, RACK_LED);
    }
    rack_plate(5, status, 230, 16, RACK_STEEL, RACK_BRIGHT);
    char position[6];
    fm_draw_number(position, cursor + 1);
    rack_label(12, status + 6, "EDIT STEP", RACK_CREAM);
    int32_t counter = 52;
    cv_rect(counter, status + 2, 23, 12, RACK_BLACK);
    rack_label(counter + 6, status + 6, position, RACK_LED);
    uint32_t enabled = fm_module_enabled(FM_MIX, track);
    rack_power(FM_BASS_MIX_X, status + 4, 8, enabled);
    rack_label(FM_BASS_MIX_X + 11, status + 6, enabled ? "MIX ON" : "MIX OFF", RACK_CREAM);
    rack_label(184, status + 6, editing ? "SCL MIX" :
               fm_ui.page == FM_SOUND ? "K3 WAVE" : "SCL MIX", RACK_CREAM);
    if (recording) {
        char bar[6];
        fm_draw_number(bar, (int32_t)fm_grid_bar() + 1);
        rack_label(79, status + 6, "REC BAR", RACK_LED);
        rack_label(110, status + 6, bar, RACK_CREAM);
    } else if (fm_step_fx_page()) {
        const char *state = fm_ui.step_fx ? "STEP FX ON" : "LFO FX";
        rack_label(77, status + 6, state, fm_ui.step_fx ? RACK_GREEN : FM_MUTED);
    }
    if (fm_ui.page == FM_ENV && !fm_ui.step_fx && !recording) {
        char octave_text[6];
        fm_draw_number(octave_text, fm_ui.pitch_octave[track]);
        rack_label(111, status + 6, "OCT", FM_MUTED);
        rack_label(125, status + 6, octave_text, lamp);
    }
    const char *const pitch_rows[] = {"STEP", "NOTE", "GATE", "ACC", "SLIDE"};
    rack_plate(5, grid_top - 1, 230, 119 - grid_top, RGB(41, 48, 50), RACK_BRIGHT);
    for (uint32_t row = 0; row < 5; row++)
        rack_label(6, grid_top + 1 + (int32_t)row * row_height, pitch_rows[row], FM_MUTED);
    for (uint32_t s = 0; s < FM_STEPS; s++) {
        int32_t x = instrument_step_x(s);
        uint32_t live = s < length;
        fm_bass_step_t tone = fm_grid_note(s);
        uint32_t focus = s == cursor;
        uint16_t cell = focus ? RGB(108, 111, 79) : live ? RACK_STEEL : RGB(29, 34, 36);
        cv_rect(x, grid_top, FM_BASS_STEP_WIDTH, 114 - grid_top, cell);
        for (int32_t row = 1; row < 5; row++)
            cv_rect(x, grid_top + row * row_height - 2, FM_BASS_STEP_WIDTH, 1, rack_shade(cell, -2));
        if (s == playhead)
            cv_rect(x, 114, 11, 2, RACK_LED);
        char step_name[6], note_name[4];
        fm_draw_number(step_name, (int32_t)s + 1);
        rack_label(x + (s < 9 ? 4 : 2), grid_top + 2, step_name, focus ? RACK_CREAM : FM_MUTED);
        if (live && (tone.flags & FM_GATE)) {
            instrument_note_name(note_name, tone.note);
            rack_label(x, grid_top + row_height + 2, note_name, RACK_CREAM);
        }
        if (live && (tone.flags & (FM_GATE | FM_TIE))) {
            cv_rect(x + 2, grid_top + 2 * row_height + 2, 7, 4, tone.flags & FM_TIE ? RGB(225, 180, 83) : lamp);
            if (tone.flags & FM_TIE)
                cv_rect(x + 4, grid_top + 2 * row_height + 3, 3, 1, RACK_BLACK);
        }
        if (live && (tone.flags & FM_ACCENT)) cv_rect(x + 3, grid_top + 3 * row_height + 2, 5, 3, RACK_LED);
        if (live && (tone.flags & FM_SLIDE)) cv_rect(x + 3, grid_top + 4 * row_height + 2, 5, 3, RGB(109, 194, 206));
    }
    cv_blit(0, 0);

    cv_begin(240, 120, RACK_BLACK);
    instrument_controls(3, 61, plate, RACK_INK, RACK_CREAM);
    if (editing) {
        rack_plate(5, 68, 230, 28, RACK_STEEL, RACK_BRIGHT);
        char length_text[6], octave_text[6];
        fm_draw_number(length_text, (int32_t)length);
        fm_draw_number(octave_text, fm_ui.pitch_octave[track]);
        rack_label(13, 79, "LENGTH", RACK_CREAM);
        rack_label(49, 79, length_text, lamp);
        rack_label(106, 79, "OCTAVE", RACK_CREAM);
        rack_label(141, 79, octave_text, lamp);
        rack_label(180, 79, fm_ui.options ? "LFO GATE" : "LFO LENGTH", FM_MUTED);
        instrument_finish("KEYS NOTES   ALGO SELECT STEP");
    } else {
        rack_plate(5, 68, 230, 28, RACK_STEEL, RACK_BRIGHT);
        char note[4];
        fm_bass_step_t step = fm_grid_note(cursor);
        instrument_note_name(note, step.note);
        cv_text_on(12, 75, &AF_S, "STEP", RACK_CREAM, RACK_STEEL);
        const char *state = step.flags & FM_TIE ? "HOLD" : step.flags & FM_GATE ? note : "REST";
        cv_text_on(53, 74, &AF_M, state, RACK_CREAM, RACK_STEEL);
        if (step.flags & FM_ACCENT) cv_text_on(113, 75, &AF_S, "ACCENT", RACK_LED, RACK_STEEL);
        if (step.flags & FM_SLIDE) cv_text_on(170, 75, &AF_S, "SLIDE", lamp, RACK_STEEL);
        instrument_finish(fm_ui.page == FM_ENV ? "KEYS NOTES   ALGO SELECT STEP" : "ARP STEPS   ENV FILTER");
    }
}

static const char *const fm_drum_names[2][17] = {
    {"BASS DRUM","SNARE","LOW TOM","MID TOM","HIGH TOM","RIM SHOT","CLAP","COWBELL","CYMBAL",
     "OPEN HAT","CLOSED HAT","LOW CONGA","MID CONGA","HIGH CONGA","CLAVES","MARACAS","ACCENT"},
    {"BASS DRUM","SNARE","LOW TOM","MID TOM","HIGH TOM","RIM SHOT","CLAP","CLOSED HAT","OPEN HAT","CRASH","RIDE"},
};

static void instrument_drum_matrix(int32_t offset, uint32_t pattern)
{
    uint32_t track = fm_ui.track, kit = track - FM_808;
    const fm_bank_t *bank = fm_pattern_bank(pattern);
    uint32_t slot = fm_pattern_slot(pattern);
    uint32_t lanes = kit ? FM_909_LANES : FM_808_ACC + 1u;
    uint32_t playhead = fm.playing && rack_pattern(track) == pattern ? fm.play_step[track] : FM_STEPS;
    uint32_t length = fm_grid_length();
    if (fm_recording_grid() && fm.ticks) playhead = (fm.ticks - 1u) % FM_STEPS;
    int32_t row_h = kit ? 10 : 7;
    for (uint32_t row = 0; row < lanes; row++) {
        uint32_t lane = kit ? row : row ? row - 1 : FM_808_ACC;
        int32_t y = 56 + (int32_t)row * row_h - offset;
        if (y + row_h <= 0 || y >= 120)
            continue;
        uint32_t selected = lane == fm_lane();
        uint16_t base = rack_face(track);
        uint16_t face = selected ? (kit ? RGB(192, 178, 128) : RGB(102, 75, 56)) : base;
        cv_rect(6, y, 228, row_h - 1, face);
        rack_label(11, y + (kit ? 3 : 1), FM_LANES[kit][lane], kit ? RACK_INK : selected ? FM_TINT[track] : RACK_CREAM);
        if (selected)
            cv_rect(6, y, 2, row_h - 1, FM_TINT[track]);
        uint32_t bit = 1u << lane;
        for (uint32_t step = 0; step < FM_STEPS; step++) {
            int32_t x = 35 + (int32_t)step * 12 + (int32_t)(step / 4u) * 2;
            uint32_t base_step = fm_recording_grid() ? step % bank->length[track][slot] : step;
            fm_909_step_t hits909 = bank->drum909[slot][base_step];
            uint32_t hits808 = bank->drum808[slot][base_step];
            if (fm_recording_grid()) {
                uint32_t phase = fm_song_step_phase(fm.bar, step);
                if (kit)
                    hits909 = fm_song_909(hits909, phase);
                else
                    hits808 = fm_song_808(hits808, phase);
            }
            uint32_t hit = kit ? hits909.hit & bit : hits808 & bit;
            uint32_t strong = kit && (hits909.strong & bit), flam = kit && (hits909.flam & bit);
            uint16_t lamp = kit ? (strong ? RGB(228, 231, 156) : RGB(142, 197, 145)) :
                lane == FM_808_ACC ? RACK_LED : RACK_808_KEYS[step / 4u];
            uint16_t off = step < length ? (kit ? RGB(135, 134, 123) : ux_mix(RACK_BLACK, lamp, 50)) :
                RACK_BLACK;
            rack_switch(x, y, 10, row_h - 1, off, lamp, hit && step < length);
            if (flam && step < length) cv_pset(x + 7, y + row_h - 4, RACK_LED);
            if (step == playhead)
                cv_pset(x + 4, y + row_h - 2, RACK_CREAM);
        }
    }
}

static void instrument_drum(uint32_t track)
{
    uint32_t pattern = fm_grid_pattern(), kit = track - FM_808;
    uint16_t plate = rack_face(track);
    uint16_t ink = kit ? RACK_INK : RACK_CREAM;
    cv_begin(240, 120, RACK_BLACK);
    const char *mode = kit && fm_ui.flam_edit ? "FLAM" : fm_ui.page == FM_EDIT ? "STEP" : "VOICE";
    instrument_faceplate(track, pattern, mode, fm_ui.page == FM_EDIT || (kit && fm_ui.flam_edit) ? "WRITE" : "EDIT");
    rack_label(9, 49, fm_recording_grid() ? "REC" : "VOICE", fm_recording_grid() ? RACK_LED : FM_MUTED);
    for (uint32_t step = 0; step < 16; step++) {
        char number[6];
        fm_draw_number(number, (int32_t)step + 1);
        rack_label(37 + (int32_t)step * 12 + (int32_t)(step / 4u) * 2, 49, number,
                   step == fm_ui.cursor[track] ? FM_TINT[track] : RACK_CREAM);
    }
    instrument_drum_matrix(0, pattern);
    cv_blit(0, 0);
    cv_begin(240, 120, RACK_BLACK);
    instrument_drum_matrix(120, pattern);
    rack_plate(5, 57, 230, 15, plate, rack_face_edge(track));
    cv_text_on(11, 57, &AF_S, fm_drum_names[kit][fm_lane()], ink, plate);
    cv_text_r(227, 57, &AF_S, kit ? "LOW  HIGH  FLAM" : "ACCENT LANE", ink, plate);
    instrument_controls(73, 27, plate, ink, FM_TINT[track]);
    instrument_finish(kit ? "WHITE STEPS   ALGO VOICE   K2 FLAM" : "WHITE STEPS   ALGO VOICE OR ACCENT");
}

static void instrument_drum_voice(uint32_t track)
{
    uint32_t kit = track - FM_808, lane = fm_lane(), pattern = fm_edit_pattern();
    uint32_t lane_count = kit ? FM_909_LANES : FM_808_ACC + 1u;
    uint16_t face = rack_face(track), ink = kit ? RACK_INK : RACK_CREAM;
    uint16_t edge = rack_face_edge(track), tint = FM_TINT[track];
    uint32_t partner = kit ? lane : fm_808_partner(lane);
    cv_begin(240, 120, RACK_BLACK);
    instrument_faceplate(track, pattern, "VOICE", "EDIT");
    rack_plate(5, 51, 230, 66, face, edge);
    cv_rect(8, 54, 224, 24, RACK_INK);
    cv_text_on(14, 56, &AF_M, fm_drum_names[kit][lane], RACK_CREAM, RACK_INK);
    if (partner != lane) {
        rack_label(176, 63, "PAIRED", FM_MUTED);
        rack_label(213, 63, FM_LANES[0][partner], tint);
    }
    int32_t stride = kit ? 20 : 13;
    for (uint32_t i = 0; i < lane_count; i++) {
        uint32_t tab = kit ? i : i ? i - 1u : FM_808_ACC;
        int32_t x = 10 + (int32_t)i * stride;
        uint16_t fill = tab == lane ? RGB(118, 93, 51) : tab == partner ? RGB(78, 67, 53) : RACK_INK;
        rack_plate(x, 85, stride - 1, 19, fill, RACK_BRIGHT);
        rack_label(x + (stride - 7) / 2, 92, FM_LANES[kit][tab], tab == lane ? tint : RACK_CREAM);
    }
    cv_blit(0, 0);
    cv_begin(240, 120, RACK_BLACK);
    rack_plate(5, 2, 230, 70, face, edge);
    uint32_t count = 0;
    while (count < 4 && fm_control(count).label)
        count++;
    for (uint32_t k = 0; k < count; k++) {
        fm_knob_t knob = fm_control(k);
        int32_t width = 216 / (int32_t)count;
        int32_t x = 12 + width * (int32_t)k, center = x + width / 2;
        char value[6];
        fm_draw_number(value, knob.value);
        cv_text_in(x, 6, width, &AF_S, knob.label, ink, face);
        rack_dial(center, 37, 13, (uint32_t)(knob.value - knob.lo) * 127u /
                  (uint32_t)(knob.hi - knob.lo), kit ? RGB(114, 111, 93) : RGB(142, 79, 63), RACK_CREAM);
        cv_text_in(x, 53, width, &AF_M, value, ink, face);
        fx_key(center + 17, 24, k);
        int target = fm_auto_target(knob.param);
        if (fm_step_fx_target(target) && fm_lock_get(pattern, fm_ui.cursor[track], (uint32_t)target))
            cv_rect(center + 19, 35, 4, 3, RACK_LED);
    }
    rack_plate(5, 76, 230, 24, face, edge);
    uint32_t playhead = fm.playing && rack_pattern(track) == pattern ? fm.play_step[track] : FM_STEPS;
    uint32_t length = fm_grid_length();
    for (uint32_t i = 0; i < FM_STEPS; i++) {
        int32_t x = 10 + (int32_t)i * 13 + (int32_t)(i / 4u) * 3;
        uint32_t v = fm_step_value(track, pattern, i);
        int focused = fm_ui.step_fx && i == fm_ui.cursor[track];
        uint16_t lamp = kit ? (v & 2u ? tint : RACK_GREEN) : RACK_808_KEYS[i / 4u];
        uint16_t off = kit ? RGB(135, 134, 123) : ux_mix(RACK_BLACK, lamp, 50);
        rack_switch(x, 81, 11, 9, off, lamp, v & 1u);
        if (v & 4u) cv_pset(x + 8, 88, RACK_LED);
        if (focused) {
            cv_rect(x - 1, 80, 13, 1, RACK_GREEN);
            cv_rect(x - 1, 90, 13, 1, RACK_GREEN);
            cv_rect(x - 1, 81, 1, 9, RACK_GREEN);
            cv_rect(x + 11, 81, 1, 9, RACK_GREEN);
        }
        if (i == playhead)
            cv_rect(x + 2, 92, 7, 1, RACK_LED);
        char number[6];
        fm_draw_number(number, i + 1);
        rack_label(x + (i < 9 ? 4 : 2), 94, number,
                   focused ? RACK_GREEN : i < length ? ink : FM_MUTED);
    }
    instrument_finish(fm_ui.step_fx ? "STEP FX   ALGO OR WHITE KEYS" : "ALGO VOICE   LFO STEP FX");
}

static void fm_draw_instrument(void)
{
    if (fm_ui.track < FM_808)
        instrument_bass(fm_ui.track);
    else if (fm_ui.page == FM_SOUND || fm_ui.page == FM_ENV)
        instrument_drum_voice(fm_ui.track);
    else
        instrument_drum(fm_ui.track);
}

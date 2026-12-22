/* SPDX-License-Identifier: GPL-3.0-only */
/* Original rack artwork at the FM-1 LCD's native resolution. */
enum { RACK_TOP = 34, RACK_ROW = 48, RACK_FACE_HEIGHT = 44 };

#define RACK_BLACK RGB(15, 18, 21)
#define RACK_STEEL RGB(68, 78, 77)
#define RACK_OLIVE RGB(115, 111, 58)
#define RACK_BLUE RGB(50, 65, 104)
#define RACK_GREEN RGB(158, 229, 94)
#define RACK_BRIGHT RGB(116, 138, 138)
#define RACK_INK RGB(33, 41, 42)
#define RACK_CREAM RGB(225, 221, 198)
#define RACK_LED RGB(243, 98, 72)

#define RACK_GLYPH(a,b,c,d,e) ((a) << 12 | (b) << 9 | (c) << 6 | (d) << 3 | (e))
static void rack_label(int32_t x, int32_t y, const char *label, uint16_t color)
{
    static const uint16_t glyph[] = {
        RACK_GLYPH(2,5,7,5,5), RACK_GLYPH(6,5,6,5,6), RACK_GLYPH(3,4,4,4,3),
        RACK_GLYPH(6,5,5,5,6), RACK_GLYPH(7,4,6,4,7), RACK_GLYPH(7,4,6,4,4),
        RACK_GLYPH(3,4,5,5,3), RACK_GLYPH(5,5,7,5,5), RACK_GLYPH(7,2,2,2,7),
        RACK_GLYPH(1,1,1,5,2), RACK_GLYPH(5,5,6,5,5), RACK_GLYPH(4,4,4,4,7),
        RACK_GLYPH(5,7,7,5,5), RACK_GLYPH(5,7,7,7,5), RACK_GLYPH(2,5,5,5,2),
        RACK_GLYPH(6,5,6,4,4), RACK_GLYPH(2,5,5,7,3), RACK_GLYPH(6,5,6,5,5),
        RACK_GLYPH(3,4,2,1,6), RACK_GLYPH(7,2,2,2,2), RACK_GLYPH(5,5,5,5,7),
        RACK_GLYPH(5,5,5,5,2), RACK_GLYPH(5,5,7,7,5), RACK_GLYPH(5,5,2,5,5),
        RACK_GLYPH(5,5,2,2,2), RACK_GLYPH(7,1,2,4,7),
        RACK_GLYPH(7,5,5,5,7), RACK_GLYPH(2,6,2,2,7), RACK_GLYPH(6,1,2,4,7),
        RACK_GLYPH(6,1,2,1,6), RACK_GLYPH(5,5,7,1,1), RACK_GLYPH(7,4,6,1,6),
        RACK_GLYPH(3,4,6,5,2), RACK_GLYPH(7,1,2,2,2), RACK_GLYPH(2,5,2,5,2),
        RACK_GLYPH(2,5,3,1,6)
    };
    for (; *label; label++, x += 4) {
        uint16_t g = *label >= 'A' && *label <= 'Z' ? glyph[*label - 'A'] :
            *label >= '0' && *label <= '9' ? glyph[26 + *label - '0'] :
            *label == '-' ? RACK_GLYPH(0,0,7,0,0) :
            *label == '#' ? RACK_GLYPH(5,7,5,7,5) : 0;
        for (int32_t j = 0; j < 5; j++)
            for (int32_t i = 0; i < 3; i++)
                if ((g >> (14 - j * 3 - i)) & 1u)
                    cv_pset(x + i, y + j, color);
    }
}
#undef RACK_GLYPH

static uint16_t rack_shade(uint16_t color, int32_t change)
{
    uint32_t r = (uint32_t)fm_limit((int32_t)(color >> 11) + change, 0, 31);
    uint32_t g = (uint32_t)fm_limit((int32_t)((color >> 5) & 63u) + change * 2, 0, 63);
    uint32_t b = (uint32_t)fm_limit((int32_t)(color & 31u) + change, 0, 31);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void rack_plate(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color, uint16_t edge)
{
    cv_rect(x, y, w, h, color);
    if (w >= 24 && h >= 10) {
        const uint16_t grain[] = {rack_shade(color, -2), rack_shade(color, -1),
                                  rack_shade(color, 1), rack_shade(color, 2)};
        /* Sparse flecks and short horizontal scratches in faceplate coordinates.
         * A relocated or partially blitted module keeps the same finish. */
        int32_t first = fm_limit(-y, 2, h - 2);
        int32_t last = fm_limit((int32_t)cv_h - y, 2, h - 2);
        for (int32_t row = first; row < last; row++) {
            uint32_t grit = ((uint32_t)row * 314159u + (uint32_t)(w * 17 + x)) ^ color;
            for (int32_t col = 3 + (int32_t)(grit & 7u); col < w - 4; col += 3 + (int32_t)((grit >> 27) & 7u)) {
                grit = grit * 1664525u + 1013904223u;
                uint16_t tone = grain[(grit >> 29) & 3u];
                cv_pset(x + col, y + row, tone);
                if ((grit & 7u) == 0)
                    cv_pset(x + col + 1, y + row, tone);
            }
        }
        cv_rect(x + 1, y + h - 2, w - 2, 1, rack_shade(color, -3));
    }
    cv_rect(x, y, w, 1, edge);
    cv_rect(x, y + 1, 1, h - 2, rack_shade(edge, -2));
    cv_rect(x, y + h - 1, w, 1, RACK_BLACK);
    cv_rect(x + w - 1, y + 1, 1, h - 2, RACK_BLACK);
}

static void rack_switch(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t off, uint16_t lamp, uint32_t on)
{
    cv_rect(x, y, w, h, RACK_BLACK);
    cv_rect(x + 1, y + 1, w - 2, h - 2, off);
    cv_rect(x + 1, y + 1, w - 2, 1, on ? rack_shade(lamp, 1) : rack_shade(off, 3));
    cv_rect(x + 1, y + h - 2, w - 2, 1, rack_shade(off, -3));
    if (on)
        cv_rect(x + 2, y + 2, w - 4, h > 6 ? 3 : 1, lamp);
}

static void rack_dial(int32_t x, int32_t y, int32_t radius, uint32_t value, uint16_t rim, uint16_t mark)
{
    static const int8_t dx[] = {-6,-7,-6,-3,0,3,6,7,6};
    static const int8_t dy[] = {4,0,-3,-6,-7,-6,-3,0,4};
    uint32_t tick = (value * 8u + 63u) / 127u;
    int32_t outer = radius * radius;
    int32_t inner = (radius - 1) * (radius - 1);
    uint16_t crown = rack_shade(rim, 3), base = rack_shade(rim, -3);
    for (int32_t i = -radius; i <= radius; i++)
        for (int32_t j = -radius; j <= radius; j++) {
            int32_t d = i * i + j * j;
            if (d <= outer) {
                uint16_t color = i + j >= radius / 2 ? base : i + j < -radius / 2 ? crown : rim;
                cv_pset(x + j, y + i, d <= inner ? color : i + j < 0 ? RACK_BRIGHT : RACK_BLACK);
            }
        }
    cv_line(x, y, x + dx[tick] * (radius - 1) / 7, y + dy[tick] * (radius - 1) / 7, mark);
}

static uint32_t rack_pattern(uint32_t track)
{
    if (fm.playing)
        return fm_current_pattern(track);
    if (fm_copy_song_destination(track))
        return fm_ui.copy_dest;
    return fm.mode == FM_SONG ? fm.settings.arrangement[fm.row][track] : fm.queued[track];
}

static void rack_selector(int32_t y, uint32_t track, uint32_t pattern)
{
    int32_t selected = track == fm_ui.track;
    uint16_t lamp = FM_TINT[track];
    rack_plate(6, y, 31, RACK_FACE_HEIGHT, RGB(48, 53, 61), RACK_BRIGHT);
    cv_rect(8, y + 2, 27, 8, selected ? RGB(100, 61, 53) : RACK_BLACK);
    rack_label(9, y + 4, "PATTERN", selected ? RACK_CREAM : FM_MUTED);
    for (uint32_t p = 0; p < FM_PATTERNS; p++) {
        int32_t x = 8 + (int32_t)(p % 4u) * 7;
        int32_t row = y + 13 + (int32_t)(p / 4u) * 8;
        rack_switch(x, row, 6, 7, RGB(108, 116, 119), lamp, (p == fm_pattern_slot(pattern)));
    }
    char digits[3];
    uint32_t pending = fm_ui.page == FM_RACK && fm.playing && fm.mode == FM_SONG &&
                       (fm.song_pending & (1u << track));
    fm_pattern_text(digits, pending ? fm.song_queue[track] : pattern);
    cv_rect(9, y + 30, 25, 11, RACK_BLACK);
    rack_label(11, y + 33, digits, pending ? RACK_GREEN : RACK_LED);
    uint32_t length = fm_pattern_bank(pattern)->length[track][fm_pattern_slot(pattern)];
    digits[0] = (char)('0' + length / 10);
    digits[1] = (char)('0' + length % 10);
    rack_label(25, y + 33, digits, FM_MUTED);
}

static void rack_power(int32_t x, int32_t y, int32_t size, uint32_t active)
{
    rack_switch(x, y, size, size, RGB(62, 77, 57), RACK_GREEN, active);
    if (active)
        cv_pset(x + 2, y + 2, RGB(217, 244, 157));
}

static void rack_mix_strip(int32_t y, uint32_t track)
{
    const fm_channel_t *mix = &fm_sounding()->channel[track];
    rack_plate(181, y, 26, RACK_FACE_HEIGHT, RACK_STEEL, RACK_BRIGHT);
    rack_plate(183, y + 2, 22, 10, RACK_OLIVE, rack_shade(RACK_OLIVE, 3));
    rack_power(184, y + 3, 8, fm_channel_enabled(track));
    rack_label(193, y + 4, "MIX", RACK_CREAM);
    cv_rect(188, y + 14, 3, 25, RACK_BLACK);
    for (int32_t tick = 0; tick < 6; tick++)
        cv_rect(185, y + 16 + tick * 4, 2, 1, RACK_BRIGHT);
    int32_t level = y + 36 - (int32_t)mix->level * 20 / 127;
    cv_rect(186, level, 7, 3, RACK_CREAM);
    rack_dial(199, y + 18, 4, (uint32_t)(mix->pan + 64), RACK_BRIGHT, RACK_CREAM);
    rack_dial(199, y + 31, 4, mix->send, RACK_BRIGHT, RACK_CREAM);
    rack_label(194, y + 37, "DLY", FM_MUTED);
}

static const uint16_t RACK_808_KEYS[] = {
    RGB(232, 75, 61), RGB(225, 134, 43), RGB(226, 195, 80), RGB(216, 217, 181)
};

static uint16_t rack_face(uint32_t track)
{
    static const uint16_t face[FM_TRACKS] = {
        RGB(195, 200, 193), RGB(180, 195, 192), RGB(49, 49, 46), RGB(211, 204, 180)
    };
    return face[track];
}

static uint16_t rack_face_edge(uint32_t track)
{
    return track == FM_808 ? RGB(105, 103, 86) : RACK_CREAM;
}

static void rack_steps(int32_t x0, int32_t y, uint32_t track, uint32_t pattern)
{
    for (uint32_t step = 0; step < 16; step++) {
        int32_t x = x0 + (int32_t)step * 8 + (int32_t)(step / 4) * 2;
        uint32_t v = fm_step_value(track, pattern, step);
        uint16_t accent = track == FM_808 ? RACK_808_KEYS[step / 4] : FM_TINT[track];
        uint16_t face = track == FM_808 ? ux_mix(RACK_BLACK, accent, 50) : RGB(135, 134, 123);
        rack_switch(x, y, 7, 8, face, accent, v & 1u);
        if (v & 2u)
            cv_pset(x + 3, y + 5, RACK_LED);
        if (v & 4u)
            cv_pset(x + 4, y + 5, RACK_CREAM);
        if (fm.playing && step == fm.play_step[track])
            cv_rect(x + 1, y + 8, 5, 1, RACK_LED);
    }
}

static void rack_knob_number(int32_t x, int32_t y, uint32_t track, uint32_t index)
{
    if (fm_ui.page != FM_RACK || !fm_ui.options || track != fm_ui.track)
        return;
    uint32_t count = fm_rack_knob_count(track);
    uint32_t hardware_knob = (index + count - fm_ui.rack_start[track]) % count;
    if (hardware_knob >= FM_RACK_EDIT_KNOBS)
        return;
    char number[] = {(char)('2' + hardware_knob), 0};
    cv_rect(x - 4, y, 9, 8, FM_TINT[track]);
    rack_label(x - 1, y + 2, number, RACK_INK);
}

static void rack_bass_values(uint32_t track, int32_t values[6])
{
    const fm_acid_t *a = &fm_sounding()->bass[track];
    values[0] = a->tune;
    values[1] = a->cut;
    values[2] = a->res;
    values[3] = a->env;
    values[4] = a->decay;
    values[5] = a->accent;
}

static uint32_t rack_bass_dial(uint32_t index, int32_t value)
{
    return (uint32_t)(index ? value : (value + 12) * 127 / 24);
}

static void rack_bass(int32_t y, uint32_t track)
{
    uint16_t face = rack_face(track);
    const fm_acid_t *a = &fm_sounding()->bass[track];
    int32_t values[6];
    rack_bass_values(track, values);
    rack_plate(39, y, 141, RACK_FACE_HEIGHT, face, RACK_CREAM);
    rack_label(43, y + 4, FM_NAMES[track], RACK_INK);
    cv_rect(43, y + 14, 24, 13, rack_shade(face, -6));
    cv_rect(44, y + 15, 22, 11, RACK_BLACK);
    uint16_t signal = FM_TINT[track];
    static const uint8_t trace[FM_WAVE_COUNT][13] = {
        {6,5,4,3,2,1,0,6,5,4,3,2,1},
        {6,6,6,0,0,0,0,6,6,6,0,0,0},
        {6,5,4,3,2,1,0,1,2,3,4,5,6},
        {3,5,6,6,5,4,3,1,0,0,1,2,3},
    };
    const uint8_t *wave = trace[a->wave];
    for (int32_t i = 0; i < 12; i++)
        cv_line(47 + i, y + 16 + wave[i], 48 + i, y + 16 + wave[i + 1], signal);
    for (uint32_t i = 0; i < 6; i++) {
        int32_t x = 84 + 16 * (int32_t)i;
        rack_label(x - (i ? 6 : 8), y + 4, FM_RACK_BASS_NAMES[i], RACK_INK);
        cv_pset(x, y + 13, rack_shade(face, -5));
        rack_dial(x, y + 24, 7, rack_bass_dial(i, values[i]), RGB(101, 110, 103), RACK_CREAM);
        cv_pset(x - 5, y + 33, rack_shade(face, -4));
        cv_pset(x + 5, y + 33, rack_shade(face, -4));
        rack_knob_number(x, y + 31, track, i);
    }
    rack_label(43, y + 30, FM_WAVE_NAMES[a->wave], RACK_INK);
    cv_rect(41, y + 39, 137, 1, rack_shade(face, -5));
    cv_rect(41, y + 40, 137, 1, rack_shade(face, 3));
}

static void rack_drum(int32_t y, uint32_t track, uint32_t pattern)
{
    uint32_t kit = track - FM_808;
    uint16_t face = rack_face(track);
    uint16_t ink = kit ? RACK_INK : RACK_CREAM;
    rack_plate(39, y, 141, RACK_FACE_HEIGHT, face, rack_face_edge(track));
    rack_label(43, y + 4, FM_NAMES[track], ink);
    if (track == fm_ui.track) {
        cv_rect(43, y + 14, 23, 12, RACK_BLACK);
        rack_label(48, y + 17, FM_LANES[kit][fm_lane()], FM_TINT[track]);
    } else {
        rack_label(43, y + 17, kit ? "FLAM" : "ACC", ink);
    }
    uint32_t start = fm_ui.page == FM_RACK && track == fm_ui.track ?
        fm_ui.rack_start[track] : 0;
    uint32_t visible_tail = FM_RACK_VISIBLE_DRUMS - FM_RACK_EDIT_KNOBS;
    uint32_t first = start > visible_tail ? start - visible_tail : 0;
    const fm_settings_t *sound = fm_sounding();
    for (uint32_t i = 0; i < FM_RACK_VISIBLE_DRUMS; i++) {
        int32_t x = 75 + 13 * (int32_t)i;
        uint32_t index = (first + i) % fm_rack_knob_count(track);
        uint32_t lane = FM_RACK_DRUM_LANES[kit][index];
        uint32_t level = lane == FM_808_ACC ? sound->accent808 * 127u / 43u : sound->drums[kit][lane].level;
        rack_label(x - 3, y + 4, FM_LANES[kit][lane], ink);
        rack_dial(x, y + 21, 5, level,
                  kit ? RGB(118, 117, 104) : RGB(128, 90, 72), RACK_CREAM);
        rack_knob_number(x, y + 25, track, index);
    }
    rack_steps(42, y + 33, track, pattern);
}

/* HOME and EDIT use the same faceplate, including its live controls and lamps. */
static void rack_instrument(int32_t y, uint32_t track, uint32_t pattern)
{
    rack_selector(y, track, pattern);
    if (track < FM_808)
        rack_bass(y, track);
    else
        rack_drum(y, track, pattern);
    rack_mix_strip(y, track);
    if (fm_ui.track == track)
        cv_rect(3, y, 2, RACK_FACE_HEIGHT, FM_TINT[track]);
}

static void rack_module_stack(int32_t y_base)
{
    static const char *const names[] = {"MSTR", "PCF", "DELAY", "DIST", "COMP"};
    static const uint16_t hues[] = {
        RACK_OLIVE, RACK_BLUE, RGB(55, 78, 117), RGB(62, 72, 109), RGB(80, 94, 79)
    };
    const fm_channel_t *mix = &fm_sounding()->channel[fm_ui.track];
    const uint8_t values[] = {(uint8_t)fm_limit(song.master_q12 / 32, 0, 127), fm_sounding()->pcf_depth,
        fm_sounding()->feedback, mix->drive, fm_sounding()->comp};
    for (int32_t module = 0; module < 5; module++) {
        int32_t y = RACK_TOP + 38 * module - y_base;
        rack_plate(208, y, 28, 36, RACK_STEEL, RACK_BRIGHT);
        cv_rect(210, y + 2, 24, 9, hues[module]);
        rack_label(212, y + 4, names[module], RACK_CREAM);
        rack_power(210, y + 13, 8, fm_module_enabled(FM_MASTER + (uint32_t)module, fm_ui.track));
        rack_dial(224, y + 24, 6, values[module], RACK_BRIGHT, RACK_CREAM);
    }
}

enum { RACK_REC_X = 91, RACK_REC_Y = 13, RACK_REC_W = 20, RACK_REC_H = 13 };

static void rack_transport(void)
{
    rack_plate(5, 3, 231, 27, RACK_STEEL, RACK_BRIGHT);
    rack_plate(9, 6, 37, 21, RGB(32, 19, 17), RACK_BLACK);
    uint32_t tempo = fm.settings.bpm;
    if (tempo >= 100)
        fm_led_digit(10, 7, tempo / 100u);
    fm_led_digit(22, 7, tempo / 10u % 10u);
    fm_led_digit(34, 7, tempo % 10u);
    uint16_t button_face = RGB(123, 137, 134);
    rack_switch(49, 13, 20, 13, button_face, RGB(169, 224, 161), fm.playing);
    rack_switch(70, 13, 20, 13, button_face, RACK_LED, !fm.playing);
    cv_line(56, 17, 56, 22, RACK_INK);
    cv_line(56, 17, 61, 20, RACK_INK);
    cv_line(56, 22, 61, 20, RACK_INK);
    cv_rect(78, 17, 5, 5, RACK_INK);
    uint16_t record_dot = fm_auto_recording() ? RACK_LED : fm.auto_arm ? RGB(200, 68, 42) : RGB(116, 46, 43);
    rack_switch(RACK_REC_X, RACK_REC_Y, RACK_REC_W, RACK_REC_H, button_face, record_dot, fm.auto_arm);
    cv_rrect(RACK_REC_X + 7, RACK_REC_Y + 5, 6, 6, -3, record_dot, button_face);
    cv_text_r(233, 6 - AF_L_CAP_Y, &AF_L, "FM338", RACK_CREAM, RACK_STEEL);
}

static void rack_edit_labels(int32_t y)
{
    uint16_t tint = FM_TINT[fm_ui.track];
    rack_plate(5, y, 49, 16, RACK_STEEL, RACK_BRIGHT);
    rack_label(9, y + 3, fm_ui.track < FM_808 ? "1 SCROLL" : "PRESETS", tint);
    rack_label(9, y + 9, fm_ui.track < FM_808 ? "PRESET WAVE" : "DRUM VOICE", RACK_CREAM);
    for (uint32_t slot = 0; slot < FM_RACK_EDIT_KNOBS; slot++) {
        fm_knob_t knob = fm_control(slot + 1u);
        int32_t x = 57 + 59 * (int32_t)slot;
        rack_plate(x, y, 57, 16, RACK_STEEL, RACK_BRIGHT);
        char number[] = {(char)('2' + slot), 0}, value[6];
        cv_rect(x + 3, y + 4, 9, 8, tint);
        rack_label(x + 6, y + 6, number, RACK_INK);
        rack_label(x + 15, y + 6, knob.label, RACK_CREAM);
        fm_draw_number(value, knob.value);
        rack_label(x + 36, y + 6, value, tint);
    }
}

/* Three strips let both pairs of instruments use taller rows within the DMA canvas. */
static void fm_draw_rack(void)
{
    static const int32_t band_edges[] = {0, 31, 128, 240};
    for (uint32_t band = 0; band < 3; band++) {
        int32_t top = band_edges[band], height = band_edges[band + 1] - top;
        cv_begin(240, (uint32_t)height, RACK_BLACK);
        if (band == 0) {
            rack_transport();
        } else {
            rack_module_stack(top);
            for (uint32_t track = 0; track < FM_TRACKS; track++) {
                int32_t y = RACK_TOP + (int32_t)track * RACK_ROW - top;
                if (y >= 0 && y + RACK_FACE_HEIGHT <= height)
                    rack_instrument(y, track, rack_pattern(track));
            }
        }
        if (band == 2) {
            if (fm_ui.options && !fm_ui.message && !fm_ui.copy_ready) {
                rack_edit_labels(222 - top);
            } else if (!fm_ui.message && !fm_ui.copy_ready && fm_ui.track >= FM_808 &&
                       !(fm.playing && fm.mode == FM_SONG)) {
                rack_label(5, 222 - top, "ALGORITHM KIT   SELECT PATTERN", FM_MUTED);
                rack_label(5, 230 - top, "PRESETS DRUM   LFO LEVELS", FM_TINT[fm_ui.track]);
            } else {
                const char *hint = fm_ui.message ? fm_ui.message : fm_ui.copy_ready ?
                    "SELECT PATTERN   HOME + REC PASTE" : fm.playing && fm.mode == FM_SONG ?
                    (fm.auto_arm ? "REC ON   SELECT NEXT BAR" : "SELECT NEXT BAR   ALGO TRACK") :
                    "LFO KNOBS   SELECT PATTERN   ALGO TRACK";
                cv_text_in(4, 224 - top, 232, &AF_S, hint, FM_MUTED, RACK_BLACK);
            }
        }
        cv_blit(0, (uint32_t)top);
    }
}

#include "effects_panel.c"

#ifdef __EMSCRIPTEN__
static void fm_press_switch(int32_t x, int32_t y)
{
    uint32_t page = fm_ui.page, track = fm_ui.track;
    if (page >= FM_MIX && page <= FM_COMP && x >= 5 && x < 233 && y >= 224 && y < 238) {
        fm_page(FM_MIX + (uint32_t)(x - 5) / 38u);
    } else if (page >= FM_MIX && page <= FM_COMP && x >= 8 && x < 30 && y >= 7 && y < 33) {
        fm_toggle_module(page, track);
    } else if (page == FM_RACK && x >= RACK_REC_X && x < RACK_REC_X + RACK_REC_W &&
               y >= RACK_REC_Y && y < RACK_REC_Y + RACK_REC_H) {
        fm_toggle_record();
    } else if (page == FM_RACK && x >= 181 && x < 207 && y >= RACK_TOP &&
               y < RACK_TOP + RACK_ROW * FM_TRACKS && (y - RACK_TOP) % RACK_ROW < 12) {
        track = (uint32_t)(y - RACK_TOP) / RACK_ROW;
        fm_toggle_module(FM_MIX, track);
    } else if (page == FM_RACK && x >= 208 && x < 220 && y >= RACK_TOP + 11 &&
               y < RACK_TOP + 38 * 5 && (y - RACK_TOP) % 38 >= 11 &&
               (y - RACK_TOP) % 38 < 23) {
        fm_toggle_module(FM_MASTER + (uint32_t)(y - RACK_TOP) / 38, track);
    } else {
        return;
    }
    fm_ui.dirty = 1;
}
#endif

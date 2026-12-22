/* SPDX-License-Identifier: GPL-3.0-only */

static void fx_lamp(int32_t x, int32_t y, uint32_t active)
{
    cv_rect(x, y, 10, 10, RACK_BLACK);
    cv_rect(x + 1, y + 1, 8, 8, active ? RGB(92, 150, 52) : RGB(56, 65, 49));
    cv_rect(x + 2, y + 2, 5, 5, active ? RACK_GREEN : RGB(69, 79, 57));
    if (active)
        cv_pset(x + 3, y + 3, RGB(217, 244, 157));
}

static void fx_window(int32_t x, int32_t y, uint32_t value, uint32_t digits)
{
    int32_t width = (int32_t)digits * 13 + 10;
    rack_plate(x, y, width, 29, RGB(32, 19, 17), RACK_BLACK);
    for (uint32_t digit = 0; digit < digits; digit++) {
        fm_led_digit(x + width - 17 - (int32_t)digit * 13, y + 5, value % 10u);
        value /= 10u;
    }
}

static void fx_fader(int32_t x, int32_t y, int32_t height, uint32_t value)
{
    for (int32_t i = 0; i <= 8; i++) {
        int32_t tick = y + height * i / 8;
        int32_t width = i % 2 ? 7 : 11;
        cv_rect(x - width - 3, tick, width, 1, RACK_BRIGHT);
        cv_rect(x + 4, tick, width, 1, RACK_BRIGHT);
    }
    cv_rect(x - 2, y - 4, 5, height + 8, rack_shade(RACK_STEEL, 4));
    cv_rect(x - 1, y - 3, 3, height + 6, RACK_BLACK);
    int32_t cap = y + height - (int32_t)(value * (uint32_t)height / 127u);
    rack_plate(x - 11, cap - 5, 23, 11, RGB(72, 77, 73), RGB(149, 157, 147));
    cv_rect(x - 9, cap - 1, 19, 2, RGB(181, 189, 172));
    cv_rect(x - 9, cap + 2, 19, 2, RGB(38, 46, 45));
}

static void fx_marks(int32_t x, int32_t y, int32_t radius)
{
    static const int8_t dx[] = {-7,-8,-6,-4,0,4,6,8,7};
    static const int8_t dy[] = {5,1,-4,-7,-8,-7,-4,1,5};
    for (uint32_t i = 0; i < 9; i++) {
        int32_t x1 = x + dx[i] * (radius + 3) / 8, y1 = y + dy[i] * (radius + 3) / 8;
        int32_t x2 = x + dx[i] * (radius + 6) / 8, y2 = y + dy[i] * (radius + 6) / 8;
        cv_line(x1, y1, x2, y2, i % 2 ? RACK_BRIGHT : RACK_CREAM);
    }
}

static void fx_key(int32_t x, int32_t y, uint32_t index)
{
    char text[] = {(char)('1' + index), 0};
    cv_rect(x, y, 9, 9, RACK_BLACK);
    rack_label(x + 3, y + 2, text, RACK_CREAM);
}

static const char *fx_source_name(uint32_t source)
{
    return source ? FM_NAMES[source - 1u] : "PATTERN";
}

enum {
    FX_SOURCE_X = 14, FX_SOURCE_Y = 40, FX_SOURCE_W = 212, FX_SOURCE_H = 32,
    FX_PICK_X = 15, FX_PICK_Y = 85, FX_PICK_W = 42, FX_PICK_H = 21
};

static void fx_pcf_route(void)
{
    const fm_settings_t *s = fm_sounding();
    uint32_t source = s->pcf_source[fm_ui.track];
    rack_plate(FX_SOURCE_X, FX_SOURCE_Y, FX_SOURCE_W, FX_SOURCE_H, RACK_BLACK, RACK_BRIGHT);
    rack_label(19, 45, fm_ui.options ? "SOURCE   KNOB 4" : "SOURCE   LFO", FM_MUTED);
    rack_label(144, 45, "FILTERS   SELECT", FM_MUTED);
    cv_text_on(18, 52, &AF_S, fx_source_name(source), RACK_GREEN, RACK_BLACK);
    char pattern[6];
    if (source)
        fm_pattern_text(pattern, rack_pattern(source - 1u));
    else
        fm_draw_number(pattern, s->pcf_pattern + 1u);
    cv_text_on(89, 52, &AF_S, pattern, RACK_CREAM, RACK_BLACK);
    rack_label(122, 60, ">", RACK_CREAM);
    cv_text_on(144, 52, &AF_S, FM_NAMES[fm_ui.track], RACK_CREAM, RACK_BLACK);
}

static void fx_pcf_sources(void)
{
    static const char *const labels[] = {"PATTERN", "303 A", "303 B", "808", "909"};
    uint32_t source = fm_sounding()->pcf_source[fm_ui.track];
    for (uint32_t i = 0; i <= FM_TRACKS; i++) {
        int32_t x = FX_PICK_X + (int32_t)i * FX_PICK_W;
        uint16_t face = i == source ? RACK_BLUE : RACK_STEEL;
        rack_plate(x, FX_PICK_Y, FX_PICK_W - 2, FX_PICK_H, face, RACK_BRIGHT);
        rack_label(x + 5, FX_PICK_Y + 8, labels[i], i == source ? RACK_GREEN : RACK_CREAM);
    }
}

#ifdef __EMSCRIPTEN__
static int fm_click_pcf_source(int32_t x, int32_t y)
{
    if (x >= FX_SOURCE_X && x < FX_SOURCE_X + FX_SOURCE_W &&
        y >= FX_SOURCE_Y && y < FX_SOURCE_Y + FX_SOURCE_H) {
        fm_ui.options ^= 1u;
    } else if (fm_ui.options && x >= FX_PICK_X && x < FX_PICK_X + (FM_TRACKS + 1) * FX_PICK_W &&
               y >= FX_PICK_Y && y < FX_PICK_Y + FX_PICK_H) {
        fm_set_control(fm_control(3), (x - FX_PICK_X) / FX_PICK_W);
    } else {
        return 0;
    }
    fm_ui.dirty = 1;
    return 1;
}
#endif

static void fx_knob(int32_t x, int32_t y, int32_t radius, uint32_t index, const char *label)
{
    fm_knob_t knob = fm_control(index);
    uint32_t scale = (uint32_t)(knob.value - knob.lo) * 127u / (uint32_t)(knob.hi - knob.lo);
    fx_marks(x, y, radius);
    rack_dial(x, y, radius, scale, RGB(100, 111, 104), RACK_CREAM);
    fx_key(x + radius + 7, y - radius, index);
    cv_text_in(x - 46, y + radius + 9, 92, &AF_S, label, RACK_CREAM, RACK_STEEL);
    char text[6];
    fm_draw_number(text, knob.value);
    if (knob.param == &fm.settings.pcf_source[fm_ui.track])
        cv_text_in(x - 29, y + radius + 23, 58, &AF_S, fx_source_name((uint32_t)knob.value), RACK_CREAM, RACK_STEEL);
    else
        cv_text_in(x - 23, y + radius + 23, 46, &AF_M, text, RACK_CREAM, RACK_STEEL);
}

static void fx_meter(int32_t x, int32_t y, uint32_t amount, uint32_t warm)
{
    cv_rect(x - 2, y - 2, 14, 65, RACK_BLACK);
    for (uint32_t i = 0; i < 12; i++) {
        uint16_t c = warm ? RGB(235, 170, 77) : i < 8 ? RACK_GREEN : i < 11 ? RGB(240, 197, 90) : RACK_LED;
        cv_rect(x, y + 55 - (int32_t)i * 5, 10, 3,
                amount && (amount * 12u > i * 127u) ? c : RGB(57, 70, 56));
    }
}

static uint32_t fx_peak(uint32_t channel)
{
    return (uint32_t)fm_peak[channel] * 127u / 22000u;
}

static void fx_fader_value(int32_t x, int32_t y, const char *label, uint32_t value)
{
    char text[6];
    fm_draw_number(text, (int32_t)value);
    cv_text_in(x - 29, y, 58, &AF_S, label, RACK_CREAM, RACK_STEEL);
    cv_text_in(x - 21, y + 14, 42, &AF_M, text, RACK_CREAM, RACK_STEEL);
}

static void fx_render(uint32_t page, int32_t offset)
{
    const fm_channel_t *mix = &fm_sounding()->channel[fm_ui.track];
    if (page == FM_MIX) {
        uint32_t level = (uint32_t)fm_control(0).value;
        fx_fader(48, 61 - offset, 121, level);
        fx_key(72, 54 - offset, 0);
        fx_fader_value(48, 188 - offset, "LEVEL", level);
        fx_knob(119, 67 - offset, 15, 1, "PAN");
        fx_knob(119, 154 - offset, 15, 2, "DLY SEND");
        fx_knob(191, 154 - offset, 15, 3, "DRIVE");
        fx_lamp(177, 51 - offset, mix->pcf);
        rack_label(192, 53 - offset, "PCF", RACK_CREAM);
        fx_lamp(177, 72 - offset, fm_module_enabled(FM_COMP, fm_ui.track));
        rack_label(192, 74 - offset, "COMP", RACK_CREAM);
        fx_lamp(177, 93 - offset, fm_module_enabled(FM_DIST, fm_ui.track));
        rack_label(192, 95 - offset, "DIST", RACK_CREAM);
        fx_lamp(177, 110 - offset, fm_module_enabled(FM_DELAY, fm_ui.track));
        rack_label(192, 112 - offset, "DELAY", RACK_CREAM);
    } else if (page == FM_MASTER) {
        rack_label(65, 43 - offset, "L", RACK_CREAM);
        rack_label(168, 43 - offset, "R", RACK_CREAM);
        fx_meter(63, 51 - offset, fx_peak(0), 0);
        fx_meter(165, 51 - offset, fx_peak(1), 0);
        uint32_t master = (uint32_t)fm_limit(song.master_q12 / 32, 0, 127);
        fx_fader(120, 51 - offset, 59, master);
        cv_text_in(51, 115 - offset, 138, &AF_S, "MASTER POT", RACK_CREAM, RACK_STEEL);
        rack_plate(15, 135 - offset, 210, 3, RACK_BLACK, RACK_BRIGHT);
        for (uint32_t track = 0; track < FM_TRACKS; track++) {
            int32_t x = 39 + (int32_t)track * 54;
            uint32_t level = fm_sounding()->channel[track].level;
            fx_fader(x, 147 - offset, 34, level);
            fx_key(x + 19, 146 - offset, track);
            fx_fader_value(x, 186 - offset, FM_NAMES[track], level);
        }
    } else if (page == FM_PCF) {
        const fm_settings_t *s = fm_sounding();
        uint32_t source = s->pcf_source[fm_ui.track];
        if (!offset)
            fx_pcf_route();
        rack_label(23, 77 - offset, source ? "TRACK ENVELOPE" : "PATTERN ENVELOPE", FM_MUTED);
        rack_label(171, 77 - offset, s->pcf_mode ? "BAND PASS" : "LOW PASS", RACK_CREAM);
        uint32_t pulse = (fm.ticks ? fm.ticks - 1u : 0u) / s->pcf_rate % 8u;
        for (uint32_t step = 0; step < 8; step++) {
            int32_t x = 23 + (int32_t)step * 25;
            cv_rect(x, 91 - offset, 19, 13, RACK_BLACK);
            if (source) {
                int active = fm_pcf_env[fm_ui.track] > (int32_t)(step * 4096u);
                cv_rect(x + 2, 94 - offset, 15, 7, active ? RACK_GREEN : RGB(55, 72, 80));
            } else {
                int32_t height = (int32_t)fm_pcf_pattern_level(s->pcf_pattern, step) / 11 + 1;
                cv_rect(x + 2, 104 - offset - height, 15, height,
                        fm.playing && mix->pcf && pulse == step ? RACK_GREEN : RGB(83, 114, 137));
            }
        }
        for (uint32_t k = 0; k < 4; k++) {
            fm_knob_t knob = fm_control(k);
            int32_t x = 38 + (int32_t)k * 55;
            fx_fader(x, 127 - offset, 55, (uint32_t)knob.value);
            fx_key(x + 18, 116 - offset, k);
            fx_fader_value(x, 189 - offset, knob.label, (uint32_t)knob.value);
        }
    } else if (page == FM_DELAY) {
        const fm_settings_t *s = fm_sounding();
        fx_window(29, 46 - offset, s->delay_steps, 2);
        fx_key(73, 50 - offset, 0);
        cv_text_in(26, 78 - offset, 44, &AF_S, "STEPS", RACK_CREAM, RACK_STEEL);
        rack_switch(115, 49 - offset, 85, 18, RGB(79, 93, 106), RACK_GREEN, s->delay_triplet);
        rack_label(137, 56 - offset, s->delay_triplet ? "TRIPLET" : "STRAIGHT", RACK_CREAM);
        rack_label(154, 71 - offset, "LFO OPTIONS", FM_MUTED);
        char send[6];
        fm_draw_number(send, mix->send);
        rack_label(133, 81 - offset, "SEND", FM_MUTED);
        rack_label(154, 81 - offset, send, RACK_CREAM);
        fx_key(180, 79 - offset, 3);
        rack_label(133, 93 - offset, FM_NAMES[fm_ui.track], RACK_CREAM);
        fx_knob(65, 143 - offset, 24, 1, "PAN");
        fx_knob(173, 143 - offset, 24, 2, "F.BACK");
    } else if (page == FM_DIST) {
        rack_plate(67, 47 - offset, 106, 19, RACK_BLUE, RACK_BRIGHT);
        cv_text_in(67, 48 - offset, 106, &AF_S, fm_module_enabled(page, fm_ui.track) ? "DRIVE ON" : "DRIVE OFF", RACK_CREAM, RACK_BLUE);
        fx_knob(64, 140 - offset, 25, 0, "AMOUNT");
        fx_knob(174, 140 - offset, 25, 1, "SHAPE");
    } else {
        rack_label(85, 48 - offset, "GAIN REDUCTION", RACK_CREAM);
        for (uint32_t lamp = 0; lamp < 12; lamp++) {
            int32_t x = 33 + (int32_t)lamp * 15;
            uint16_t lit = lamp < 7 ? RACK_GREEN : lamp < 10 ? RGB(235, 196, 83) : RACK_LED;
            cv_rect(x, 63 - offset, 9, 8, RACK_BLACK);
            cv_rect(x + 1, 64 - offset, 7, 6, fm_reduction * 12u > lamp * 96u ? lit : RGB(52, 59, 50));
        }
        fx_knob(64, 140 - offset, 25, 0, "RATIO");
        fx_knob(174, 140 - offset, 25, 1, "THRES");
    }
}

static void fm_draw_effect(void)
{
    static const char *const tabs[] = {"MIX", "MSTR", "PCF", "DELAY", "DIST", "COMP"};
    uint32_t page = fm_ui.page, index = page - FM_MIX;
    uint32_t active = fm_module_enabled(page, fm_ui.track);
    uint16_t hue = page <= FM_MASTER ? RACK_OLIVE : RACK_BLUE;
    for (int32_t offset = 0; offset < 240; offset += 120) {
        cv_begin(240, 120, RACK_BLACK);
        rack_plate(5, 4 - offset, 230, 215, RACK_STEEL, RACK_BRIGHT);
        if (!offset) {
            rack_plate(8, 7, 224, 26, hue, rack_shade(hue, 4));
            rack_power(13, 13, 13, active);
            cv_text_on(31, 10, &AF_M, FM_PAGES[page], RACK_CREAM, hue);
            rack_label(185, 12, active ? "SCL ON" : "SCL OFF", RACK_CREAM);
            if (fm_step_fx_page()) {
                rack_label(128, 12, fm_ui.step_fx ? "STEP FX ON" : "LFO STEP FX", fm_ui.step_fx ? RACK_GREEN : RACK_CREAM);
                if (fm_ui.step_fx) {
                    char step[6];
                    fm_draw_number(step, fm_ui.cursor[fm_ui.track] + 1);
                    rack_label(128, 23, "ALGO STEP", RACK_CREAM);
                    rack_label(170, 23, step, RACK_GREEN);
                }
            }
            rack_label(185, 23, page == FM_MASTER || page == FM_COMP || page == FM_DELAY ?
                       "GLOBAL" : FM_NAMES[fm_ui.track], RACK_CREAM);
        }
        if (fm_ui.options) {
            if (!offset && page == FM_PCF) {
                fx_pcf_route();
                fx_pcf_sources();
            } else if (!offset) {
                cv_text_in(10, 60, 220, &AF_M, "OPTIONS", RACK_CREAM, RACK_STEEL);
                cv_text_in(10, 90, 220, &AF_S, "LFO BACK   ALGO MODULE", RACK_CREAM, RACK_STEEL);
            } else if (page == FM_PCF) {
                fx_knob(32, 33, 10, 0, "PATTERN");
                fx_knob(90, 33, 10, 1, "RATE");
                fx_knob(148, 33, 10, 2, fm_sounding()->pcf_mode ? "BP" : "LP");
                fx_knob(206, 33, 10, 3, "SOURCE");
            } else {
                fx_knob(120, 33, 12, 0, fm_sounding()->delay_triplet ? "TRIPLET" : "STRAIGHT");
            }
        } else {
            fx_render(page, offset);
        }
        if (offset) {
            if (fm_ui.step_fx)
                rack_label(12, 91, "PRESETS OR WHITE KEYS SELECT FX", RACK_CREAM);
            for (uint32_t i = 0; i < 6; i++) {
                int32_t x = 5 + (int32_t)i * 38;
                uint16_t face = i == index ? hue : RACK_STEEL;
                rack_plate(x, 104, 37, 14, face, RACK_BRIGHT);
                cv_text_in(x, 104, 37, &AF_S, tabs[i], RACK_CREAM, face);
                cv_pset(x + 4, 115, fm_module_enabled(FM_MIX + i, fm_ui.track) ? RACK_GREEN : RACK_BLACK);
            }
        }
        cv_blit(0, (uint32_t)offset);
    }
}

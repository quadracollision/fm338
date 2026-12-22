/* SPDX-License-Identifier: GPL-3.0-only */

static void fm_draw_transport(void)
{
    uint32_t step = fm.playing && fm.ticks ? (fm.ticks - 1u) % FM_STEPS : 0;
    uint32_t song = fm.mode == FM_SONG;
    uint16_t header = RACK_OLIVE;
    cv_begin(240, 120, RACK_BLACK);
    rack_plate(5, 4, 230, 114, RACK_STEEL, RACK_BRIGHT);
    rack_plate(8, 7, 224, 26, header, rack_shade(header, 4));
    fx_lamp(14, 15, fm.playing);
    cv_text_on(31, 10, &AF_M, "TRANSPORT", RACK_CREAM, header);
    cv_text_r(225, 12, &AF_S, song ? "SONG" : "PATTERN", RACK_CREAM, header);

    fx_window(21, 47, fm.settings.bpm, 3);
    fx_key(74, 51, 0);
    cv_text_in(21, 78, 49, &AF_S, "BPM", RACK_CREAM, RACK_STEEL);
    if (song) {
        fx_window(102, 47, 1u + (fm.playing ? fm.bar : fm.row), 2);
        cv_text_in(102, 78, 36, &AF_S, "BAR", RACK_CREAM, RACK_STEEL);
    } else {
        char pattern[3];
        fm_pattern_text(pattern, rack_pattern(fm_ui.track));
        rack_plate(102, 47, 36, 29, RGB(32, 19, 17), RACK_BLACK);
        cv_text_in(102, 52, 36, &AF_M, pattern, RACK_LED, RGB(32, 19, 17));
        cv_text_in(94, 78, 52, &AF_S, "PATTERN", RACK_CREAM, RACK_STEEL);
    }
    fx_window(178, 47, step + 1u, 2);
    cv_text_in(178, 78, 36, &AF_S, "STEP", RACK_CREAM, RACK_STEEL);

    for (uint32_t i = 0; i < FM_STEPS; i++) {
        int32_t x = 12 + (int32_t)i * 13 + (int32_t)(i / 4u) * 3;
        uint16_t cap = i % 4u ? RGB(75, 85, 81) : RGB(106, 112, 88);
        rack_switch(x, 103, 11, 9, cap, RACK_GREEN, fm.playing && i == step);
    }
    cv_blit(0, 0);

    cv_begin(240, 120, RACK_BLACK);
    rack_plate(5, 0, 230, 94, RACK_STEEL, RACK_BRIGHT);
    fx_knob(43, 36, 15, 1, "SWING");
    fx_knob(180, 36, 15, 3, song ? "SONG MODE" : "PATTERN MODE");
    cv_text_in(4, 101, 232, &AF_S, fm_ui.message ? fm_ui.message : "PLAY START/STOP   HOME RACK",
               FM_MUTED, RACK_BLACK);
    cv_blit(0, 120);
}

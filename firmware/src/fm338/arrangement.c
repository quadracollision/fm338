/* SPDX-License-Identifier: GPL-3.0-only */

static void fm_draw_arrangement(void)
{
    uint16_t face = RACK_STEEL;
    uint16_t moves[FM_ROWS] = {0};
    for (uint32_t i = 0; i < fm_automation.count; i++) {
        uint32_t bar = fm_automation.point[i].phase / FM_AUTO_BAR;
        moves[bar]++;
    }
    for (int32_t offset = 0; offset < 240; offset += 120) {
        cv_begin(240, 120, RACK_BLACK);
        rack_plate(5, 4 - offset, 230, 232, face, RACK_BRIGHT);
        if (!offset) {
            rack_plate(8, 7, 224, 22, RACK_OLIVE, rack_shade(RACK_OLIVE, 4));
            cv_text_on(13, 8, &AF_M, "PATTERN SEQUENCER", RACK_CREAM, RACK_OLIVE);
            const char *status = fm.auto_arm ? (fm.playing && fm.mode == FM_SONG ? "RECORDING" : "REC ARMED") :
                (fm.playing ? (fm.mode == FM_SONG ? "SONG PLAYING" : "PATTERN PLAYING") : "STOPPED");
            rack_switch(11, 33, 11, 10, RGB(70, 59, 54), RACK_LED, fm.auto_arm);
            rack_label(28, 35, status, RACK_CREAM);
            char count[6];
            fm_draw_number(count, fm_automation.count);
            cv_text_r(228, 28, &AF_S, count, RACK_CREAM, face);
            rack_label(177, 35, "MOVES", FM_MUTED);
            if (fm_ui.options) {
                fm_draw_number(count, fm.settings.bars);
                rack_label(105, 35, "K1 BARS", RACK_CREAM);
                rack_label(141, 35, count, RACK_GREEN);
            }
            rack_label(12, 48, "BAR", FM_MUTED);
            rack_label(207, 48, "AUTO", FM_MUTED);
            static const char *const short_name[] = {"303 A", "303 B", "808", "909"};
            for (uint32_t track = 0; track < FM_TRACKS; track++) {
                rack_label(45 + (int32_t)track * 40, 48, short_name[track], FM_TINT[track]);
            }
        }
        for (uint32_t bar = 0; bar < FM_ROWS; bar++) {
            int32_t y = 56 + (int32_t)bar * 9 - offset;
            if (y + 8 <= 0 || y >= 120)
                continue;
            uint32_t selected = bar == fm.row, enabled = bar < fm.settings.bars;
            uint32_t playing = bar == fm.bar && fm.playing && fm.mode == FM_SONG;
            uint16_t strip = selected ? rack_shade(RACK_OLIVE, -4) : enabled ? RGB(43, 51, 51) : RGB(34, 40, 41);
            cv_rect(9, y, 222, 8, strip);
            if (playing)
                cv_rect(9, y + 1, 2, 6, RACK_GREEN);
            char text[6];
            fm_draw_number(text, (int32_t)bar + 1);
            rack_label(bar < 9 ? 19 : 15, y + 1, text, enabled ? RACK_CREAM : FM_MUTED);
            for (uint32_t track = 0; track < FM_TRACKS; track++) {
                int32_t x = 36 + 40 * (int32_t)track;
                cv_rect(x, y + 1, 38, 6, selected ? RACK_BLACK : rack_shade(strip, -2));
                fm_pattern_text(text, fm.settings.arrangement[bar][track]);
                rack_label(x + 15, y + 1, text, enabled ? FM_TINT[track] : FM_MUTED);
            }
            if (moves[bar]) {
                cv_rect(205, y + 2, 3, 4, RACK_LED);
                fm_draw_number(text, moves[bar]);
                rack_label(213, y + 1, text, RACK_CREAM);
            }
        }
        if (offset) {
            cv_text_in(7, 84, 226, &AF_S, fm_ui.options ? "K1 SONG LENGTH   WHITE 1 CLEAR BAR" :
                       "K1-4 PATTERNS   ALGO BAR", RACK_CREAM, face);
            const char *hint = fm_ui.message ? fm_ui.message :
                fm_ui.options ? "LFO BACK   WHITE 1 CONFIRMS CLEAR" :
                fm.auto_arm ? "HOME TO PLAY PATTERNS LIVE" : "REC ARM   LFO OPTIONS   SAVE";
            cv_text_in(7, 102, 226, &AF_S, hint, RACK_CREAM, face);
        }
        cv_blit(0, (uint32_t)offset);
    }
}

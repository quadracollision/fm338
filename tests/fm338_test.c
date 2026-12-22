/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/src/fm338/engine.c"

static uint32_t drum_hash(uint32_t kit, uint32_t lane)
{
    uint32_t hash = 0;
    fm_reset();
    fm_trigger(fm_sounding(), kit, lane, 112, 0);
    for (uint32_t i = 0; i < 4000; i++)
        hash = (hash * 31u) ^ (uint32_t)fm_render_drums(fm_sounding(), kit);
    return hash;
}

static uint32_t model_hash(uint32_t lane, uint8_t control)
{
    fm_reset();
    if (lane == 0) fm.settings.kick909_attack = control;
    else fm.settings.snare909_snap = control;
    fm_trigger(fm_sounding(), 1, lane, 100, 0);
    uint32_t hash = 0;
    for (uint32_t i = 0; i < 1800; i++)
        hash = hash * 31u + (uint32_t)fm_render_drums(fm_sounding(), 1);
    return hash;
}

static uint32_t snare808_hash(uint8_t snappy)
{
    fm_reset();
    fm.settings.drums[0][1].tone = snappy;
    fm_trigger(fm_sounding(), 0, 1, 100, 0);
    uint32_t hash = 0;
    for (uint32_t i = 0; i < 1800; i++)
        hash = hash * 31u + (uint32_t)fm_render_drums(fm_sounding(), 0);
    return hash;
}

static uint32_t bass_hash(uint32_t square, uint32_t resonance)
{
    fm_reset();
    fm.settings.bass[0].wave = (uint8_t)square;
    fm.settings.bass[0].res = (uint8_t)resonance;
    fm_bass_step_t note = {40, FM_GATE | FM_ACCENT};
    fm_acid_note(fm_sounding(), 0, &note, 8000, 0);
    uint32_t hash = 0;
    for (uint32_t i = 0; i < 4000; i++)
        hash = hash * 31u + (uint32_t)fm_render_bass(fm_sounding(), 0);
    return hash;
}

static void test_phrase(void)
{
    fm_reset();
    for (uint32_t step = 0; step < FM_STEPS; step++) {
        fm.bank[0].bass[0][0][step] = (fm_bass_step_t){(uint8_t)(36 + step % 4u * 3u), FM_GATE};
        if (step % 4u == 0) fm.bank[0].drum808[0][step] = 1u;
        if (step % 4u == 2) fm.bank[0].drum909[0][step].hit = 2u;
    }
}

static void test_held_303(void)
{
    fm_reset();
    fm.bank[0].bass[FM_BASS_A][0][1] = (fm_bass_step_t){36, FM_GATE};
    fm_play_held_note(FM_BASS_A, 36, 65);
    fm_osc_t *osc = &fm_osc[FM_BASS_A];
    assert(osc->increment == fm_pitch(36) && !osc->accent_env);
    fm_render_bass(fm_sounding(), FM_BASS_A);
    int32_t previous_increment = osc->increment, previous_envelope = osc->envelope;
    fm_play_held_note(FM_BASS_A, 48, 120);
    assert(osc->increment == previous_increment && osc->target == fm_pitch(48));
    assert(osc->envelope == previous_envelope && osc->accent_env > 0);
    fm_transport(1);
    fm_tick();
    assert(osc->gate_frames == FM_HELD_GATE && osc->target == fm_pitch(48));
    fm_release_held_note(FM_BASS_A);
    assert(!osc->gate_frames);
    fm_tick();
    assert(osc->gate_frames && osc->gate_frames != FM_HELD_GATE && osc->target == fm_pitch(36));
}

static void test_long_song(void)
{
    fm_reset();
    fm.bars = FM_ROWS;
    int target = fm_auto_target(&fm.settings.bass[FM_BASS_A].cut);
    assert(target >= 0);
    for (uint32_t i = 0; i < FM_AUTO_MAX; i++)
        assert(fm_auto_record(i * FM_AUTO_RES, (uint32_t)target, (int32_t)(i % 128u)));
    assert(fm_automation.count == 4096 && fm_automation.point[4095].phase == fm_song_step_phase(255, 15));
    assert(fm_auto_points_valid(fm_automation.point, fm_automation.count, FM_AUTO_MAX, FM_ROWS));
    assert(!fm_auto_record(fm_song_step_phase(255, 15) + 1, (uint32_t)target, 99));
    assert(fm_auto_record(fm_song_step_phase(255, 15), (uint32_t)target, 99));
    fm.mode = FM_SONG;
    fm.row = 255;
    fm.arrangement[255][FM_BASS_A] = 9;
    fm_transport(1);
    for (uint32_t step = 0; step < FM_STEPS; step++)
        fm_tick();
    assert(fm.bar == 255 && fm_current_pattern(FM_BASS_A) == 9 && fm_live.bass[FM_BASS_A].cut == 99);
    fm_tick();
    assert(fm.bar == 0 && fm_current_pattern(FM_BASS_A) == 0 && fm_live.bass[FM_BASS_A].cut == 0);
    assert(fm_auto_clear_bar(255) == FM_STEPS && fm_automation.count == FM_AUTO_MAX - FM_STEPS);
}

static void test_delay_return(void)
{
    int32_t dry_peak = 0;
    for (uint32_t send = 0; send <= 127; send += 127) {
        fm_reset();
        fm.settings.feedback = 0;
        fm.settings.channel[FM_909].send = (uint8_t)send;
        fm_trigger(fm_sounding(), 1, 5, 100, 0);   /* Rim shot ends before the first repeat. */
        int32_t echo_peak = 0;
        for (uint32_t frame = 0; frame < 22528; frame += 128) {
            int32_t out[256];
            fm_render(out, 128, 4096);
            for (uint32_t i = 0; i < 256; i += 2) {
                int32_t level = out[i] < 0 ? -out[i] : out[i];
                if (frame < 12288 && level > dry_peak)
                    dry_peak = level;
                if (frame >= 15360 && level > echo_peak)
                    echo_peak = level;
            }
        }
        assert(dry_peak > 100);
        if (send)
            assert(echo_peak * 5 > dry_peak * 4 && echo_peak <= dry_peak);
        else
            assert(!echo_peak);
    }
}

static uint32_t pcf_hash(uint8_t freq, uint8_t q, uint8_t amount, uint8_t decay, uint8_t source)
{
    test_phrase();
    fm.settings.pcf_freq = freq;
    fm.settings.pcf_q = q;
    fm.settings.pcf_depth = amount;
    fm.settings.pcf_decay = decay;
    fm.settings.channel[0].pcf = 1;
    fm.settings.pcf_source[0] = source;
    for (uint32_t track = 1; track < FM_TRACKS; track++)
        fm.settings.channel_switch[track] &= ~FM_CH_ON;
    fm_transport(1);
    uint32_t hash = 0;
    int32_t sample[64];
    for (uint32_t block = 0; block < 400; block++) {
        fm_render(sample, 32, 4096);
        for (uint32_t i = 0; i < 64; i += 2)
            hash = hash * 31u + (uint32_t)sample[i];
    }
    return hash;
}

static uint32_t effect_hash(uint8_t switches, uint8_t channel)
{
    test_phrase();
    fm.settings.fx_switch = switches;
    fm.settings.channel_switch[0] = channel;
    fm.settings.channel[0].drive = 103;
    fm.settings.channel[0].send = 111;
    fm.settings.comp = 110;
    fm.settings.comp_threshold = 0;
    for (uint32_t track = 1; track < FM_TRACKS; track++)
        fm.settings.channel_switch[track] = 0;
    fm_transport(1);
    uint32_t hash = 0;
    int32_t sample[64];
    for (uint32_t block = 0; block < 720; block++) {
        fm_render(sample, 32, 4096);
        for (uint32_t i = 0; i < 64; i++)
            hash = hash * 31u + (uint32_t)sample[i];
    }
    return hash;
}

int main(void)
{
    test_held_303();
    test_long_song();
    test_delay_return();
    uint32_t hashes[27], n = 0;
    for (uint32_t kit = 0; kit < 2; kit++) {
        for (uint32_t lane = 0; lane < (kit ? FM_909_LANES : 16); lane++) {
            uint32_t hash = drum_hash(kit, lane);
            assert(hash);
            for (uint32_t k = 0; k < n; k++)
                assert(hash != hashes[k]);
            hashes[n++] = hash;
        }
    }

    assert(model_hash(0, 0) != model_hash(0, 127));
    assert(model_hash(1, 0) != model_hash(1, 127));
    assert(snare808_hash(0) != snare808_hash(127));
    assert(bass_hash(0, 89) != bass_hash(1, 89));
    assert(bass_hash(0, 0) != bass_hash(0, 127));
    assert(bass_hash(FM_WAVE_TRIANGLE, 89) != bass_hash(FM_WAVE_SINE, 89));
    assert(bass_hash(FM_WAVE_TRIANGLE, 89) != bass_hash(FM_WAVE_SAW, 89));

    fm_reset();
    fm.bank[0].bass[0][0][0] = (fm_bass_step_t){36, FM_GATE};
    fm.bank[0].bass[0][0][1] = (fm_bass_step_t){36, FM_GATE};
    uint32_t cutoff = offsetof(fm_settings_t, bass) + offsetof(fm_acid_t, cut);
    uint32_t tune = offsetof(fm_settings_t, bass) + offsetof(fm_acid_t, tune);
    assert(fm_lock_set(0, 0, cutoff, 100));
    assert(fm_lock_set(0, 0, tune, -4));
    assert(fm_lock_set(0, 0, cutoff, 101));
    assert(fm_locks[0].count == 2 && fm_lock_valid(&fm_locks[0]));
    fm.settings.bass[0].cut = 34;
    fm_transport(1);
    assert(fm_tick()->bass[0].cut == 101);
    assert(fm_osc[0].target == fm_pitch(32));
    assert(fm_tick()->bass[0].cut == 34);
    assert(fm_osc[0].target == fm_pitch(36));
    assert(fm_lock_copy(0, 0, FM_PATTERNS));
    assert(fm_lock_get(FM_PATTERNS, 0, cutoff)->value == 101);
    fm_lock_clear(0, FM_PATTERNS, 0, 1);
    assert(!fm_lock_get(FM_PATTERNS, 0, cutoff) && fm_lock_get(0, 0, cutoff));
    uint32_t pcf = pcf_hash(32, 28, 56, 76, 0);
    assert(pcf != pcf_hash(60, 28, 56, 76, 0));
    assert(pcf != pcf_hash(32, 60, 56, 76, 0));
    assert(pcf != pcf_hash(32, 28, 100, 76, 0));
    assert(pcf != pcf_hash(32, 28, 56, 105, 0));
    uint32_t pcf808 = pcf_hash(32, 28, 56, 76, FM_808 + 1);
    uint32_t pcf909 = pcf_hash(32, 28, 56, 76, FM_909 + 1);
    assert(pcf808 != pcf && pcf909 != pcf808);

    fm_reset();
    fm.settings.channel[0].pcf = fm.settings.channel[1].pcf = 1;
    fm.settings.pcf_source[0] = FM_808 + 1;
    fm.settings.pcf_source[1] = FM_909 + 1;
    fm.settings.channel_switch[FM_808] = 0;
    fm.bank[0].drum808[0][0] = 1u;
    fm.bank[0].drum808[0][1] = 1u << FM_808_ACC;
    fm.bank[0].drum909[0][0].hit = 0;
    fm.bank[0].drum909[0][1].hit = 1;
    fm_transport(1);
    fm_tick();
    fm_pcf_update(fm_sounding());
    assert(fm_pcf_env[0] == 127 * 256 && !fm_pcf_env[1]);
    fm_pcf_env[0] /= 2;
    fm_pcf_update(fm_sounding());
    assert(fm_pcf_env[0] == 127 * 128);
    fm_tick();
    fm_pcf_update(fm_sounding());
    assert(fm_pcf_env[0] == 127 * 128 && fm_pcf_env[1] == 127 * 256);

    fm_reset();
    assert(fm_pcf_filter(0, 20000, 1300, 16000, 0) != fm_pcf_filter(1, 20000, 1300, 16000, 1));
    assert(fm_pcf_pattern_level(0, 0) != fm_pcf_pattern_level(1, 0));
    assert(fm_distort(9000, 3, 0) != fm_distort(9000, 3, 127));

    uint32_t dry = effect_hash(FM_FX_MASTER, FM_CH_ON);
    assert(dry && dry != effect_hash(FM_FX_MASTER | FM_FX_DELAY, FM_CH_ON));
    assert(dry != effect_hash(FM_FX_MASTER | FM_FX_COMP, FM_CH_ON));
    assert(dry != effect_hash(FM_FX_MASTER, FM_CH_ON | FM_CH_DIST));
    assert(!effect_hash(0, FM_CH_ON));
    assert(!effect_hash(FM_FX_MASTER, FM_CH_DIST));

    fm_reset();
    fm.settings.fx_switch = FM_FX_MASTER;
    fm.settings.channel[0].pan = -64;
    fm.settings.channel[1].pan = 63;
    fm.bank[0].bass[0][0][0] = (fm_bass_step_t){36, FM_GATE};
    fm.bank[0].bass[1][0][0] = (fm_bass_step_t){43, FM_GATE};
    fm_transport(1);
    int32_t pair[128];
    fm_render(pair, 64, 4096);
    assert(fm_osc[0].target == fm_pitch(36) && fm_osc[1].target == fm_pitch(43));
    assert(fm_peak[0] > 0 && fm_peak[1] > 0);
    fm.settings.channel_switch[1] &= ~FM_CH_ON;
    fm_render(pair, 64, 4096);
    int32_t left_only = 0;
    for (uint32_t i = 0; i < 128; i += 2) {
        left_only |= pair[i];
        assert(pair[i + 1] == 0);
    }
    assert(left_only);
    fm.settings.channel_switch[1] |= FM_CH_ON;
    fm.settings.channel_switch[0] &= ~FM_CH_ON;
    fm_render(pair, 64, 4096);
    int32_t right_only = 0;
    for (uint32_t i = 0; i < 128; i += 2)
        right_only |= pair[i + 1];
    assert(right_only);

    fm_reset();
    fm.bank[0].drum808[0][0] = (1u << FM_808_ACC) | 1u;
    fm.bank[0].drum909[0][0] = (fm_909_step_t){3, 1, 2};
    fm_transport(1);
    fm_tick();
    assert(fm_hit[0][0].velocity == 115);
    assert(fm_hit[1][0].velocity == 120 && fm_hit[1][1].velocity == 72);
    assert(fm_hit[1][1].flam == 882);
    for (uint32_t i = 0; i < 882; i++)
        fm_render_drums(fm_sounding(), 1);
    assert(fm_hit[1][1].pos == fm_hit[1][1].increment);
    fm_trigger(fm_sounding(), 0, 9, 80, 0);
    fm_trigger(fm_sounding(), 0, 10, 80, 0);
    assert(!(fm_active[0] & (1u << 9)));

    fm_reset();
    fm_bass_step_t *phrase = fm.bank[0].bass[0][0];
    phrase[0] = (fm_bass_step_t){40, FM_GATE | FM_ACCENT};
    phrase[1].flags = FM_TIE;
    phrase[3] = (fm_bass_step_t){47, FM_GATE | FM_SLIDE};
    phrase[4] = (fm_bass_step_t){0, FM_GATE};
    fm_transport(1);
    fm_tick();
    assert(fm_osc[0].target == fm_pitch(40) && fm_osc[0].gate_frames == fm.frames_left);
    fm_osc[0].envelope = 2468;
    fm_tick();
    assert(fm_osc[0].target == fm_pitch(40) && fm_osc[0].gate_frames && fm_osc[0].envelope == 2468);
    fm_tick();
    assert(!fm_osc[0].gate_frames && !fm_bass_gate[0]);
    fm_tick();
    assert(fm_osc[0].target == fm_pitch(47) && fm_osc[0].envelope == 32767);
    fm_tick();
    assert(!fm_osc[0].gate_frames);

    fm_reset();
    fm_midi_message(0x90, 36, 110);
    assert(fm_osc[0].gate_frames && fm_osc[0].accent_env);
    fm_midi_message(0x80, 36, 0);
    assert(!fm_osc[0].gate_frames);
    fm_midi_message(0x93, 51, 100);
    assert(fm_active[1] == (1u << 10));

    fm_reset();
    fm.bank[0].length[FM_BASS_A][0] = 3;
    fm_transport(1);
    fm_tick();
    fm.queued[FM_BASS_A] = 1;
    fm_tick();
    fm_tick();
    assert(fm.play_step[FM_BASS_A] == 2 && fm.selected[FM_BASS_A] == 0);
    fm_tick();
    assert(fm.play_step[FM_BASS_A] == 0 && fm.selected[FM_BASS_A] == 1);
    assert(fm.play_step[FM_BASS_B] == 3);

    fm_reset();
    fm.mode = FM_SONG;
    fm.bars = 2;
    fm.arrangement[1][FM_BASS_A] = 9;
    fm_transport(1);
    for (uint32_t i = 0; i < 17; i++)
        fm_tick();
    assert(fm.bar == 1 && fm_current_pattern(FM_BASS_A) == 9 && fm.play_step[FM_BASS_A] == 0);
    for (uint32_t i = 0; i < 16; i++)
        fm_tick();
    assert(fm.bar == 0 && fm_current_pattern(FM_BASS_A) == 0);

    fm_reset();
    fm.mode = FM_SONG;
    fm.bars = 3;
    fm.arrangement[1][FM_BASS_B] = 4;
    fm_transport(1);
    fm_tick();
    fm_queue_song_pattern(FM_BASS_A, 1, 0);
    fm_queue_song_pattern(FM_BASS_A, 1, 1);
    assert(fm_current_pattern(FM_BASS_A) == 0 && fm.song_queue[FM_BASS_A] == 9);
    for (uint32_t i = 0; i < FM_STEPS; i++)
        fm_tick();
    assert(fm_current_pattern(FM_BASS_A) == 9 && fm_current_pattern(FM_BASS_B) == 4);
    assert(fm.arrangement[1][FM_BASS_A] == 0); // Unarmed audition leaves the song alone.
    fm_transport(0);
    fm.auto_arm = 1;
    fm_transport(1);
    fm_tick();
    fm_queue_song_pattern(FM_BASS_A, 9, 0);
    for (uint32_t i = 0; i < FM_STEPS * 2; i++)
        fm_tick();
    assert(fm.arrangement[1][FM_BASS_A] == 9 && fm.arrangement[2][FM_BASS_A] == 9);
    assert(fm.arrangement[1][FM_BASS_B] == 4 && fm.arrangement[2][FM_BASS_B] == 0);
    for (uint32_t i = 0; i < FM_STEPS; i++)
        fm_tick();
    assert(fm_current_pattern(FM_BASS_A) == 0 && fm.arrangement[0][FM_BASS_A] == 0);

    fm_reset();
    fm.mode = FM_SONG;
    fm.auto_arm = 1;
    fm.arrangement[1][FM_BASS_A] = 2;
    fm_transport(1);
    assert(fm_auto_recording() && fm_song_edit_pattern(1, FM_BASS_A) == 2);
    uint32_t song_step = fm_song_step_phase(0, 1);
    assert(fm_auto_record_note(song_step, FM_BASS_A, 43));
    assert(fm_auto_record(song_step, FM_AUTO_ACCENT, 1));
    assert(fm_auto_record(song_step, FM_AUTO_SLIDE, 1));
    assert(fm_auto_record(song_step, FM_AUTO_808, 1));
    assert(fm_auto_record(song_step, FM_AUTO_808 + FM_808_ACC, 1));
    assert(fm_auto_record(song_step, FM_AUTO_909, 7));
    assert(fm_auto_points_valid(fm_automation.point, fm_automation.count, FM_AUTO_MAX, FM_ROWS));
    fm_tick();
    assert(!fm_osc[FM_BASS_A].gate_frames);
    fm_tick();
    assert(fm_osc[FM_BASS_A].target == fm_pitch(43));
    assert(fm_osc[FM_BASS_A].accent_env && fm_bass_hold[FM_BASS_A]);
    assert(fm_hit[0][0].velocity == 115 && fm_hit[1][0].velocity == 120 && fm_hit[1][0].flam);
    fm_tick();
    assert(!fm_osc[FM_BASS_A].gate_frames);
    assert(!fm.bank[0].bass[0][0][1].flags && !fm.bank[0].drum808[0][1]);
    assert(fm_auto_clear_bar(0) == 7); // The same command clears note and knob tracks.

    fm_reset();
    fm.mode = FM_SONG;
    fm_transport(1);
    int cut = fm_auto_target(&fm.settings.bass[0].cut);
    int pan = fm_auto_target(&fm.settings.channel[0].pan);
    assert(cut >= 0 && pan >= 0 && fm_auto_target(&fm.arrangement[0][0]) < 0);
    assert(fm_auto_record(FM_AUTO_BAR + 4, (uint32_t)cut, 62));
    assert(fm_auto_record(8, (uint32_t)pan, -33));
    assert(fm_auto_record(8, (uint32_t)cut, 24));
    assert(fm_auto_record(8, (uint32_t)cut, 27));
    assert(fm_automation.count == 3 && fm_auto_points_valid(fm_automation.point, fm_automation.count, FM_AUTO_MAX, FM_ROWS));
    fm_auto_rewind();
    fm_auto_play(8);
    assert(fm_sounding()->bass[0].cut == 27 && fm_sounding()->channel[0].pan == -33);
    fm_auto_play(FM_AUTO_BAR + 4);
    assert(fm_sounding()->bass[0].cut == 62 && fm_sounding()->channel[0].pan == -33);
    fm_auto_play(0);
    assert(fm_sounding()->bass[0].cut == 47 && fm_sounding()->channel[0].pan == 0);
    assert(fm_auto_clear_bar(1) == 1 && fm_automation.count == 2);
    fm_automation.point[0].value = 255;
    assert(!fm_auto_points_valid(fm_automation.point, fm_automation.count, FM_AUTO_MAX, FM_ROWS));

    test_phrase();
    fm_transport(1);
    int32_t samples[64];
    int32_t peak = 0;
    for (uint32_t block = 0; block < 16000; block++) {
        if (block == 8000) {
            fm.settings.bass[0].cut = 127;
            fm.settings.bass[0].res = 127;
            fm.settings.comp = 127;
            fm.settings.fx_switch |= FM_FX_COMP;
            fm.settings.channel_switch[0] |= FM_CH_DIST;
            fm.settings.bass[1].wave = 0;
            fm.settings.delay_steps = 6;
            fm.settings.bpm = 40;
            fm.settings.feedback = 115;
            fm.settings.channel[0].drive = 127;
            fm.settings.channel[0].pcf = 1;
            fm.settings.pcf_freq = fm.settings.pcf_q = fm.settings.pcf_depth = fm.settings.pcf_decay = 127;
            fm.settings.pcf_mode = fm.settings.delay_triplet = 1;
            fm.settings.delay_pan = -64;
            fm.settings.comp_threshold = 0;
            fm.settings.dist_shape[0] = 127;
        }
        fm_render(samples, 32, 4096);
        for (uint32_t i = 0; i < 64; i++) {
            int32_t x = samples[i] < 0 ? -samples[i] : samples[i];
            if (x > peak)
                peak = x;
        }
    }
    assert(peak > 300 && peak <= 30000);
    printf("FM338: 27 distinct voices, 303 pitch/time/tie, accent/flam/choke, independent patterns, stacked automation, song wrap, and mix passed (peak %d)\n", peak);
}

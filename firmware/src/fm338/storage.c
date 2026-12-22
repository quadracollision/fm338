/* SPDX-License-Identifier: GPL-3.0-only */
#if FELUCCA_FLASH
#include "storage_layout.h"

typedef struct {
    uint16_t count, reserved;
    fm_auto_point_t point[FM_AUTO_LEGACY_MAX];
} fm338_legacy_automation_t;

typedef struct {
    uint32_t version, revision;
    fm_settings_t settings;
    fm_bank_t bank;
    fm338_legacy_automation_t automation;
} fm338_v5_t;

typedef struct {
    fm338_v5_t base;
    uint32_t project;
    fm_lock_bank_t locks;
} fm338_record_t;

/* The old record layout had 237 parameter bytes and one byte of padding,
 * followed by the aligned patterns. Keep this reader for existing saves. */
typedef struct {
    uint32_t version, revision;
    uint8_t settings[238];
    fm_bank_t bank;
    fm338_legacy_automation_t automation;
} fm338_legacy_t;

typedef struct {
    uint32_t version, revision;
    uint8_t settings[252];
    fm_bank_t bank;
    fm338_legacy_automation_t automation;
} fm338_v3_t;

typedef struct {
    uint32_t version, revision;
    uint8_t settings[251];
    uint8_t channel_switch[FM_TRACKS], fx_switch;
    fm_bank_t bank;
    fm338_legacy_automation_t automation;
} fm338_v4_t;

typedef struct {
    uint32_t version, revision;
    fm_settings_t settings;
    fm_bank_t bank;
    uint32_t project, song_crc, song_copy;
    fm_lock_bank_t locks;
} fm338_v8_t;

typedef struct {
    uint16_t bars, count;
    uint8_t arrangement[FM_ROWS][FM_TRACKS];
    fm_auto_point_t point[FM_AUTO_MAX];
} fm338_song_record_t;

enum {
    FM338_SONG_COPIES = 2,
    FM338_SONG_COPY_SIZE = (FM338_SONG_FLASH_HI - FM338_SONG_FLASH_LO) / FM338_SONG_COPIES,
    FM338_SONG_NO_COPY = FM338_SONG_COPIES,
    FM338_SONG_PAYLOAD = FM338_SONG_COPY_SIZE / ST_SECTOR * ST_PAYLOAD_MAX
};
_Static_assert(FM338_SONG_COPY_SIZE % ST_SECTOR == 0, "Extended song copies are sector-aligned");
_Static_assert(sizeof(fm338_song_record_t) <= FM338_SONG_PAYLOAD, "Extended song fits one copy");

_Static_assert(offsetof(fm_settings_t, pcf_source) == 251, "Legacy settings prefix through version 4");
_Static_assert(offsetof(fm338_v3_t, bank) == 260, "Version 3 pattern offset");
_Static_assert(offsetof(fm338_v4_t, bank) == 264, "Version 4 pattern offset");
_Static_assert(offsetof(fm338_v5_t, bank) == 268, "Version 5 pattern offset");
_Static_assert(sizeof(fm338_record_t) <= ST_PAYLOAD_MAX, "FM338 bank fits one flash record");
_Static_assert(sizeof(fm338_v8_t) <= ST_PAYLOAD_MAX, "FM338 extended bank fits one flash record");
_Static_assert(offsetof(fm_settings_t, pcf_freq) == 237, "Legacy settings prefix");
_Static_assert(offsetof(fm338_legacy_t, bank) == 248, "Legacy pattern offset");
static union {
    fm338_record_t current;
    fm338_legacy_t legacy;
    fm338_v3_t v3;
    fm338_v4_t v4;
    fm338_v8_t v8;
} fm338_wire FM_POOL;
static fm338_song_record_t fm338_song_wire FM_POOL;
static uint32_t fm338_revision, fm338_project;
static uint32_t fm338_song_copy = FM338_SONG_NO_COPY;

static int fm338_valid(const fm_settings_t *s, const fm_bank_t *bank)
{
    if (s->bpm < 40 || s->bpm > 240 || s->swing > 100 ||
        s->delay_steps < 1 || s->delay_steps > 6 || s->feedback > 115 || s->comp > 127 ||
        s->flam_ms < 5 || s->flam_ms > 45 || s->pcf_rate < 1 || s->pcf_rate > 8 ||
        s->pcf_depth > 127 || s->accent808 > 43 || s->legacy_bars < 1 || s->legacy_bars > FM_LEGACY_ROWS ||
        s->pcf_freq > 127 || s->pcf_q > 127 || s->pcf_decay > 127 || s->pcf_mode > 1 ||
        s->pcf_pattern > 31 || s->delay_pan < -64 || s->delay_pan > 63 || s->delay_triplet > 1 ||
        s->comp_threshold > 127 || s->kick909_attack > 127 || s->snare909_snap > 127 ||
        s->fx_switch & ~(FM_FX_MASTER | FM_FX_DELAY | FM_FX_COMP))
        return 0;
    for (uint32_t t = 0; t < FM_TRACKS; t++) {
        const fm_channel_t *c = &s->channel[t];
        if (c->level > 127 || c->send > 127 || c->drive > 127 || c->pcf > 1 || s->dist_shape[t] > 127 || c->pan < -64 || c->pan > 63 ||
            (s->channel_switch[t] & ~(FM_CH_ON | FM_CH_DIST)) || s->pcf_source[t] > FM_TRACKS)
            return 0;
        for (uint32_t r = 0; r < FM_LEGACY_ROWS; r++)
            if (s->legacy_arrangement[r][t] >= FM_BANKS * FM_PATTERNS)
                return 0;
        for (uint32_t p = 0; p < FM_PATTERNS; p++)
            if (!bank->length[t][p] || bank->length[t][p] > FM_STEPS)
                return 0;
    }
    for (uint32_t k = 0; k < 2; k++) {
        const fm_acid_t *a = &s->bass[k];
        if (a->cut > 127 || a->res > 127 || a->env > 127 || a->decay > 127 || a->accent > 127 ||
            a->wave >= FM_WAVE_COUNT || a->tune < -12 || a->tune > 12)
            return 0;
        for (uint32_t l = 0; l < 16; l++) {
            const fm_drum_param_t *d = &s->drums[k][l];
            if (d->level > 127 || d->decay > 127 || d->tone > 127 || d->tune < -12 || d->tune > 12)
                return 0;
        }
    }
    for (uint32_t p = 0; p < FM_PATTERNS; p++)
        for (uint32_t step = 0; step < FM_STEPS; step++) {
            const fm_909_step_t *d = &bank->drum909[p][step];
            if ((d->hit | d->strong | d->flam) >> FM_909_LANES)
                return 0;
        }
    return 1;
}

static uint32_t fm338_song_size(uint32_t count)
{
    return (uint32_t)offsetof(fm338_song_record_t, point) + count * sizeof(fm_auto_point_t);
}

#define FM338_SONG_OWNER 0x53383333u   /* "338S" */

static int fm338_song_sector_owned(uint32_t off)
{
    uint32_t marker[2];
    return !st_read(off, marker, sizeof marker) && marker[0] == FM338_SONG_OWNER && marker[1] == off;
}

static int fm338_song_sector_available(uint32_t off)
{
    if (fm338_song_sector_owned(off))
        return 1;
    for (uint32_t page = 0; page < ST_SECTOR; page += ST_PAYLOAD_OFF) {
        if (st_read(off + page, st_buf, ST_PAYLOAD_OFF))
            return 0;
        for (uint32_t i = 0; i < ST_PAYLOAD_OFF; i++)
            if (st_buf[i] != 0xFFu)
                return 0;
    }
    return 1;
}

static int fm338_song_read(uint32_t copy, uint32_t crc)
{
    if (copy >= FM338_SONG_COPIES)
        return -1;
    uint32_t off = FM338_SONG_FLASH_LO + copy * FM338_SONG_COPY_SIZE;
    fm338_song_record_t *song = &fm338_song_wire;
    if (!fm338_song_sector_owned(off) ||
        st_read(off + ST_PAYLOAD_OFF, song, offsetof(fm338_song_record_t, arrangement)) ||
        !song->bars || song->bars > FM_ROWS || song->count > FM_AUTO_MAX)
        return -1;
    uint8_t *dst = (uint8_t *)song;
    uint32_t size = fm338_song_size(song->count);
    for (uint32_t pos = 0; pos < size; pos += ST_PAYLOAD_MAX, off += ST_SECTOR) {
        uint32_t bytes = size - pos > ST_PAYLOAD_MAX ? ST_PAYLOAD_MAX : size - pos;
        if (!fm338_song_sector_owned(off) || st_read(off + ST_PAYLOAD_OFF, dst + pos, bytes))
            return -1;
    }
    if (st_crc32(song, size) != crc || !fm_auto_points_valid(song->point, song->count, FM_AUTO_MAX, FM_ROWS))
        return -1;
    for (uint32_t bar = 0; bar < FM_ROWS; bar++)
        for (uint32_t track = 0; track < FM_TRACKS; track++)
            if (song->arrangement[bar][track] >= FM_BANKS * FM_PATTERNS)
                return -1;
    return 0;
}

static int fm338_song_write(uint32_t copy, uint32_t *crc)
{
    uint32_t start = FM338_SONG_FLASH_LO + copy * FM338_SONG_COPY_SIZE;
    /* Check both halves on first use so a new song can also be saved again. */
    uint32_t first = fm338_song_copy == FM338_SONG_NO_COPY ? FM338_SONG_FLASH_LO : start;
    uint32_t end = fm338_song_copy == FM338_SONG_NO_COPY ? FM338_SONG_FLASH_HI : start + FM338_SONG_COPY_SIZE;
    for (uint32_t off = first; off < end; off += ST_SECTOR)
        if (!fm338_song_sector_available(off))
            return FM_SAVE_SONG_SPACE;
    fm338_song_record_t *song = &fm338_song_wire;
    song->bars = fm.bars;
    song->count = fm_automation.count;
    memcpy(song->arrangement, fm.arrangement, sizeof song->arrangement);
    memcpy(song->point, fm_automation.point, song->count * sizeof song->point[0]);
    uint32_t size = fm338_song_size(song->count);
    *crc = st_crc32(song, size);
    const uint8_t *src = (const uint8_t *)song;
    for (uint32_t pos = 0, off = start; pos < size; pos += ST_PAYLOAD_MAX, off += ST_SECTOR) {
        uint32_t marker[] = {FM338_SONG_OWNER, off};
        if (st_erase(off) || st_prog(off, marker, sizeof marker) || !fm338_song_sector_owned(off))
            return -1;
        uint32_t bytes = size - pos > ST_PAYLOAD_MAX ? ST_PAYLOAD_MAX : size - pos;
        for (uint32_t page = 0; page < bytes; page += ST_PAYLOAD_OFF) {
            uint32_t n = bytes - page > ST_PAYLOAD_OFF ? ST_PAYLOAD_OFF : bytes - page;
            if (st_prog(off + ST_PAYLOAD_OFF + page, src + pos + page, n))
                return -1;
        }
    }
    return fm338_song_read(copy, *crc);
}

static int fm338_song_needs_extension(void)
{
    if (fm.bars > FM_LEGACY_ROWS || fm_automation.count > FM_AUTO_LEGACY_MAX ||
        (fm_automation.count && fm_automation.point[fm_automation.count - 1u].phase >= FM_AUTO_BAR * FM_LEGACY_ROWS))
        return 1;
    for (uint32_t bar = FM_LEGACY_ROWS; bar < FM_ROWS; bar++)
        for (uint32_t track = 0; track < FM_TRACKS; track++)
            if (fm.arrangement[bar][track])
                return 1;
    return 0;
}

static int fm338_save(uint32_t bank)
{
    st_hdr_t old;
    if (!flash_ok || st_head(OBJ_PROJECT0 + bank, 0, &old) == 0 || st_head(OBJ_PROJECT0 + bank, 1, &old) == 0)
        return -1;
    uint32_t revision = fm338_revision + 1u, copy = FM338_SONG_NO_COPY;
    fm_settings_t settings = fm.settings;
    settings.legacy_bars = (uint8_t)fm_limit(fm.bars, 1, FM_LEGACY_ROWS);
    memcpy(settings.legacy_arrangement, fm.arrangement, sizeof settings.legacy_arrangement);
    int rc;
    if (fm338_song_needs_extension()) {
        copy = fm338_song_copy == 0 ? 1u : 0u;
        uint32_t crc;
        rc = fm338_song_write(copy, &crc);
        if (rc)
            return rc;
        /* The bank is the commit record. Until it is saved, the old bank
         * and its referenced song copy are still intact. */
        fm338_v8_t *wire = &fm338_wire.v8;
        wire->version = 8;
        wire->revision = revision;
        wire->settings = settings;
        wire->bank = fm.bank[bank];
        wire->project = fm338_project;
        wire->song_crc = crc;
        wire->song_copy = copy;
        wire->locks = fm_locks[bank];
        rc = st_save(OBJ_FM338_BANK0 + bank, wire, sizeof *wire);
    } else {
        fm338_record_t *wire = &fm338_wire.current;
        fm338_v5_t *record = &wire->base;
        record->version = 7;
        record->revision = revision;
        record->settings = settings;
        record->bank = fm.bank[bank];
        memset(&record->automation, 0, sizeof record->automation);
        record->automation.count = fm_automation.count;
        memcpy(record->automation.point, fm_automation.point, fm_automation.count * sizeof fm_automation.point[0]);
        wire->project = fm338_project;
        wire->locks = fm_locks[bank];
        rc = st_save(OBJ_FM338_BANK0 + bank, wire, sizeof *wire);
    }
    if (!rc) {
        fm338_revision = revision;
        fm338_song_copy = copy;
    }
    return rc;
}

static void fm338_boot(void)
{
    fm338_revision = fm338_project = 0;
    fm338_song_copy = FM338_SONG_NO_COPY;
    if (!flash_ok)
        return;
    uint32_t have_settings = 0;
    for (uint32_t bank = 0; bank < FM_BANKS; bank++) {
        int size = st_load(OBJ_FM338_BANK0 + bank, &fm338_wire, sizeof fm338_wire);
        const fm338_record_t *wire = &fm338_wire.current;
        const fm338_v5_t *base = &wire->base;
        uint32_t version = base->version, revision = base->revision, project = 0;
        fm_settings_t legacy_settings = {0};
        const fm_settings_t *settings;
        const fm_bank_t *patterns;
        const fm338_legacy_automation_t *moves = 0;
        const fm_lock_bank_t *locks = 0;
        const fm338_v8_t *extended = 0;
        if (version == 8 && size == (int)sizeof(fm338_v8_t)) {
            extended = &fm338_wire.v8;
            settings = &extended->settings;
            patterns = &extended->bank;
            project = extended->project;
            locks = &extended->locks;
        } else if (((version == 6 || version == 7) && size == (int)sizeof *wire) ||
            (version == 5 && size == (int)sizeof *base)) {
            settings = &base->settings;
            patterns = &base->bank;
            moves = &base->automation;
            if (version >= 6) {
                project = wire->project;
                locks = &wire->locks;
            }
        } else if (version == 4 && size == (int)sizeof(fm338_v4_t)) {
            const fm338_v4_t *old = &fm338_wire.v4;
            memcpy(&legacy_settings, old->settings, sizeof old->settings);
            memcpy(legacy_settings.channel_switch, old->channel_switch, sizeof old->channel_switch);
            legacy_settings.fx_switch = old->fx_switch;
            settings = &legacy_settings;
            patterns = &old->bank;
            moves = &old->automation;
        } else if (version == 3 && size == (int)sizeof(fm338_v3_t)) {
            memcpy(&legacy_settings, fm338_wire.v3.settings, offsetof(fm_settings_t, pcf_source));
            fm_switch_defaults(&legacy_settings, 1);
            settings = &legacy_settings;
            patterns = &fm338_wire.v3.bank;
            moves = &fm338_wire.v3.automation;
        } else if ((version == 1 && size == (int)offsetof(fm338_legacy_t, automation)) ||
                   (version == 2 && size == (int)sizeof(fm338_legacy_t))) {
            memcpy(&legacy_settings, fm338_wire.legacy.settings, offsetof(fm_settings_t, pcf_freq));
            fm_effect_defaults(&legacy_settings);
            fm_switch_defaults(&legacy_settings, 1);
            settings = &legacy_settings;
            patterns = &fm338_wire.legacy.bank;
            if (version == 2)
                moves = &fm338_wire.legacy.automation;
        } else {
            continue;
        }
        if (!fm338_valid(settings, patterns) || (moves &&
            !fm_auto_points_valid(moves->point, moves->count, FM_AUTO_LEGACY_MAX, FM_LEGACY_ROWS)) ||
            (locks && !fm_lock_valid(locks)) || (int32_t)(project - fm338_project) < 0)
            continue;
        if (project != fm338_project) {
            fm_reset_patterns();
            fm338_project = project;
            have_settings = 0;
        }
        fm.bank[bank] = *patterns;
        if (locks)
            fm_locks[bank] = *locks;
        if (!have_settings || (int32_t)(revision - fm338_revision) > 0) {
            /* Other banks stay usable after their old song copy has been
             * replaced. Only a matching copy can supply the global song. */
            if (extended && fm338_song_read(extended->song_copy, extended->song_crc))
                continue;
            fm.settings = *settings;
            if (extended) {
                fm.bars = fm338_song_wire.bars;
                memcpy(fm.arrangement, fm338_song_wire.arrangement, sizeof fm.arrangement);
                fm_automation.count = fm338_song_wire.count;
                memcpy(fm_automation.point, fm338_song_wire.point, fm_automation.count * sizeof fm_automation.point[0]);
                fm338_song_copy = extended->song_copy;
            } else {
                fm.bars = settings->legacy_bars;
                memset(fm.arrangement, 0, sizeof fm.arrangement);
                memcpy(fm.arrangement, settings->legacy_arrangement, sizeof settings->legacy_arrangement);
                fm_automation.count = moves ? moves->count : 0;
                if (moves)
                    memcpy(fm_automation.point, moves->point, moves->count * sizeof moves->point[0]);
                fm338_song_copy = FM338_SONG_NO_COPY;
            }
            fm338_revision = revision;
            have_settings = 1;
        }
    }
}
/* Committing one blank bank advances the project. Other banks from older
 * projects are ignored, including after the marker bank gets saved again. */
static int fm338_save_new_project(void)
{
    fm338_project = fm338_revision + 1u;
    for (uint32_t bank = 0; bank < FM_BANKS; bank++)
        if (fm338_save(bank) == 0)
            return 0;
    return -1;
}

#else
static int fm338_save(uint32_t bank) { (void)bank; return -1; }
static void fm338_boot(void) {}
static int fm338_save_new_project(void) { return -1; }
#endif

/* SPDX-License-Identifier: GPL-3.0-only */
#if FELUCCA_FLASH
typedef struct {
    uint32_t version, revision;
    fm_settings_t settings;
    fm_bank_t bank;
    fm_automation_t automation;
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
    fm_automation_t automation;
} fm338_legacy_t;

typedef struct {
    uint32_t version, revision;
    uint8_t settings[252];
    fm_bank_t bank;
    fm_automation_t automation;
} fm338_v3_t;

typedef struct {
    uint32_t version, revision;
    uint8_t settings[251];
    uint8_t channel_switch[FM_TRACKS], fx_switch;
    fm_bank_t bank;
    fm_automation_t automation;
} fm338_v4_t;

_Static_assert(offsetof(fm_settings_t, pcf_source) == 251, "Legacy settings prefix through version 4");
_Static_assert(offsetof(fm338_v3_t, bank) == 260, "Version 3 pattern offset");
_Static_assert(offsetof(fm338_v4_t, bank) == 264, "Version 4 pattern offset");
_Static_assert(offsetof(fm338_v5_t, bank) == 268, "Version 5 pattern offset");
_Static_assert(sizeof(fm338_record_t) <= ST_PAYLOAD_MAX, "FM338 bank fits one flash record");
_Static_assert(offsetof(fm_settings_t, pcf_freq) == 237, "Legacy settings prefix");
_Static_assert(offsetof(fm338_legacy_t, bank) == 248, "Legacy pattern offset");
static union {
    fm338_record_t current;
    fm338_legacy_t legacy;
    fm338_v3_t v3;
    fm338_v4_t v4;
} fm338_wire FM_POOL;
static uint32_t fm338_revision, fm338_project;

static int fm338_valid(const fm_settings_t *s, const fm_bank_t *bank)
{
    if (s->bpm < 40 || s->bpm > 240 || s->swing > 100 ||
        s->delay_steps < 1 || s->delay_steps > 6 || s->feedback > 115 || s->comp > 127 ||
        s->flam_ms < 5 || s->flam_ms > 45 || s->pcf_rate < 1 || s->pcf_rate > 8 ||
        s->pcf_depth > 127 || s->accent808 > 43 || s->bars < 1 || s->bars > FM_ROWS ||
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
        for (uint32_t r = 0; r < FM_ROWS; r++)
            if (s->arrangement[r][t] >= FM_BANKS * FM_PATTERNS)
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

static int fm338_save(uint32_t bank)
{
    st_hdr_t old;
    if (!flash_ok || st_head(OBJ_PROJECT0 + bank, 0, &old) == 0 || st_head(OBJ_PROJECT0 + bank, 1, &old) == 0)
        return -1;
    fm338_record_t *wire = &fm338_wire.current;
    fm338_v5_t *record = &wire->base;
    record->version = 7;
    record->revision = fm338_revision + 1u;
    record->settings = fm.settings;
    record->bank = fm.bank[bank];
    record->automation = fm_automation;
    wire->project = fm338_project;
    wire->locks = fm_locks[bank];
    int rc = st_save(OBJ_FM338_BANK0 + bank, wire, sizeof *wire);
    if (!rc)
        fm338_revision = record->revision;
    return rc;
}

static void fm338_boot(void)
{
    fm338_revision = fm338_project = 0;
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
        const fm_automation_t *moves = 0;
        const fm_lock_bank_t *locks = 0;
        if (((version == 6 || version == 7) && size == (int)sizeof *wire) ||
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
        if (!fm338_valid(settings, patterns) || (moves && !fm_auto_valid(moves)) ||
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
            fm.settings = *settings;
            if (moves)
                fm_automation = *moves;
            else
                fm_automation.count = 0;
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

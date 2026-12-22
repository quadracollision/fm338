/* SPDX-License-Identifier: GPL-3.0-only */
/* The parameter byte also identifies its track. Keep one sorted list per bank. */
enum { FM_LOCK_MAX = 67 };
typedef struct { uint8_t position, target, value; } fm_lock_t;
typedef struct { uint8_t count; fm_lock_t points[FM_LOCK_MAX]; } fm_lock_bank_t;
static fm_lock_bank_t fm_locks[FM_BANKS] FM_POOL;
static fm_settings_t fm_step_sound;

static int32_t fm_lock_track(uint32_t target)
{
    if (target >= offsetof(fm_settings_t, bass) && target < offsetof(fm_settings_t, channel))
        return (int32_t)((target - offsetof(fm_settings_t, bass)) / sizeof(fm_acid_t));
    if (target >= offsetof(fm_settings_t, channel) && target < offsetof(fm_settings_t, drums)) {
        uint32_t offset = target - offsetof(fm_settings_t, channel);
        if (offset % sizeof(fm_channel_t) != offsetof(fm_channel_t, pcf))
            return (int32_t)(offset / sizeof(fm_channel_t));
    }
    if (target >= offsetof(fm_settings_t, drums) && target < offsetof(fm_settings_t, pcf_freq))
        return (int32_t)((target - offsetof(fm_settings_t, drums)) / sizeof fm.settings.drums[0]) + FM_808;
    if (target >= offsetof(fm_settings_t, dist_shape) &&
        target < offsetof(fm_settings_t, dist_shape) + FM_TRACKS)
        return (int32_t)(target - offsetof(fm_settings_t, dist_shape));
    if (target == offsetof(fm_settings_t, accent808))
        return FM_808;
    if (target == offsetof(fm_settings_t, kick909_attack) || target == offsetof(fm_settings_t, snare909_snap))
        return FM_909;
    return -1;
}

static uint32_t fm_lock_position(uint32_t pattern, uint32_t step)
{
    return (pattern % FM_PATTERNS) * FM_STEPS + step;
}

static uint32_t fm_lock_key(uint32_t pos, uint32_t target)
{
    return pos * 256u + target;
}

static uint32_t fm_lock_find(const fm_lock_bank_t *bank, uint32_t pos, uint32_t target)
{
    uint32_t lo = 0, hi = bank->count, key = fm_lock_key(pos, target);
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2u;
        if (fm_lock_key(bank->points[mid].position, bank->points[mid].target) < key)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo;
}

static const fm_lock_t *fm_lock_get(uint32_t pattern, uint32_t step, uint32_t target)
{
    const fm_lock_bank_t *bank = &fm_locks[pattern / FM_PATTERNS];
    uint32_t pos = fm_lock_position(pattern, step), index = fm_lock_find(bank, pos, target);
    const fm_lock_t *lock = &bank->points[index];
    return index < bank->count && lock->position == pos && lock->target == target ? lock : 0;
}

static int fm_lock_set(uint32_t pattern, uint32_t step, uint32_t target, int32_t value)
{
    fm_lock_bank_t *bank = &fm_locks[pattern / FM_PATTERNS];
    uint32_t pos = fm_lock_position(pattern, step), index = fm_lock_find(bank, pos, target);
    if (!fm_lock_get(pattern, step, target)) {
        if (bank->count == FM_LOCK_MAX) return 0;
        for (uint32_t i = bank->count++; i > index; i--)
            bank->points[i] = bank->points[i - 1u];
    }
    bank->points[index] = (fm_lock_t){(uint8_t)pos, (uint8_t)target, (uint8_t)value};
    return 1;
}

static void fm_lock_clear(uint32_t track, uint32_t pattern, uint32_t first, uint32_t count)
{
    fm_lock_bank_t *bank = &fm_locks[pattern / FM_PATTERNS];
    uint32_t pos = fm_lock_position(pattern, first), kept = 0;
    for (uint32_t i = 0; i < bank->count; i++) {
        fm_lock_t lock = bank->points[i];
        if (lock.position < pos || lock.position >= pos + count || fm_lock_track(lock.target) != (int32_t)track)
            bank->points[kept++] = lock;
    }
    bank->count = (uint8_t)kept;
}

static int fm_lock_copy(uint32_t track, uint32_t source, uint32_t dest)
{
    if (source == dest) return 1;
    const fm_lock_bank_t *from = &fm_locks[source / FM_PATTERNS];
    fm_lock_bank_t *to = &fm_locks[dest / FM_PATTERNS];
    fm_lock_t copied[FM_LOCK_MAX];
    uint32_t count = 0, removed = 0;
    for (uint32_t i = 0; i < from->count; i++)
        if (from->points[i].position / FM_STEPS == source % FM_PATTERNS &&
            fm_lock_track(from->points[i].target) == (int32_t)track)
            copied[count++] = from->points[i];
    for (uint32_t i = 0; i < to->count; i++)
        if (to->points[i].position / FM_STEPS == dest % FM_PATTERNS &&
            fm_lock_track(to->points[i].target) == (int32_t)track)
            removed++;
    if ((uint32_t)to->count - removed + count > FM_LOCK_MAX) return 0;
    fm_lock_clear(track, dest, 0, FM_STEPS);
    for (uint32_t i = 0; i < count; i++)
        fm_lock_set(dest, copied[i].position % FM_STEPS, copied[i].target, fm_auto_value(copied[i].value));
    return 1;
}

static int fm_lock_valid(const fm_lock_bank_t *bank)
{
    if (bank->count > FM_LOCK_MAX) return 0;
    for (uint32_t i = 0; i < bank->count; i++) {
        const fm_lock_t *lock = &bank->points[i];
        int32_t lo, hi, value = fm_auto_value(lock->value);
        if (lock->position >= FM_PATTERNS * FM_STEPS || fm_lock_track(lock->target) < 0 ||
            !fm_auto_range(lock->target, &lo, &hi) || value < lo || value > hi ||
            (i && fm_lock_key(lock[-1].position, lock[-1].target) >= fm_lock_key(lock->position, lock->target)))
            return 0;
    }
    return 1;
}

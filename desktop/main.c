/* SPDX-License-Identifier: GPL-3.0-only */
#include <SDL.h>
#include <errno.h>
#include <sys/file.h>
#include <fcntl.h>

/* The host core supplies firmware versions of these routines. */
#undef memset
#undef memcpy
#include "../web/emu/felucca_web.c"

enum { WIDTH = 800, HEIGHT = 628, LCD_SIZE = 240, NOTES = 27,
       MASTER = NE, AUDIO_FRAMES = 256, KEY_WIDTH = 48, KEY_Y = 514 };

static const SDL_Rect lcd = {16, 16, LCD_SIZE * 2, LCD_SIZE * 2};
enum {
    MAP_NOTE = NB, MAP_HOME = MAP_NOTE + NOTES, MAP_PLAY, MAP_SELECT_UP, MAP_SELECT_DOWN,
    MAP_ALGO_UP, MAP_ALGO_DOWN, MAP_TURN_UP, MAP_TURN_DOWN, MAP_FOCUS, MAP_COUNT
};

static const SDL_Scancode default_keys[MAP_COUNT] = {
    SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3, SDL_SCANCODE_4,
    SDL_SCANCODE_5, SDL_SCANCODE_6, SDL_SCANCODE_7, SDL_SCANCODE_8,
    SDL_SCANCODE_9, SDL_SCANCODE_0, SDL_SCANCODE_MINUS, SDL_SCANCODE_EQUALS,
    SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET,
    [MAP_NOTE] = SDL_SCANCODE_Z, SDL_SCANCODE_S, SDL_SCANCODE_X, SDL_SCANCODE_D, SDL_SCANCODE_C,
    SDL_SCANCODE_F, SDL_SCANCODE_V, SDL_SCANCODE_B, SDL_SCANCODE_H, SDL_SCANCODE_N,
    SDL_SCANCODE_J, SDL_SCANCODE_M, SDL_SCANCODE_COMMA, SDL_SCANCODE_L,
    SDL_SCANCODE_PERIOD, SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_SLASH, SDL_SCANCODE_APOSTROPHE,
    SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_E, SDL_SCANCODE_R, SDL_SCANCODE_T,
    SDL_SCANCODE_Y, SDL_SCANCODE_U, SDL_SCANCODE_I, SDL_SCANCODE_O,
    [MAP_HOME] = SDL_SCANCODE_HOME, SDL_SCANCODE_SPACE, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN,
    SDL_SCANCODE_RIGHT, SDL_SCANCODE_LEFT, SDL_SCANCODE_PAGEUP, SDL_SCANCODE_PAGEDOWN, SDL_SCANCODE_TAB,
};

static const char *const shortcut_names[] = {
    "HOME (extra)", "PLAY (extra)", "SELECT +", "SELECT -", "ALGORITHM +",
    "ALGORITHM -", "TURN KNOB +", "TURN KNOB -", "FOCUS KNOB",
};

static const SDL_Rect keymap_button = {514, 460, 268, 28};
static const SDL_Rect keymap_reset = {190, 403, 132, 34};

typedef struct {
    SDL_Renderer *renderer;
    SDL_Texture *screen, *label;
    SDL_AudioDeviceID audio;
    SDL_Rect keys[NOTES];
    SDL_Scancode bindings[MAP_COUNT];
    int keymap_open, keymap_target, reset_pending;
    const char *keymap_path, *keymap_status;
    uint32_t keyboard_buttons, shortcuts, keyboard_notes, mouse_buttons, mouse_notes;
    uint32_t screen_draws, flash_writes;
    int mouse_x, mouse_y, dragging, drag_y, focused;
    int piano_drag, home_held, quit, save_failed;
    const char *project;
} Desktop;

static SDL_Rect knob_rect(int role)
{
    return (SDL_Rect){514 + (role % 4) * 68, 74 + (role / 4) * 83, 64, 76};
}

static SDL_Rect button_rect(int button)
{
    if (button >= B_OCTDN)
        return (SDL_Rect){514 + (button - B_OCTDN) * 138, 407, 132, 42};
    return (SDL_Rect){514 + (button % 4) * 68, 249 + (button / 4) * 52, 64, 44};
}

static int inside(SDL_Rect rect, int x, int y)
{
    return SDL_PointInRect(&(SDL_Point){x, y}, &rect);
}

static void piano_layout(Desktop *desktop)
{
    for (int k = 0, white = 0; k < NOTES; ++k) {
        int x = lcd.x + white * KEY_WIDTH;
        if (key_black(k))
            desktop->keys[k] = (SDL_Rect){x - 14, KEY_Y, 28, 64};
        else {
            desktop->keys[k] = (SDL_Rect){x, KEY_Y, KEY_WIDTH - 1, 98};
            ++white;
        }
    }
}

static uint32_t piano_hit(const Desktop *desktop, int x, int y)
{
    for (int black = 1; black >= 0; --black)
        for (int k = 0; k < NOTES; ++k)
            if (key_black(k) == black && inside(desktop->keys[k], x, y))
                return 1u << k;
    return 0;
}

static int knob_hit(int x, int y)
{
    for (int role = 0; role <= MASTER; ++role)
        if (inside(knob_rect(role), x, y))
            return role;
    return -1;
}

static void sync_input(const Desktop *desktop)
{
    web_buttons(desktop->keyboard_buttons | desktop->shortcuts | desktop->mouse_buttons |
                (desktop->home_held ? 1u << B_HOME : 0u));
    web_keys(desktop->keyboard_notes | desktop->mouse_notes);
}

static void turn_knob(int role, int steps)
{
    if (role == MASTER) {
        int volume = (int)web_master_adc + steps * 18;
        web_master((uint32_t)(volume < 0 ? 0 : volume));
    } else {
        web_enc((uint32_t)role, steps);
    }
}

static int binding_for(const SDL_Scancode *bindings, SDL_Scancode key)
{
    if (key != SDL_SCANCODE_UNKNOWN)
        for (int action = 0; action < MAP_COUNT; ++action)
            if (bindings[action] == key)
                return action;
    return -1;
}

static int reserved_key(SDL_Scancode key)
{
    return key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_BACKSPACE;
}

static void release_inputs(Desktop *desktop)
{
    desktop->keyboard_buttons = desktop->keyboard_notes = desktop->shortcuts = 0;
    desktop->mouse_buttons = desktop->mouse_notes = 0;
    desktop->home_held = desktop->piano_drag = 0;
    desktop->dragging = -1;
    sync_input(desktop);
}

static void toggle_keymap(Desktop *desktop)
{
    release_inputs(desktop);
    desktop->keymap_open = !desktop->keymap_open;
    desktop->keymap_target = -1;
    desktop->reset_pending = 0;
    desktop->keymap_status = NULL;
}

static void update_keymap(Desktop *desktop, const SDL_Scancode *bindings);

static void capture_binding(Desktop *desktop, SDL_Scancode key)
{
    int target = desktop->keymap_target;
    if (target < 0 || key == SDL_SCANCODE_UNKNOWN)
        return;
    if (key == SDL_SCANCODE_BACKSPACE)
        key = SDL_SCANCODE_UNKNOWN;
    SDL_Scancode updated[MAP_COUNT];
    memcpy(updated, desktop->bindings, sizeof updated);
    int previous = binding_for(updated, key);
    if (previous >= 0)
        updated[previous] = updated[target];
    updated[target] = key;
    update_keymap(desktop, updated);
}

static void keyboard(Desktop *desktop, const SDL_KeyboardEvent *event)
{
    SDL_Scancode key = event->keysym.scancode;
    int pressed = event->type == SDL_KEYDOWN;
    if (key == SDL_SCANCODE_ESCAPE) {
        if (pressed && !event->repeat) {
            if (desktop->keymap_target >= 0) {
                desktop->keymap_target = -1;
                desktop->keymap_status = NULL;
            } else {
                toggle_keymap(desktop);
            }
        }
        return;
    }
    if (desktop->keymap_open) {
        if (pressed && !event->repeat)
            capture_binding(desktop, key);
        return;
    }

    int action = binding_for(desktop->bindings, key);
    if (action >= MAP_SELECT_UP) {
        if (!pressed)
            return;
        switch (action) {
        case MAP_SELECT_UP: turn_knob(EN_SELECT, 1); break;
        case MAP_SELECT_DOWN: turn_knob(EN_SELECT, -1); break;
        case MAP_ALGO_UP: turn_knob(EN_ALGO, 1); break;
        case MAP_ALGO_DOWN: turn_knob(EN_ALGO, -1); break;
        case MAP_TURN_UP: turn_knob(desktop->focused, 1); break;
        case MAP_TURN_DOWN: turn_knob(desktop->focused, -1); break;
        case MAP_FOCUS:
            if (!event->repeat)
                desktop->focused = (desktop->focused +
                    (event->keysym.mod & KMOD_SHIFT ? MASTER : 1)) % (MASTER + 1);
            break;
        }
    } else if (action >= 0 && !event->repeat) {
        uint32_t *held, bit;
        if (action >= MAP_HOME) {
            held = &desktop->shortcuts;
            bit = 1u << (action == MAP_HOME ? B_HOME : B_PLAY);
        } else if (action >= MAP_NOTE) {
            held = &desktop->keyboard_notes;
            bit = 1u << (action - MAP_NOTE);
        } else {
            held = &desktop->keyboard_buttons;
            bit = 1u << action;
        }
        *held = pressed ? *held | bit : *held & ~bit;
        sync_input(desktop);
    }
}

static SDL_Rect shortcut_rect(int action)
{
    int index = action - MAP_HOME;
    return (SDL_Rect){42 + (index % 3) * 150, 160 + (index / 3) * 65, 132, 50};
}

static void select_binding(Desktop *desktop, int action)
{
    desktop->keymap_target = action;
    desktop->keymap_status = NULL;
    desktop->reset_pending = 0;
}

static void keymap_click(Desktop *desktop, int x, int y)
{
    if (inside(keymap_reset, x, y)) {
        desktop->keymap_target = -1;
        if (desktop->reset_pending) {
            desktop->reset_pending = 0;
            update_keymap(desktop, default_keys);
        } else {
            desktop->reset_pending = 1;
            desktop->keymap_status = "Click again to restore the default keys";
        }
        return;
    }
    for (int action = MAP_HOME; action < MAP_COUNT; ++action) {
        if (inside(shortcut_rect(action), x, y)) {
            select_binding(desktop, action);
            return;
        }
    }
    for (int b = 0; b < NB; ++b) {
        if (inside(button_rect(b), x, y)) {
            select_binding(desktop, b);
            return;
        }
    }
    uint32_t hit = piano_hit(desktop, x, y);
    for (int k = 0; hit && k < NOTES; ++k)
        if (hit & (1u << k))
            select_binding(desktop, MAP_NOTE + k);
}

static void mouse_press(Desktop *desktop, const SDL_MouseButtonEvent *event)
{
    int x = event->x, y = event->y;
    desktop->mouse_x = x;
    desktop->mouse_y = y;
    if (event->button == SDL_BUTTON_LEFT && inside(keymap_button, x, y)) {
        toggle_keymap(desktop);
        return;
    }
    if (desktop->keymap_open) {
        if (event->button == SDL_BUTTON_LEFT)
            keymap_click(desktop, x, y);
        return;
    }
    if (event->button == SDL_BUTTON_RIGHT && inside(button_rect(B_HOME), x, y)) {
        desktop->home_held = !desktop->home_held;
        sync_input(desktop);
        return;
    }
    if (event->button != SDL_BUTTON_LEFT)
        return;
    if (inside(lcd, x, y)) {
        if (web_boot_ms == 0)
            web_switch((x - lcd.x) / 2, (y - lcd.y) / 2);
        return;
    }
    for (int b = 0; b < NB; ++b) {
        if (inside(button_rect(b), x, y)) {
            desktop->mouse_buttons = 1u << b;
            sync_input(desktop);
            return;
        }
    }
    int role = knob_hit(x, y);
    if (role >= 0) {
        desktop->dragging = desktop->focused = role;
        desktop->drag_y = y;
        return;
    }
    desktop->mouse_notes = piano_hit(desktop, x, y);
    desktop->piano_drag = desktop->mouse_notes != 0;
    sync_input(desktop);
}

static void handle_event(Desktop *desktop, const SDL_Event *event)
{
    switch (event->type) {
    case SDL_QUIT:
        desktop->quit = 1;
        break;
    case SDL_WINDOWEVENT:
        if (event->window.event == SDL_WINDOWEVENT_FOCUS_LOST)
            release_inputs(desktop);
        break;
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        keyboard(desktop, &event->key);
        break;
    case SDL_MOUSEBUTTONDOWN:
        mouse_press(desktop, &event->button);
        break;
    case SDL_MOUSEBUTTONUP:
        if (event->button.button == SDL_BUTTON_LEFT) {
            desktop->dragging = -1;
            desktop->piano_drag = 0;
            desktop->mouse_buttons = desktop->mouse_notes = 0;
            sync_input(desktop);
        }
        break;
    case SDL_MOUSEMOTION:
        desktop->mouse_x = event->motion.x;
        desktop->mouse_y = event->motion.y;
        if (desktop->dragging >= 0) {
            int steps = (desktop->drag_y - desktop->mouse_y) / 5;
            if (steps) {
                desktop->drag_y -= steps * 5;
                turn_knob(desktop->dragging, steps);
            }
        }
        if (desktop->piano_drag) {
            desktop->mouse_notes = piano_hit(desktop, desktop->mouse_x, desktop->mouse_y);
            sync_input(desktop);
        }
        break;
    case SDL_MOUSEWHEEL: {
        if (desktop->keymap_open)
            break;
        int role = knob_hit(desktop->mouse_x, desktop->mouse_y);
        if (role >= 0) {
            int direction = event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
            desktop->focused = role;
            turn_knob(role, event->wheel.y * direction);
        }
        break;
    }
    }
}

static void fill(SDL_Renderer *renderer, SDL_Rect rect, uint16_t color)
{
    SDL_SetRenderDrawColor(renderer, ((color >> 11) & 31) * 255 / 31,
                           ((color >> 5) & 63) * 255 / 63, (color & 31) * 255 / 31, 255);
    SDL_RenderFillRect(renderer, &rect);
}

static void label(Desktop *desktop, int x, int y, int width, const char *name,
                  uint16_t ink, uint16_t paper)
{
    int height = AF_S.h;
    SDL_Rect area = {0, 0, width, height};
    uint16_t pixels[480 * 16];
    cv_begin((uint32_t)width, (uint32_t)height, paper);
    cv_text_in(0, 0, width, &AF_S, name, ink, paper);
    for (int i = 0; i < width * height; ++i)
        pixels[i] = swap16(cv_px[i]);
    SDL_UpdateTexture(desktop->label, &area, pixels, width * sizeof(uint16_t));
    SDL_RenderCopy(desktop->renderer, desktop->label, &area, &(SDL_Rect){x, y, width, height});
}

static const char *binding_label(const Desktop *desktop, int action, const char *unbound)
{
    SDL_Scancode key = desktop->bindings[action];
    if (key == SDL_SCANCODE_UNKNOWN)
        return unbound;
    const char *name = SDL_GetKeyName(SDL_GetKeyFromScancode(key));
    return *name ? name : SDL_GetScancodeName(key);
}

static void draw_keymap(Desktop *desktop, uint16_t bg, uint16_t ink)
{
    fill(desktop->renderer, lcd, bg);
    label(desktop, lcd.x, 50, lcd.w, "KEY MAPPING", ink, bg);
    label(desktop, lcd.x, 87, lcd.w, "Click a panel button, piano key, or shortcut", ink, bg);
    label(desktop, lcd.x, 108, lcd.w, "A key already in use swaps the two bindings", ink, bg);
    for (int action = MAP_HOME; action < MAP_COUNT; ++action) {
        SDL_Rect rect = shortcut_rect(action);
        uint16_t paper = action == desktop->keymap_target ? 0x32ed : 0x2104;
        fill(desktop->renderer, rect, paper);
        label(desktop, rect.x, rect.y + 7, rect.w, shortcut_names[action - MAP_HOME], ink, paper);
        label(desktop, rect.x, rect.y + 28, rect.w, binding_label(desktop, action, "Unbound"), ink, paper);
    }
    const char *status = desktop->keymap_status;
    if (desktop->keymap_target >= 0 && !status)
        status = "Press a key to assign it, or Backspace to unbind";
    if (status)
        label(desktop, lcd.x, 367, lcd.w, status, ink, bg);
    fill(desktop->renderer, keymap_reset, 0x2104);
    label(desktop, keymap_reset.x, keymap_reset.y + 9, keymap_reset.w, "Reset Defaults", ink, 0x2104);
    label(desktop, lcd.x, 457, lcd.w, "Esc cancels the selection or closes this screen", ink, bg);
}

static void draw(Desktop *desktop)
{
    SDL_Renderer *renderer = desktop->renderer;
    const uint16_t bg = 0x1082, panel_color = 0x2104, ink = 0xeee3;
    SDL_SetRenderDrawColor(renderer, 12, 14, 13, 255);
    SDL_RenderClear(renderer);
    fill(renderer, (SDL_Rect){12, 12, 488, 488}, 0x4a49);
    uint32_t draws = web_screen_draws();
    if (desktop->screen_draws != draws) {
        uint16_t pixels[LCD_SIZE * LCD_SIZE];
        const uint16_t *screen = web_screen();
        for (int i = 0; i < LCD_SIZE * LCD_SIZE; ++i)
            pixels[i] = swap16(screen[i]);
        SDL_UpdateTexture(desktop->screen, NULL, pixels, LCD_SIZE * sizeof(uint16_t));
        desktop->screen_draws = draws;
    }
    if (desktop->keymap_open)
        draw_keymap(desktop, bg, ink);
    else
        SDL_RenderCopy(renderer, desktop->screen, NULL, &lcd);

    fill(renderer, (SDL_Rect){508, 16, 276, 480}, bg);
    label(desktop, 580, 35, 132, "FM338 DESKTOP", ink, bg);
    for (int role = 0; role <= MASTER; ++role) {
        SDL_Rect rect = knob_rect(role);
        uint16_t paper = role == desktop->focused ? 0x4a48 : panel_color;
        fill(renderer, rect, paper);
        label(desktop, rect.x, rect.y + 8, rect.w, role == MASTER ? "MASTER" : E_NAME[role], ink, paper);
        int x = rect.x + rect.w / 2, y = rect.y + 44;
        for (int dy = -16; dy <= 16; ++dy) {
            int dx = (int)sqrt(16 * 16 - dy * dy);
            fill(renderer, (SDL_Rect){x - dx, y + dy, dx * 2 + 1, 1}, 0x7bef);
        }
        for (int dy = -12; dy <= 12; ++dy) {
            int dx = (int)sqrt(12 * 12 - dy * dy);
            fill(renderer, (SDL_Rect){x - dx, y + dy, dx * 2 + 1, 1}, 0x3186);
        }
        if (role == MASTER) {
            double angle = (web_master_adc / 1023.0 - 0.5) * 4.7;
            SDL_SetRenderDrawColor(renderer, 245, 232, 194, 255);
            SDL_RenderDrawLine(renderer, x, y, x + (int)(sin(angle) * 11), y - (int)(cos(angle) * 11));
        }
    }

    uint32_t buttons = web_lit_buttons() | desktop->keyboard_buttons | desktop->shortcuts | desktop->mouse_buttons;
    if (desktop->home_held)
        buttons |= 1u << B_HOME;
    if (buttons & (1u << 14))
        buttons |= 1u << B_PLAY;
    for (int b = 0; b < NB; ++b) {
        SDL_Rect rect = button_rect(b);
        uint16_t paper = (buttons & (1u << b)) ? (b == B_REC ? 0x9124 : 0x4408) : panel_color;
        if (desktop->keymap_open && desktop->keymap_target == b)
            paper = 0x32ed;
        fill(renderer, rect, paper);
        label(desktop, rect.x, rect.y + 6, rect.w, B_NAME[b], ink, paper);
        label(desktop, rect.x, rect.y + 23, rect.w, binding_label(desktop, b, "—"), 0x9cd2, paper);
    }

    uint32_t notes = web_lit_keys() | desktop->keyboard_notes | desktop->mouse_notes;
    for (int black = 0; black <= 1; ++black)
        for (int k = 0; k < NOTES; ++k) {
            if (key_black(k) != black)
                continue;
            SDL_Rect rect = desktop->keys[k];
            uint16_t paper = (notes & (1u << k)) ? 0x76aa : (black ? 0x18e3 : 0xded6);
            int selected = desktop->keymap_open && desktop->keymap_target == MAP_NOTE + k;
            if (selected)
                paper = 0x32ed;
            fill(renderer, rect, paper);
            label(desktop, rect.x, rect.y + rect.h - 22, rect.w, binding_label(desktop, MAP_NOTE + k, "—"),
                  black || selected ? ink : bg, paper);
        }
    fill(renderer, keymap_button, desktop->keymap_open ? 0x32ed : panel_color);
    label(desktop, keymap_button.x, keymap_button.y + 6, keymap_button.w,
          desktop->keymap_open ? "Done (Esc)" : "Key Mapping (Esc)",
          ink, desktop->keymap_open ? 0x32ed : panel_color);
    SDL_RenderPresent(renderer);
}

static int load_project(const char *path)
{
    web_nor_erase();
    if (!path)
        return 0;
    FILE *file = fopen(path, "rb");
    if (!file)
        return errno == ENOENT ? 0 : -1;
    int valid = fread(web_nor(), 1, web_nor_size(), file) == web_nor_size() &&
                fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!valid)
        errno = EINVAL;
    return valid ? 0 : -1;
}

static int save_bytes(const char *path, const uint8_t *data, size_t remaining)
{
    char *temporary = malloc(strlen(path) + sizeof(".XXXXXX"));
    if (!temporary)
        return -1;
    sprintf(temporary, "%s.XXXXXX", path);
    int fd = mkstemp(temporary);
    if (fd < 0) {
        free(temporary);
        return -1;
    }
    while (remaining) {
        ssize_t written = write(fd, data, remaining);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            if (written == 0)
                errno = EIO;
            break;
        }
        remaining -= (size_t)written;
        data += written;
    }
    int error = remaining || fsync(fd) != 0 ? errno : 0;
    if (close(fd) != 0 && !error)
        error = errno;
    if (!error && rename(temporary, path) != 0)
        error = errno;
    if (error)
        unlink(temporary);
    free(temporary);
    errno = error;
    return error ? -1 : 0;
}

/* Bindings use SDL scancodes in action order. The header versions that order. */
static const uint8_t keymap_header[] = {'F', 'M', 'K', '1'};
enum { KEYMAP_BYTES = sizeof keymap_header + MAP_COUNT * 2 };

static int load_keymap(SDL_Scancode *bindings, const char *path)
{
    if (!path)
        return 0;
    FILE *file = fopen(path, "rb");
    if (!file)
        return errno == ENOENT ? 0 : -1;

    uint8_t data[KEYMAP_BYTES];
    int valid = fread(data, 1, sizeof data, file) == sizeof data &&
                fgetc(file) == EOF && !ferror(file) &&
                !memcmp(data, keymap_header, sizeof keymap_header);
    fclose(file);

    SDL_Scancode loaded[MAP_COUNT] = {0};
    for (int i = 0; valid && i < MAP_COUNT; ++i) {
        size_t byte = sizeof keymap_header + i * 2;
        unsigned key = data[byte] | (unsigned)data[byte + 1] << 8;
        if (key >= SDL_NUM_SCANCODES || reserved_key((SDL_Scancode)key) ||
            binding_for(loaded, (SDL_Scancode)key) >= 0)
            valid = 0;
        else
            loaded[i] = (SDL_Scancode)key;
    }
    if (!valid) {
        errno = EINVAL;
        return -1;
    }
    memcpy(bindings, loaded, sizeof loaded);
    return 0;
}

static void update_keymap(Desktop *desktop, const SDL_Scancode *bindings)
{
    uint8_t data[KEYMAP_BYTES];
    memcpy(data, keymap_header, sizeof keymap_header);
    for (int i = 0; i < MAP_COUNT; ++i) {
        size_t byte = sizeof keymap_header + i * 2;
        data[byte] = (uint8_t)bindings[i];
        data[byte + 1] = (uint8_t)(bindings[i] >> 8);
    }
    if (desktop->keymap_path && save_bytes(desktop->keymap_path, data, sizeof data) != 0) {
        fprintf(stderr, "Could not save %s: %s\n", desktop->keymap_path, strerror(errno));
        desktop->keymap_status = "Could not save key mapping";
        return;
    }
    memcpy(desktop->bindings, bindings, sizeof desktop->bindings);
    desktop->keymap_target = -1;
    desktop->keymap_status = desktop->keymap_path ? "Key mapping saved" : "Key mapping updated";
}

static int lock_project(const char *path)
{
    char *lock = malloc(strlen(path) + sizeof(".lock"));
    if (!lock)
        return -1;
    sprintf(lock, "%s.lock", path);
    int fd = open(lock, O_CREAT | O_RDWR, 0600);
    free(lock);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

static int flush_project(Desktop *desktop)
{
    uint32_t writes = web_flash_writes_count();
    if (writes == desktop->flash_writes || !desktop->project)
        return 0;
    if (save_bytes(desktop->project, web_nor(), web_nor_size()) != 0) {
        if (!desktop->save_failed)
            fprintf(stderr, "Could not save %s: %s\n", desktop->project, strerror(errno));
        desktop->save_failed = 1;
        return -1;
    }
    desktop->save_failed = 0;
    desktop->flash_writes = writes;
    return 0;
}

static int pump_audio(SDL_AudioDeviceID device)
{
    float samples[AUDIO_FRAMES * 2];
    while (SDL_GetQueuedAudioSize(device) < 3 * sizeof(samples)) {
        web_render(AUDIO_FRAMES);
        for (int frame = 0; frame < AUDIO_FRAMES; ++frame) {
            samples[frame * 2] = web_out_l()[frame];
            samples[frame * 2 + 1] = web_out_r()[frame];
        }
        if (SDL_QueueAudio(device, samples, sizeof(samples)) != 0)
            return -1;
    }
    return 0;
}

static void smoke_key(Desktop *desktop, uint32_t type, SDL_Scancode key)
{
    SDL_Event event = {.key = {.type = type, .keysym.scancode = key}};
    handle_event(desktop, &event);
}

static void smoke_click(Desktop *desktop, SDL_Rect rect)
{
    SDL_Event event = {.button = {
        .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT,
        .x = rect.x + rect.w / 2, .y = rect.y + rect.h - 1,
    }};
    handle_event(desktop, &event);
}

static int check_keymap(Desktop *desktop)
{
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_ESCAPE);
    if (!desktop->keymap_open || desktop->quit)
        return 1;
    smoke_click(desktop, button_rect(B_SAVE));
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_ESCAPE);
    if (!desktop->keymap_open || desktop->keymap_target >= 0)
        return 1;
    smoke_click(desktop, desktop->keys[0]);
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_S);
    if (desktop->bindings[MAP_NOTE] != SDL_SCANCODE_S ||
        desktop->bindings[MAP_NOTE + 1] != SDL_SCANCODE_Z || web_key_mask)
        return 1;
    smoke_click(desktop, button_rect(B_SAVE));
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_F1);
    smoke_click(desktop, shortcut_rect(MAP_ALGO_UP));
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_BACKSPACE);
    if (desktop->bindings[B_SAVE] != SDL_SCANCODE_F1 ||
        desktop->bindings[MAP_ALGO_UP] != SDL_SCANCODE_UNKNOWN)
        return 1;
    draw(desktop);
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_ESCAPE);
    if (desktop->keymap_open)
        return 1;
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_S);
    if (web_key_mask != 1u)
        return 1;
    smoke_key(desktop, SDL_KEYUP, SDL_SCANCODE_S);

    SDL_Scancode loaded[MAP_COUNT] = {0};
    if (load_keymap(loaded, desktop->keymap_path) != 0 ||
        memcmp(loaded, desktop->bindings, sizeof loaded))
        return 1;

    smoke_click(desktop, keymap_button);
    smoke_click(desktop, keymap_reset);
    if (!desktop->reset_pending || desktop->bindings[MAP_NOTE] != SDL_SCANCODE_S)
        return 1;
    smoke_click(desktop, keymap_reset);
    smoke_click(desktop, keymap_button);
    return desktop->keymap_open || memcmp(desktop->bindings, default_keys, sizeof default_keys);
}

static int smoke_keymap(Desktop *desktop)
{
    char temporary[] = "/tmp/fm338-keymap-XXXXXX";
    int fd = mkstemp(temporary);
    if (fd < 0)
        return 1;
    close(fd);
    const char *original = desktop->keymap_path;
    desktop->keymap_path = temporary;
    memcpy(desktop->bindings, default_keys, sizeof default_keys);
    int failed = check_keymap(desktop);
    desktop->keymap_path = original;
    unlink(temporary);
    return failed;
}

static int smoke_test(Desktop *desktop)
{
    for (int i = 0; i < 90; ++i)
        web_render(AUDIO_FRAMES);
    if (fm_ui.page != FM_RACK || web_screen_draws() == 0)
        return 1;
    int delay = fm_module_enabled(FM_DELAY, fm_ui.track);
    SDL_Event click = {.button = {
        .type = SDL_MOUSEBUTTONDOWN, .button = SDL_BUTTON_LEFT, .x = lcd.x + 2 * 212, .y = lcd.y + 2 * (RACK_TOP + 2 * 38 + 15),
    }};
    handle_event(desktop, &click);
    if (fm_module_enabled(FM_DELAY, fm_ui.track) == delay)
        return 1;

    if (smoke_keymap(desktop)) {
        fputs("FM338 key mapping check failed\n", stderr);
        return 1;
    }
    smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_Z);
    if (web_key_mask != 1u)
        return 1;
    int audible = 0;
    for (int block = 0; block < 20; ++block) {
        web_render(AUDIO_FRAMES);
        for (int frame = 0; frame < AUDIO_FRAMES; ++frame)
            audible |= fabsf(web_out_l()[frame]) > 0.001f;
    }
    smoke_key(desktop, SDL_KEYUP, SDL_SCANCODE_Z);
    draw(desktop);
    if (!audible || web_key_mask != 0 || pump_audio(desktop->audio) != 0)
        return 1;

    if (desktop->project) {
        smoke_key(desktop, SDL_KEYDOWN, SDL_SCANCODE_8);
        web_render(AUDIO_FRAMES);
        if (!web_flash_writes_count() || flush_project(desktop) != 0)
            return 1;
    }
    puts("FM338 desktop smoke test passed");
    return 0;
}

int main(int argc, char **argv)
{
    Desktop desktop = {.dragging = -1, .keymap_target = -1, .screen_draws = UINT32_MAX};
    memcpy(desktop.bindings, default_keys, sizeof default_keys);
    int smoke = 0, lock_fd = -1, status = 1;
    char *default_path = NULL, *default_keymap = NULL;
    SDL_Window *window = NULL;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--project") && i + 1 < argc)
            desktop.project = argv[++i];
        else if (!strcmp(argv[i], "--keymap") && i + 1 < argc)
            desktop.keymap_path = argv[++i];
        else if (!strcmp(argv[i], "--smoke-test"))
            smoke = 1;
        else {
            int help = !strcmp(argv[i], "--help");
            fprintf(help ? stdout : stderr, "Usage: fm338 [--project PATH] [--keymap PATH] [--smoke-test]\n");
            return help ? 0 : 2;
        }
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0)
        goto sdl_error;
    if (!smoke && (!desktop.project || !desktop.keymap_path)) {
        char *directory = SDL_GetPrefPath("Vegnus", "FM338");
        if (!directory)
            goto sdl_error;
        size_t length = strlen(directory) + sizeof("project.bin");
        if (!desktop.project) {
            default_path = SDL_malloc(length);
            if (default_path)
                SDL_snprintf(default_path, length, "%sproject.bin", directory);
            desktop.project = default_path;
        }
        if (!desktop.keymap_path) {
            default_keymap = SDL_malloc(length);
            if (default_keymap)
                SDL_snprintf(default_keymap, length, "%skeymap.bin", directory);
            desktop.keymap_path = default_keymap;
        }
        SDL_free(directory);
        if (!desktop.project || !desktop.keymap_path)
            goto sdl_error;
    }
    if (desktop.project && desktop.keymap_path && !strcmp(desktop.project, desktop.keymap_path)) {
        fprintf(stderr, "Use separate files for the project and key mapping.\n");
        goto done;
    }
    if (load_keymap(desktop.bindings, desktop.keymap_path) != 0)
        fprintf(stderr, "Could not load %s, using default keys: %s\n", desktop.keymap_path, strerror(errno));
    if (desktop.project) {
        lock_fd = lock_project(desktop.project);
        if (lock_fd < 0) {
            fprintf(stderr, "Could not lock %s: %s\n", desktop.project, strerror(errno));
            goto done;
        }
    }
    if (load_project(desktop.project) != 0) {
        fprintf(stderr, "Could not load %s: %s\n", desktop.project, strerror(errno));
        goto done;
    }

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    window = SDL_CreateWindow("FM338 by Vegnus", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              WIDTH, HEIGHT, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window)
        goto sdl_error;
    desktop.renderer = SDL_CreateRenderer(window, -1, 0);
    if (!desktop.renderer || SDL_RenderSetLogicalSize(desktop.renderer, WIDTH, HEIGHT) != 0)
        goto sdl_error;
    desktop.screen = SDL_CreateTexture(desktop.renderer, SDL_PIXELFORMAT_RGB565,
                                       SDL_TEXTUREACCESS_STREAMING, LCD_SIZE, LCD_SIZE);
    desktop.label = SDL_CreateTexture(desktop.renderer, SDL_PIXELFORMAT_RGB565,
                                      SDL_TEXTUREACCESS_STREAMING, 480, 16);
    if (!desktop.screen || !desktop.label)
        goto sdl_error;
    SDL_AudioSpec requested = {.freq = FS, .format = AUDIO_F32SYS, .channels = 2, .samples = AUDIO_FRAMES};
    desktop.audio = SDL_OpenAudioDevice(NULL, 0, &requested, NULL, 0);
    if (!desktop.audio)
        goto sdl_error;

    piano_layout(&desktop);
    web_boot();
    if (smoke) {
        status = smoke_test(&desktop);
        if (status)
            fprintf(stderr, "FM338 desktop smoke test failed\n");
        goto done;
    }

    if (pump_audio(desktop.audio) != 0)
        goto sdl_error;
    SDL_PauseAudioDevice(desktop.audio, 0);
    uint32_t last_draw = SDL_GetTicks() - 16u;
    uint32_t last_save_retry = 0;
    int save_failed = 0;
    while (!desktop.quit) {
        SDL_Event event;
        if (SDL_WaitEventTimeout(&event, 2)) {
            handle_event(&desktop, &event);
            while (SDL_PollEvent(&event))
                handle_event(&desktop, &event);
        }
        if (pump_audio(desktop.audio) != 0)
            goto sdl_error;
        uint32_t now = SDL_GetTicks();
        if (now - last_draw >= 16u) {
            draw(&desktop);
            last_draw = now;
        }
        if (!desktop.save_failed || now - last_save_retry >= 1000u) {
            flush_project(&desktop);
            if (save_failed != desktop.save_failed)
                SDL_SetWindowTitle(window, desktop.save_failed ? "FM338 by Vegnus (save failed)" : "FM338 by Vegnus");
            save_failed = desktop.save_failed;
            last_save_retry = now;
        }
    }
    status = flush_project(&desktop) != 0;
    goto done;

sdl_error:
    fprintf(stderr, "FM338 desktop: %s\n", SDL_GetError());
done:
    if (desktop.audio)
        SDL_CloseAudioDevice(desktop.audio);
    if (desktop.renderer)
        SDL_DestroyRenderer(desktop.renderer);
    if (window)
        SDL_DestroyWindow(window);
    if (lock_fd >= 0)
        close(lock_fd);
    SDL_free(default_path);
    SDL_free(default_keymap);
    SDL_Quit();
    return status;
}

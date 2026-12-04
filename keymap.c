/* Copyright 2023 Brian Low — default header retained where applicable.
 * Key placements mirror the user's VIA/web config screenshots (layers 0 & 1).
 */
#include QMK_KEYBOARD_H

#ifdef RGB_MATRIX_ENABLE
#    include "rgb_matrix.h"
#endif

#ifdef SPLIT_KEYBOARD
#    include "transactions.h"
#endif

#include "eeprom.h"
#include "nvm_eeprom_eeconfig_internal.h"
#include <string.h>

/*
 * Layer order matters: nav overlays sit above base layers, and _COLOR sits highest
 * so Color Mode can customize whichever profile (_BASE or _BASE_WIN) is active beneath.
 * QMK resolves keys from the highest active layer downward.
 *
 * _NAV_SYM and _NAV_SYM_WIN are separate so Windows can use LCTL (not LALT) for
 * word/line navigation while Mac/Linux keep LALT; both share F1–F10 on the left
 * and right-hand I/J/K/L arrows.
 *
 * Stack examples:
 *   Mac typing:     layer 0
 *   Mac + nav:      layers 0 + 2  → highest 2 (_NAV_SYM)
 *   Win typing:     layer 1
 *   Win + nav:      layers 1 + 3  → highest 3 (_NAV_SYM_WIN)
 *   Color mode:     layer 0 (+ 1 if Win) + 4 → highest 4 (_COLOR)
 */
enum sofle_layers { _BASE = 0, _BASE_WIN = 1, _NAV_SYM = 2, _NAV_SYM_WIN = 3, _COLOR = 4 };

/*
 * Custom keycodes:
 *
 * Nav-layer keys where raw QMK aliases misbehave (always emit the shifted char):
 *   PLU_EQ   — `=` unshifted, `+` with Shift  (KC_PLUS / KC_EQL)
 *   LBR_BRC  — `[` unshifted, `{` with Shift  (KC_LCBR is Shift+LBRC only)
 *   RBR_BRC  — `]` unshifted, `}` with Shift  (KC_RCBR is Shift+RBRC only)
 *   ZOOM_IN  — Command+Plus on macOS or Ctrl+Plus on Windows.
 *   ZOOM_OUT — Command+Minus on macOS or Ctrl+Minus on Windows.
 *
 * Color switcher (_COLOR) keys:
 *   CLR_EXIT         — leave Color Mode and flush any color edits to EEPROM
 *   CLR_RESET        — restore the active profile's factory default color
 *   CLR_TOGGLE       — toggle the active profile between Off (v=0) and its previous brightness
 *   CLR_VAL_UP/DN    — step brightness up/down
 *   CLR_HUE_UP/DN    — nudge hue around the color wheel
 *   CLR_SAT_UP/DN    — adjust saturation (pastel <-> vivid)
 *   CLR_V0..CLR_V5   — 6 direct brightness presets (0%, 20%, 40%, 60%, 80%, 100%)
 *   CLR_SW00..SW19   — 20 preset color swatches on the left half
 */
enum custom_keycodes {
    PLU_EQ = SAFE_RANGE,
    LBR_BRC,
    RBR_BRC,
    ZOOM_IN,
    ZOOM_OUT,
    CLR_EXIT,
    CLR_RESET,
    CLR_TOGGLE,
    CLR_VAL_UP,
    CLR_VAL_DN,
    CLR_HUE_UP,
    CLR_HUE_DN,
    CLR_SAT_UP,
    CLR_SAT_DN,
    CLR_V0,
    CLR_V1,
    CLR_V2,
    CLR_V3,
    CLR_V4,
    CLR_V5,
    CLR_SW00,
    CLR_SW01,
    CLR_SW02,
    CLR_SW03,
    CLR_SW04,
    CLR_SW05,
    CLR_SW06,
    CLR_SW07,
    CLR_SW08,
    CLR_SW09,
    CLR_SW10,
    CLR_SW11,
    CLR_SW12,
    CLR_SW13,
    CLR_SW14,
    CLR_SW15,
    CLR_SW16,
    CLR_SW17,
    CLR_SW18,
    CLR_SW19,
};

/*
 * Profile = is the _BASE_WIN bit set in the (split-synced) layer_state.
 *
 *   Mac:        layer_state = 0b001       (default layer 0 only)
 *   Win:        layer_state = 0b011       (default 0 + _BASE_WIN toggled on)
 *   Mac + nav:  layer_state = 0b101  (+ MO(_NAV_SYM))
 *   Win + nav:  layer_state = 0b1011 (+ MO(_NAV_SYM_WIN))
 *
 * Because SPLIT_LAYER_STATE_ENABLE is set in config.h, both halves see the same
 * layer_state, so both OLEDs render the same icon.
 */
static bool is_windows_profile_active(void) {
    return (layer_state & (1UL << _BASE_WIN)) != 0;
}

/*
 * Split boards: only the USB-connected half is "master" for RGB. The other half's `rgb_matrix_config`
 * is overwritten every transport frame from the master (`PUT_RGB_MATRIX` in split_common). Running
 * EEPROM fixes on the slave does nothing visible because the master keeps pushing its state.
 *
 * Per-profile colors (Mac = index 0, Windows = index 1) are stored in user EEPROM and
 * customized on-board via the _COLOR layer (Hold Nav + Tap C).
 */
#define COLOR_DEFAULT_MAC_H 128 /* bright neon light blue */
#define COLOR_DEFAULT_MAC_S 255
#define COLOR_DEFAULT_WIN_H 191 /* deep amethyst purple   */
#define COLOR_DEFAULT_WIN_S 255

#define COLOR_HUE_STEP 8
#define COLOR_SAT_STEP 16
#define COLOR_VAL_STEP (RGB_MATRIX_MAXIMUM_BRIGHTNESS >= 160 ? 16 : 10)
#define COLOR_IDLE_SAVE_MS 3000

typedef struct {
    uint8_t h;
    uint8_t s;
} color_swatch_t;

/*
 * 20 preset color swatches mapped 1:1 to left half rows 0..3, cols 1..5.
 * Each key glows in its own swatch color while _COLOR is active.
 */
static const color_swatch_t PROGMEM color_swatches[20] = {
    /* Row 0 (1-5): Warm / Fire */
    {0,   255}, /* Red               */
    {12,  255}, /* Coral / Vermilion */
    {22,  255}, /* Orange            */
    {34,  255}, /* Amber / Gold      */
    {46,  255}, /* Yellow            */
    /* Row 1 (Q-T): Nature / Cool */
    {64,  255}, /* Lime              */
    {85,  255}, /* Green             */
    {108, 255}, /* Mint / Seafoam    */
    {128, 255}, /* Neon Cyan (Mac)   */
    {146, 255}, /* Sky Blue          */
    /* Row 2 (A-G): Blue / Purple / Pink */
    {166, 255}, /* Royal Blue        */
    {180, 255}, /* Indigo            */
    {191, 255}, /* Amethyst (Win)    */
    {216, 255}, /* Magenta           */
    {236, 255}, /* Hot Pink          */
    /* Row 3 (Z-B): Pastels & Whites */
    {28,  95},  /* Warm White        */
    {0,   0},   /* Pure White        */
    {136, 120}, /* Ice Blue          */
    {198, 130}, /* Lavender          */
    {244, 125}, /* Rose / Peach      */
};

static hsv_t    profile_colors[2] = {
    {COLOR_DEFAULT_MAC_H, COLOR_DEFAULT_MAC_S, RGB_MATRIX_DEFAULT_VAL},
    {COLOR_DEFAULT_WIN_H, COLOR_DEFAULT_WIN_S, RGB_MATRIX_DEFAULT_VAL},
};
static hsv_t    profile_colors_saved[2];
static uint8_t  profile_last_nonzero_v[2] = {RGB_MATRIX_DEFAULT_VAL, RGB_MATRIX_DEFAULT_VAL};
static uint32_t color_last_edit           = 0;
static bool     color_dirty               = false;

static hsv_t color_default_for_profile(uint8_t idx) {
    if (idx != 0) {
        return (hsv_t){COLOR_DEFAULT_WIN_H, COLOR_DEFAULT_WIN_S, RGB_MATRIX_DEFAULT_VAL};
    }
    return (hsv_t){COLOR_DEFAULT_MAC_H, COLOR_DEFAULT_MAC_S, RGB_MATRIX_DEFAULT_VAL};
}

static uint8_t active_profile_index(void) {
    return is_windows_profile_active() ? 1 : 0;
}

#ifdef RGB_MATRIX_ENABLE
static void set_layer_rgb(layer_state_t state) {
    if (!is_keyboard_master()) {
        return;
    }

    uint8_t idx = (state & (1UL << _BASE_WIN)) ? 1 : 0;
    hsv_t   c   = profile_colors[idx];

    rgb_matrix_mode_noeeprom(RGB_MATRIX_SOLID_COLOR);
    switch (get_highest_layer(state)) {
        case _NAV_SYM:
        case _NAV_SYM_WIN:
            /* Nav overlay — white at the active profile's brightness (respects dimming). */
            rgb_matrix_sethsv_noeeprom(0, 0, c.v);
            break;
        case _COLOR:
        case _BASE_WIN:
        case _BASE:
        default:
            /* Active profile's saved color (also acts as live preview on right half in _COLOR). */
            rgb_matrix_sethsv_noeeprom(c.h, c.s, c.v);
            break;
    }
}

static void color_mark_changed(uint8_t idx) {
    if (profile_colors[idx].v > RGB_MATRIX_MAXIMUM_BRIGHTNESS) {
        profile_colors[idx].v = RGB_MATRIX_MAXIMUM_BRIGHTNESS;
    }
    if (profile_colors[idx].v > 0) {
        profile_last_nonzero_v[idx] = profile_colors[idx].v;
    }
    color_dirty     = true;
    color_last_edit = timer_read32();
    set_layer_rgb(layer_state);
}

static void color_select_swatch(uint8_t swatch_idx) {
    uint8_t        idx = active_profile_index();
    color_swatch_t sw;
    memcpy_P(&sw, &color_swatches[swatch_idx], sizeof(sw));
    profile_colors[idx].h = sw.h;
    profile_colors[idx].s = sw.s;
    /* If this profile was dimmed all the way off, bring it back so the chosen color is visible. */
    if (profile_colors[idx].v == 0) {
        profile_colors[idx].v = profile_last_nonzero_v[idx] > 0 ? profile_last_nonzero_v[idx] : RGB_MATRIX_DEFAULT_VAL;
    }
    color_mark_changed(idx);
}

static void color_set_brightness_step(uint8_t step) {
    uint8_t idx = active_profile_index();
    profile_colors[idx].v = (uint8_t)((uint16_t)step * RGB_MATRIX_MAXIMUM_BRIGHTNESS / 5U);
    color_mark_changed(idx);
}

static void color_step_val(int8_t delta) {
    uint8_t idx = active_profile_index();
    int16_t nv  = (int16_t)profile_colors[idx].v + delta;
    if (nv < 0) nv = 0;
    if (nv > RGB_MATRIX_MAXIMUM_BRIGHTNESS) nv = RGB_MATRIX_MAXIMUM_BRIGHTNESS;
    profile_colors[idx].v = (uint8_t)nv;
    color_mark_changed(idx);
}

static void color_step_hue(int8_t delta) {
    uint8_t idx = active_profile_index();
    profile_colors[idx].h = (uint8_t)(profile_colors[idx].h + delta);
    color_mark_changed(idx);
}

static void color_step_sat(int8_t delta) {
    uint8_t idx = active_profile_index();
    int16_t ns  = (int16_t)profile_colors[idx].s + delta;
    if (ns < 0) ns = 0;
    if (ns > 255) ns = 255;
    profile_colors[idx].s = (uint8_t)ns;
    color_mark_changed(idx);
}

static void color_toggle_off(void) {
    uint8_t idx = active_profile_index();
    if (profile_colors[idx].v > 0) {
        profile_last_nonzero_v[idx] = profile_colors[idx].v;
        profile_colors[idx].v       = 0;
    } else {
        profile_colors[idx].v = profile_last_nonzero_v[idx] > 0 ? profile_last_nonzero_v[idx] : RGB_MATRIX_DEFAULT_VAL;
    }
    color_mark_changed(idx);
}

static void color_reset_active(void) {
    uint8_t idx         = active_profile_index();
    profile_colors[idx] = color_default_for_profile(idx);
    color_mark_changed(idx);
}

/*
 * Per-key palette rendering while _COLOR is active. Runs on both halves independently
 * using the split-synced layer_state and rgb_matrix_config.hsv:
 *   - Left half rows 0..3, cols 1..5: 20 swatches glowing in their exact color
 *   - Left half col 0: Exit (white), Switch Profile (other profile hue),
 *                      Reset Default (this profile's default hue), Off/On (red/green)
 *   - Right half row 0 (6..`): 6-step brightness ramp (0%..100%) in the active hue/sat
 *   - Rest of right half: untouched so SOLID_COLOR displays the live preview
 */
bool rgb_matrix_indicators_advanced_user(uint8_t led_min, uint8_t led_max) {
    if (get_highest_layer(layer_state) != _COLOR) {
        return false;
    }

    hsv_t   cur      = rgb_matrix_get_hsv();
    uint8_t swatch_v = cur.v < 48 ? 48 : cur.v;
    if (swatch_v > RGB_MATRIX_MAXIMUM_BRIGHTNESS) {
        swatch_v = RGB_MATRIX_MAXIMUM_BRIGHTNESS;
    }

    /* Left half: 20 preset color swatches (rows 0..3, cols 1..5). */
    for (uint8_t row = 0; row < 4; row++) {
        for (uint8_t col = 1; col <= 5; col++) {
            uint8_t led = g_led_config.matrix_co[row][col];
            if (led == NO_LED || led < led_min || led >= led_max) {
                continue;
            }
            color_swatch_t sw;
            memcpy_P(&sw, &color_swatches[row * 5 + (col - 1)], sizeof(sw));
            rgb_t rgb = hsv_to_rgb((hsv_t){sw.h, sw.s, swatch_v});
            rgb_matrix_set_color(led, rgb.r, rgb.g, rgb.b);
        }
    }

    /* Left outer column (col 0): control key cues. */
    bool    win    = is_windows_profile_active();
    uint8_t led_c0;

    led_c0 = g_led_config.matrix_co[0][0]; /* Esc: Exit Color Mode (white) */
    if (led_c0 != NO_LED && led_c0 >= led_min && led_c0 < led_max) {
        rgb_t rgb = hsv_to_rgb((hsv_t){0, 0, swatch_v});
        rgb_matrix_set_color(led_c0, rgb.r, rgb.g, rgb.b);
    }

    led_c0 = g_led_config.matrix_co[1][0]; /* Tab: Switch Profile (other profile's default hue) */
    if (led_c0 != NO_LED && led_c0 >= led_min && led_c0 < led_max) {
        rgb_t rgb = hsv_to_rgb((hsv_t){win ? COLOR_DEFAULT_MAC_H : COLOR_DEFAULT_WIN_H, 255, swatch_v});
        rgb_matrix_set_color(led_c0, rgb.r, rgb.g, rgb.b);
    }

    led_c0 = g_led_config.matrix_co[2][0]; /* LCtl: Reset to this profile's factory default */
    if (led_c0 != NO_LED && led_c0 >= led_min && led_c0 < led_max) {
        rgb_t rgb = hsv_to_rgb((hsv_t){win ? COLOR_DEFAULT_WIN_H : COLOR_DEFAULT_MAC_H, 255, swatch_v});
        rgb_matrix_set_color(led_c0, rgb.r, rgb.g, rgb.b);
    }

    led_c0 = g_led_config.matrix_co[3][0]; /* LSft: Off/On toggle (dim red when on, green when off) */
    if (led_c0 != NO_LED && led_c0 >= led_min && led_c0 < led_max) {
        rgb_t rgb = hsv_to_rgb((hsv_t){cur.v > 0 ? 0 : 85, 255, (uint8_t)(swatch_v / 2)});
        rgb_matrix_set_color(led_c0, rgb.r, rgb.g, rgb.b);
    }

    /* Right number row (6..`, matrix row 5, cols 5..0): visual 0%..100% brightness ramp. */
    for (uint8_t step = 0; step <= 5; step++) {
        uint8_t led = g_led_config.matrix_co[5][5 - step];
        if (led == NO_LED || led < led_min || led >= led_max) {
            continue;
        }
        uint8_t step_v = (uint8_t)((uint16_t)step * RGB_MATRIX_MAXIMUM_BRIGHTNESS / 5U);
        rgb_t   rgb    = hsv_to_rgb((hsv_t){cur.h, cur.s, step_v});
        rgb_matrix_set_color(led, rgb.r, rgb.g, rgb.b);
    }

    return false;
}
#endif

/*
 * ---------------------------------------------------------------------------
 * Lifetime keypress counter (replaces the old WPM readout)
 * ---------------------------------------------------------------------------
 *
 * Counts every physical key press - not releases, and not encoder turns, which
 * also arrive at process_record_user() but as ENCODER_*_EVENT rather than
 * KEY_EVENT. Both OLEDs show the running total as 437 / 11.345k / 1.234m,
 * with the digits after the decimal point drawn small.
 *
 * Persistence: the live total lives in RAM and is flushed to user EEPROM only
 * periodically. Writing on every keystroke would destroy the chip - EEPROM cells
 * endure on the order of 100k writes, which at typing speed is a matter of hours.
 * Instead we flush when either:
 *   - CHARCOUNT_FLUSH_CHARS presses have accumulated since the last write, or
 *   - typing has been idle for CHARCOUNT_IDLE_MS with at least
 *     CHARCOUNT_IDLE_MIN presses pending.
 *
 * Net effect: a few dozen writes a day (many years of EEPROM life). The most a
 * hard unplug can cost you is the presses since the last flush - and since the
 * idle flush fires 30 s after you stop typing, in practice that is usually zero.
 */
#define CHARCOUNT_FLUSH_CHARS 2000
#define CHARCOUNT_IDLE_MS 30000
#define CHARCOUNT_IDLE_MIN 20

/* Byte offsets inside the user EEPROM datablock (total size set in config.h). */
#define EE_OFFSET_CHARCOUNT 0 /* uint32_t lifetime keypress total */
#define EE_OFFSET_PROFILE 4   /* uint8_t  1 = Windows, 0 = Mac    */
#define EE_OFFSET_COLORS 5    /* hsv_t[2] Mac (5..7), Win (8..10) */
#define EE_PREV_DATA_VERSION 5UL

static uint32_t charcount_total    = 0; /* live total rendered on both OLEDs */
static uint32_t charcount_saved    = 0; /* last total written to EEPROM      */
static uint32_t charcount_last_key = 0; /* timer for the idle flush          */

/*
 * QMK calls this when the user EEPROM block is missing or stale (a fresh board,
 * an EEPROM clear, or an upgrade from the older 5-byte datablock).
 * When upgrading from v5, preserve the existing lifetime keypress total and profile
 * before appending the default per-profile colors.
 */
void eeconfig_init_user_datablock(void) {
    uint32_t count   = 0;
    uint8_t  profile = 0;

    if (eeprom_read_dword(EECONFIG_USER) == EE_PREV_DATA_VERSION) {
        eeprom_read_block(&count, EECONFIG_USER_DATABLOCK + EE_OFFSET_CHARCOUNT, sizeof(count));
        eeprom_read_block(&profile, EECONFIG_USER_DATABLOCK + EE_OFFSET_PROFILE, sizeof(profile));
    }

    hsv_t defaults[2] = {
        color_default_for_profile(0),
        color_default_for_profile(1),
    };

    eeconfig_update_user_datablock(&count, EE_OFFSET_CHARCOUNT, sizeof(count));
    eeconfig_update_user_datablock(&profile, EE_OFFSET_PROFILE, sizeof(profile));
    eeconfig_update_user_datablock(defaults, EE_OFFSET_COLORS, sizeof(defaults));
}

/*
 * Windows-profile persistence.
 *
 * The profile is just the _BASE_WIN bit in layer_state, flipped by TG(_BASE_WIN) on
 * the nav overlay. Nothing in QMK persists a toggled (non-default) layer, so before
 * this the board always came back up on the Mac profile. We mirror the bit into
 * EEPROM whenever it changes and re-apply it at boot.
 *
 * profile_tracking stays false until the stored value has been loaded, so the
 * layer_on() call below cannot write the value straight back out again.
 */
static bool profile_tracking   = false;
static bool profile_stored_win = false;

static void user_eeprom_load(void) {
    uint8_t stored_profile = 0;

    if (!eeconfig_is_user_datablock_valid()) {
        eeconfig_init_user_datablock();
    }

    eeconfig_read_user_datablock(&charcount_total, EE_OFFSET_CHARCOUNT, sizeof(charcount_total));
    eeconfig_read_user_datablock(&stored_profile, EE_OFFSET_PROFILE, sizeof(stored_profile));
    eeconfig_read_user_datablock(profile_colors, EE_OFFSET_COLORS, sizeof(profile_colors));

    for (uint8_t i = 0; i < 2; i++) {
        if (profile_colors[i].v > RGB_MATRIX_MAXIMUM_BRIGHTNESS) {
            profile_colors[i].v = RGB_MATRIX_MAXIMUM_BRIGHTNESS;
        }
        profile_last_nonzero_v[i] = profile_colors[i].v > 0 ? profile_colors[i].v : RGB_MATRIX_DEFAULT_VAL;
    }

    memcpy(profile_colors_saved, profile_colors, sizeof(profile_colors));
    charcount_saved    = charcount_total;
    profile_stored_win = (stored_profile != 0);
}

static void color_eeprom_flush(void) {
    color_dirty = false;
    if (memcmp(profile_colors, profile_colors_saved, sizeof(profile_colors)) == 0) {
        return;
    }
    eeconfig_update_user_datablock(profile_colors, EE_OFFSET_COLORS, sizeof(profile_colors));
    memcpy(profile_colors_saved, profile_colors, sizeof(profile_colors));
}

static void color_maybe_flush(void) {
    if (color_dirty && timer_elapsed32(color_last_edit) >= COLOR_IDLE_SAVE_MS) {
        color_eeprom_flush();
    }
}

static void charcount_flush(void) {
    if (charcount_total == charcount_saved) {
        return;
    }
    eeconfig_update_user_datablock(&charcount_total, EE_OFFSET_CHARCOUNT, sizeof(charcount_total));
    charcount_saved = charcount_total;
}

static void charcount_maybe_flush(void) {
    uint32_t pending = charcount_total - charcount_saved;
    if (pending == 0) {
        return;
    }
    if (pending >= CHARCOUNT_FLUSH_CHARS || (pending >= CHARCOUNT_IDLE_MIN && timer_elapsed32(charcount_last_key) >= CHARCOUNT_IDLE_MS)) {
        charcount_flush();
    }
}

#ifdef SPLIT_KEYBOARD
/*
 * Slave side of the CHARCOUNT_SYNC transaction: only the USB master runs
 * process_record_user(), so the slave has no way to count. It just adopts
 * whatever total the master pushes, which keeps both OLEDs showing the same number.
 */
static void charcount_sync_handler(uint8_t in_len, const void *in_data, uint8_t out_len, void *out_data) {
    if (in_len == sizeof(uint32_t)) {
        memcpy(&charcount_total, in_data, sizeof(uint32_t));
    }
}
#endif

void keyboard_post_init_user(void) {
#ifdef SPLIT_KEYBOARD
    /* Both halves register: the slave needs the receive callback installed. */
    transaction_register_rpc(CHARCOUNT_SYNC, charcount_sync_handler);
#endif

    if (is_keyboard_master()) {
        user_eeprom_load();

        /*
         * Re-apply the stored profile. SPLIT_LAYER_STATE_ENABLE pushes the resulting
         * layer_state to the other half, so both OLED badges and both RGB sides follow.
         */
        if (profile_stored_win) {
            layer_on(_BASE_WIN);
        }
        profile_tracking = true;
    }

#ifdef RGB_MATRIX_ENABLE
    if (!is_keyboard_master()) {
        return;
    }
    if (rgb_matrix_get_mode() != RGB_MATRIX_SOLID_COLOR) {
        eeconfig_update_rgb_matrix_default();
    }
    rgb_matrix_enable_noeeprom();
    set_layer_rgb(layer_state);
#endif
}

void housekeeping_task_user(void) {
    if (!is_keyboard_master()) {
        return;
    }

    charcount_maybe_flush();
    color_maybe_flush();

#ifdef SPLIT_KEYBOARD
    /* Push the total to the slave at most ~4x a second, and only when it moved. */
    static uint32_t last_push_at    = 0;
    static uint32_t last_push_value = UINT32_MAX;
    if (charcount_total != last_push_value && timer_elapsed32(last_push_at) > 250) {
        if (transaction_rpc_send(CHARCOUNT_SYNC, sizeof(charcount_total), &charcount_total)) {
            last_push_value = charcount_total;
        }
        last_push_at = timer_read32();
    }
#endif
}

layer_state_t layer_state_set_user(layer_state_t state) {
#ifdef RGB_MATRIX_ENABLE
    set_layer_rgb(state);
#endif

    /*
     * Persist the profile only when the _BASE_WIN bit actually flips. This hook also
     * fires for every nav-layer hold, and writing EEPROM on those would be both
     * pointless and hard on the cells.
     */
    if (profile_tracking && is_keyboard_master()) {
        /* Flush pending color edits right away when leaving Color Mode. */
        if (color_dirty && get_highest_layer(state) != _COLOR) {
            color_eeprom_flush();
        }

        bool win = (state & (1UL << _BASE_WIN)) != 0;
        if (win != profile_stored_win) {
            profile_stored_win     = win;
            uint8_t stored_profile = win ? 1 : 0;
            eeconfig_update_user_datablock(&stored_profile, EE_OFFSET_PROFILE, sizeof(stored_profile));
        }
    }

    return state;
}

/*
 * Profile switching is just `TG(_BASE_WIN)` on the nav layer — see keymap below.
 * TG flips the _BASE_WIN layer bit on/off, which:
 *   - Mac (off) → Windows (on): layer_state gets bit 1 set, _BASE_WIN keys win over _BASE
 *   - Windows (on) → Mac (off): bit 1 cleared, _BASE keys are top of stack again
 * No custom keycode handler needed — QMK + split_layer_state do the rest.
 */

#ifdef OLED_ENABLE
#include "oled_font.h"

/*
 * Landscape OLED view: one large centred number, the lifetime keypress total.
 *
 * Design goal:
 * - no labels (layer text, modifiers, etc.), just the number plus the OS badge
 * - abbreviate once it gets long: 437 -> 11.345k -> 1.234m, with the digits after the
 *   decimal point drawn small
 *
 * Implementation note:
 * The digits are 1-bit bitmaps of the Oswald typeface in oled_font.h (generated by
 * tools/gen_oled_font.py), blitted with oled_write_pixel so we are not limited by
 * the tiny built-in 6x8 text font. About 0.8 KB of flash.
 *
 * Orientation (128 w x 32 h). The readout runs along the long axis of the panel
 * because that is the only way a 7-glyph number (12.345m) fits at a legible size -
 * the 32 px short axis only ever had room for two 13 px digits.
 *
 * If the display reads upside down on your build, change this to OLED_ROTATION_0.
 */
oled_rotation_t oled_init_user(oled_rotation_t rotation) {
    return OLED_ROTATION_180;
}

/*
 * Profile badges: a pine tree on the right edge of the OLED, 16 px wide and the
 * full 30 px tall. Mac shows the plain tree; Windows shows it snowed in, with
 * falling flakes, snow lines on the branches and a drift at its base.
 *
 * One uint16_t per row; bit 15 (MSB) is the leftmost pixel (col 0), bit 0 the
 * rightmost (col 15). The comment on each row is the pixel art ('X' = lit).
 * The bottom row sits level with the bottom of the digits.
 */
#define ICON_W 16
#define ICON_H 30

static const uint16_t PROGMEM icon_tree_mac[ICON_H] = {
    0x0000, /* ................ */
    0x0000, /* ................ */
    0x0000, /* ................ */
    0x0000, /* ................ */
    0x0100, /* .......X........ */
    0x0380, /* ......XXX....... */
    0x0100, /* .......X........ */
    0x0100, /* .......X........ */
    0x0380, /* ......XXX....... */
    0x07C0, /* .....XXXXX...... */
    0x0FE0, /* ....XXXXXXX..... */
    0x0380, /* ......XXX....... */
    0x07C0, /* .....XXXXX...... */
    0x0FE0, /* ....XXXXXXX..... */
    0x1FF0, /* ...XXXXXXXXX.... */
    0x3FF8, /* ..XXXXXXXXXXX... */
    0x07C0, /* .....XXXXX...... */
    0x0FE0, /* ....XXXXXXX..... */
    0x1FF0, /* ...XXXXXXXXX.... */
    0x3FF8, /* ..XXXXXXXXXXX... */
    0x7FFC, /* .XXXXXXXXXXXXX.. */
    0x0FE0, /* ....XXXXXXX..... */
    0x1FF0, /* ...XXXXXXXXX.... */
    0x3FF8, /* ..XXXXXXXXXXX... */
    0x7FFC, /* .XXXXXXXXXXXXX.. */
    0xFFFE, /* XXXXXXXXXXXXXXX. */
    0x0380, /* ......XXX....... */
    0x0380, /* ......XXX....... */
    0x0380, /* ......XXX....... */
    0x0380, /* ......XXX....... */
};

static const uint16_t PROGMEM icon_tree_win[ICON_H] = {
    0x4000, /* .X.............. */
    0x0004, /* .............X.. */
    0x1010, /* ...X.......X.... */
    0x0100, /* .......X........ */
    0x0380, /* ......XXX....... */
    0x4104, /* .X.....X.....X.. */
    0x0100, /* .......X........ */
    0x0380, /* ......XXX....... */
    0x07C4, /* .....XXXXX...X.. */
    0x4AA0, /* .X..X.X.X.X..... */
    0x0380, /* ......XXX....... */
    0x07C0, /* .....XXXXX...... */
    0x0FE0, /* ....XXXXXXX..... */
    0x9552, /* X..X.X.X.X.X..X. */
    0x3FF8, /* ..XXXXXXXXXXX... */
    0x07C0, /* .....XXXXX...... */
    0x0FE0, /* ....XXXXXXX..... */
    0x1FF0, /* ...XXXXXXXXX.... */
    0x2AA8, /* ..X.X.X.X.X.X... */
    0x7FFC, /* .XXXXXXXXXXXXX.. */
    0x0FE0, /* ....XXXXXXX..... */
    0x1FF0, /* ...XXXXXXXXX.... */
    0x3FF8, /* ..XXXXXXXXXXX... */
    0x5554, /* .X.X.X.X.X.X.X.. */
    0xFFFE, /* XXXXXXXXXXXXXXX. */
    0x0380, /* ......XXX....... */
    0x0380, /* ......XXX....... */
    0x3FFC, /* ..XXXXXXXXXXXX.. */
    0x7FFE, /* .XXXXXXXXXXXXXX. */
    0xFFFF, /* XXXXXXXXXXXXXXXX */
};

/* Blit one ICON_W x ICON_H badge with its top-left corner at (ox, oy). */
static void draw_profile_icon(uint8_t ox, uint8_t oy, const uint16_t *icon) {
    for (uint8_t row = 0; row < ICON_H; row++) {
        uint16_t bits = pgm_read_word(&icon[row]);
        for (uint8_t col = 0; col < ICON_W; col++) {
            if (bits & (0x8000 >> col)) {
                oled_write_pixel((uint8_t)(ox + col), (uint8_t)(oy + row), true);
            }
        }
    }
}

/* Layout of the landscape readout. */
#define GLYPH_GAP 3         /* space between adjacent glyphs                 */
#define GLYPH_SMALL_GAP 2   /* tighter spacing between two small glyphs      */
#define GLYPH_BASELINE 30   /* first pixel row below the digits' baseline    */

/*
 * Glyph codes, matching the oled_glyphs[] table in oled_font.h:
 *   0-9 big digits, 10 '.', 11 'k', 12 'm', 16-25 small digits.
 * The whole part of the number is big; everything after the decimal point,
 * and the k / m suffix, is small and sits on the same baseline.
 */
#define GLYPH_DOT 10
#define GLYPH_K 11
#define GLYPH_M 12
#define GLYPH_SMALL(d) ((uint8_t)(16 + (d)))
#define GLYPH_IS_SMALL(code) ((code) == GLYPH_K || (code) == GLYPH_M || ((code) >= 16 && (code) <= 25))

static oled_glyph_t glyph_info(uint8_t code) {
    oled_glyph_t g;
    memcpy_P(&g, &oled_glyphs[code], sizeof(g));
    return g;
}

/* Width a glyph takes up in the layout. */
static uint8_t glyph_width(uint8_t code) {
    return glyph_info(code).cell;
}

/* Space between two adjacent glyphs: small ones pack tighter together. */
static uint8_t glyph_gap(uint8_t prev, uint8_t next) {
    return (GLYPH_IS_SMALL(prev) && GLYPH_IS_SMALL(next)) ? GLYPH_SMALL_GAP : GLYPH_GAP;
}

/* Blit one glyph with its cell's left edge at x and its bottom row on the baseline. */
static void draw_glyph(uint8_t x, uint8_t code) {
    const oled_glyph_t g      = glyph_info(code);
    const uint8_t      stride = (uint8_t)((g.w + 7) / 8);
    const uint8_t      top    = (uint8_t)(GLYPH_BASELINE - g.h);
    for (uint8_t row = 0; row < g.h; row++) {
        for (uint8_t col = 0; col < g.w; col++) {
            uint8_t byte = pgm_read_byte(&oled_glyph_bits[g.offset + row * stride + col / 8]);
            if (byte & (0x80 >> (col % 8))) {
                oled_write_pixel((uint8_t)(x + g.xoff + col), (uint8_t)(top + row), true);
            }
        }
    }
}

/*
 * Format the running total into at most 7 glyph cells. The whole part is drawn
 * big; everything after the decimal point is drawn small (shown here after the
 * '|', which is not drawn):
 *   0 - 999        ->  437
 *   1k - 999k      ->  1.|234k   12.|345k   123.|45k
 *   1m and above   ->  1.|234m   12.|345m   123.|45m
 *
 * Below 100k / 100m that is exact to 1 press / 1,000 presses. From 100 upward
 * there is only room for two small decimals (exact to 10 / 10,000). The widest
 * case, 888.|88m, still fits the 108 px field. Values are truncated, never
 * rounded up, so the readout behaves like an odometer. Returns the number of glyphs written to out[].
 */
static uint8_t charcount_format(uint32_t v, uint8_t *out) {
    uint8_t n = 0;

    if (v < 1000UL) {
        if (v >= 100UL) out[n++] = (uint8_t)(v / 100UL % 10UL);
        if (v >= 10UL)  out[n++] = (uint8_t)(v / 10UL % 10UL);
        out[n++] = (uint8_t)(v % 10UL);
        return n;
    }

    uint8_t  suffix;
    uint32_t milli; /* the value rescaled into thousandths of the suffix unit */
    if (v < 1000000UL) {
        suffix = GLYPH_K;
        milli  = v;
    } else {
        suffix = GLYPH_M;
        milli  = v / 1000UL;
    }
    /* Clamp so a uint32 near its ceiling still fits the layout (tops out at 999.99m). */
    if (milli > 999999UL) {
        milli = 999999UL;
    }

    uint32_t whole = milli / 1000UL;
    uint16_t frac  = (uint16_t)(milli % 1000UL); /* three decimal places */

    if (whole >= 100UL) {
        out[n++] = (uint8_t)(whole / 100UL % 10UL);
        out[n++] = (uint8_t)(whole / 10UL % 10UL);
        out[n++] = (uint8_t)(whole % 10UL);
        out[n++] = GLYPH_DOT;
        out[n++] = GLYPH_SMALL(frac / 100U);
        out[n++] = GLYPH_SMALL(frac / 10U % 10U);
    } else {
        if (whole >= 10UL) out[n++] = (uint8_t)(whole / 10UL % 10UL);
        out[n++] = (uint8_t)(whole % 10UL);
        out[n++] = GLYPH_DOT;
        out[n++] = GLYPH_SMALL(frac / 100U);
        out[n++] = GLYPH_SMALL(frac / 10U % 10U);
        out[n++] = GLYPH_SMALL(frac % 10U);
    }
    out[n++] = suffix;
    return n;
}

static void draw_glyph_sequence(uint8_t x, const uint8_t *glyphs, uint8_t n) {
    for (uint8_t i = 0; i < n; i++) {
        if (i > 0) {
            x = (uint8_t)(x + glyph_gap(glyphs[i - 1], glyphs[i]));
        }
        draw_glyph(x, glyphs[i]);
        x = (uint8_t)(x + glyph_width(glyphs[i]));
    }
}

static uint16_t measure_glyph_sequence(const uint8_t *glyphs, uint8_t n) {
    uint16_t total_w = 0;
    for (uint8_t i = 0; i < n; i++) {
        total_w = (uint16_t)(total_w + glyph_width(glyphs[i]));
        if (i > 0) {
            total_w = (uint16_t)(total_w + glyph_gap(glyphs[i - 1], glyphs[i]));
        }
    }
    return total_w;
}

#ifdef RGB_MATRIX_ENABLE
/* Draw a compact brightness meter bar + 0..100 readout while in Color Mode. */
static void oled_draw_color_mode(uint8_t field_w) {
    const uint8_t bar_x = 2;
    const uint8_t bar_y = 10;
    const uint8_t bar_w = 50;
    const uint8_t bar_h = 12;

    uint8_t pct = (uint8_t)(((uint16_t)rgb_matrix_get_val() * 100U + (RGB_MATRIX_MAXIMUM_BRIGHTNESS / 2U)) / RGB_MATRIX_MAXIMUM_BRIGHTNESS);
    if (pct > 100U) {
        pct = 100U;
    }

    /* 1 px rectangular outline */
    for (uint8_t x = bar_x; x < bar_x + bar_w; x++) {
        oled_write_pixel(x, bar_y, true);
        oled_write_pixel(x, (uint8_t)(bar_y + bar_h - 1), true);
    }
    for (uint8_t y = bar_y; y < bar_y + bar_h; y++) {
        oled_write_pixel(bar_x, y, true);
        oled_write_pixel((uint8_t)(bar_x + bar_w - 1), y, true);
    }

    /* Proportional inner fill */
    uint8_t fill_w = (uint8_t)((uint16_t)pct * (bar_w - 4U) / 100U);
    for (uint8_t x = 0; x < fill_w; x++) {
        for (uint8_t y = (uint8_t)(bar_y + 2); y < (uint8_t)(bar_y + bar_h - 2); y++) {
            oled_write_pixel((uint8_t)(bar_x + 2 + x), y, true);
        }
    }

    uint8_t  glyphs[4];
    uint8_t  n       = charcount_format(pct, glyphs);
    uint16_t total_w = measure_glyph_sequence(glyphs, n);
    uint8_t  num_x0  = (uint8_t)(bar_x + bar_w + 4);
    uint8_t  num_w   = (uint8_t)(field_w - num_x0);
    uint8_t  x       = (total_w < num_w) ? (uint8_t)(num_x0 + (num_w - total_w) / 2) : num_x0;
    draw_glyph_sequence(x, glyphs, n);
}
#endif

bool oled_task_user(void) {
    oled_clear();

    /*
     * Landscape canvas: 128 w x 32 h.
     * The profile badge (tree) keeps its cell flush to the right edge, bottom row
     * level with the digits' bottom row; the number (or Color Mode meter) fills the rest.
     */
    const uint8_t icon_x  = 128 - ICON_W;
    const uint8_t icon_y  = GLYPH_BASELINE - ICON_H;
    const uint8_t field_w = icon_x - 4;

#ifdef RGB_MATRIX_ENABLE
    if (get_highest_layer(layer_state) == _COLOR) {
        oled_draw_color_mode(field_w);
    } else
#endif
    {
        uint8_t  glyphs[8];
        uint8_t  n       = charcount_format(charcount_total, glyphs);
        uint16_t total_w = measure_glyph_sequence(glyphs, n);
        uint8_t  x       = (total_w < field_w) ? (uint8_t)((field_w - total_w) / 2) : 0;
        draw_glyph_sequence(x, glyphs, n);
    }

    if (is_windows_profile_active()) {
        draw_profile_icon(icon_x, icon_y, icon_tree_win);
    } else {
        draw_profile_icon(icon_x, icon_y, icon_tree_mac);
    }

    return false;
}

#endif /* OLED_ENABLE */

/*
 * Tap a US-layout key as unshifted or Shift+key, stripping held Shift first so
 * layer/thumb shift does not force the shifted symbol every time (same fix as PLU_EQ).
 */
static void tap_us_key_shifted(uint16_t keycode) {
    if (mod_config(get_mods()) & MOD_MASK_SHIFT) {
        uint8_t mods = get_mods();
        del_mods(MOD_MASK_SHIFT);
        tap_code16(S(keycode));
        set_mods(mods);
    } else {
        tap_code16(keycode);
    }
}

bool process_record_user(uint16_t keycode, keyrecord_t *record) {
    if (!record->event.pressed) {
        return true;
    }

    /*
     * Count real key presses only. With ENCODER_MAP_ENABLE the knobs dispatch through
     * here too, but as ENCODER_CW/CCW_EVENT - IS_KEYEVENT() filters those out so
     * spinning the volume knob does not inflate the total.
     */
    if (IS_KEYEVENT(record->event)) {
        charcount_total++;
        charcount_last_key = timer_read32();
    }

    switch (keycode) {
        case PLU_EQ:
            tap_us_key_shifted(KC_EQL);
            return false;
        case LBR_BRC:
            tap_us_key_shifted(KC_LBRC);
            return false;
        case RBR_BRC:
            tap_us_key_shifted(KC_RBRC);
            return false;
        case ZOOM_IN:
            /*
             * The encoder's push switch is a normal matrix key. Send one complete
             * zoom shortcut per press instead of holding the modifiers while the
             * knob remains depressed. The Windows base-layer bit is split-synced,
             * so this also behaves correctly when the left half is not USB master.
             */
            if (is_windows_profile_active()) {
                tap_code16(C(KC_PLUS));
            } else {
                tap_code16(G(KC_PLUS));
            }
            return false;
        case ZOOM_OUT:
            /*
             * The nav overlay replaces ZOOM_IN with ZOOM_OUT at the same physical
             * encoder-switch position. Minus is already an unshifted key, so only
             * the operating system's Command/Ctrl modifier needs to be added.
             */
            if (is_windows_profile_active()) {
                tap_code16(C(KC_MINS));
            } else {
                tap_code16(G(KC_MINS));
            }
            return false;
        case CLR_EXIT:
            layer_off(_COLOR);
            return false;
#ifdef RGB_MATRIX_ENABLE
        case CLR_RESET:
            color_reset_active();
            return false;
        case CLR_TOGGLE:
            color_toggle_off();
            return false;
        case CLR_VAL_UP:
            color_step_val(COLOR_VAL_STEP);
            return false;
        case CLR_VAL_DN:
            color_step_val(-COLOR_VAL_STEP);
            return false;
        case CLR_HUE_UP:
            color_step_hue(COLOR_HUE_STEP);
            return false;
        case CLR_HUE_DN:
            color_step_hue(-COLOR_HUE_STEP);
            return false;
        case CLR_SAT_UP:
            color_step_sat(COLOR_SAT_STEP);
            return false;
        case CLR_SAT_DN:
            color_step_sat(-COLOR_SAT_STEP);
            return false;
        case CLR_V0 ... CLR_V5:
            color_set_brightness_step((uint8_t)(keycode - CLR_V0));
            return false;
        case CLR_SW00 ... CLR_SW19:
            color_select_swatch((uint8_t)(keycode - CLR_SW00));
            return false;
#endif
    }

    return true;
}

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
/*
 * Layer 0 (base) - from your screenshots
 * LEFT
 * Row0: Esc  1-5
 * Row1: Tab  Q W E R T
 * Row2: LCtl A S D F G           (Lcrl on screenshot = KC_LCTL)
 * Row3: LSft Z X C V B           inner tall: mute
 * Thumbs horizontal (outer→inner): Cmd  Alt  Ctrl  Alt  ·  tall Space (matrix order below)
 *
 * BETWEEN HALVES row4: left encoder press = page zoom in;
 *                      right encoder press = media play/pause
 *
 * RIGHT
 * Row0 (number row above home): 6-0 + KC_GRV (tilde/~ key legend)
 * Row1: Y U I O P KC_BSLS
 * Row3: H J K L ; '
 * Row4: VOLU vertical inner | N M , . / RSft
 * Thumbs tall Enter · BSPC MO(1) ___ RCTL
 * - `MO(_NAV_SYM)` = hold for layer 1, release to return to base
 * - no toggles (`TG`/`TO`) so accidental persistent layer lock is removed
 */
[_BASE] = LAYOUT(
    KC_ESC,   KC_1, KC_2, KC_3, KC_4, KC_5,                                KC_6, KC_7, KC_8,    KC_9, KC_0,    KC_GRV,
    KC_TAB,   KC_Q, KC_W, KC_E, KC_R, KC_T,                                KC_Y, KC_U, KC_I,    KC_O, KC_P,    KC_BSLS,
    KC_LCTL, KC_A, KC_S, KC_D, KC_F, KC_G,                                KC_H, KC_J, KC_K,    KC_L, KC_SCLN, KC_QUOT,
    KC_LSFT,  KC_Z, KC_X, KC_C, KC_V, KC_B, ZOOM_IN, KC_MPLY,              KC_N, KC_M, KC_COMM, KC_DOT, KC_SLSH, KC_RSFT,
              KC_LCTL, KC_LALT, KC_LGUI, MO(_NAV_SYM), KC_SPC,                  KC_ENT, KC_BSPC, KC_LALT, KC_LGUI, KC_RCTL
),

/*
 * Windows profile — same as _BASE except left thumb outer/inner swap:
 * Mac thumb order (outer→inner): Ctrl  Alt  Gui  |  Win: Gui  Alt  Ctrl
 * So copy/paste on Windows uses Ctrl on the thumb where Mac used Gui.
 */
[_BASE_WIN] = LAYOUT(
    KC_ESC,   KC_1, KC_2, KC_3, KC_4, KC_5,                                KC_6, KC_7, KC_8,    KC_9, KC_0,    KC_GRV,
    KC_TAB,   KC_Q, KC_W, KC_E, KC_R, KC_T,                                KC_Y, KC_U, KC_I,    KC_O, KC_P,    KC_BSLS,
    KC_LCTL, KC_A, KC_S, KC_D, KC_F, KC_G,                                KC_H, KC_J, KC_K,    KC_L, KC_SCLN, KC_QUOT,
    KC_LSFT,  KC_Z, KC_X, KC_C, KC_V, KC_B, ZOOM_IN, KC_MPLY,              KC_N, KC_M, KC_COMM, KC_DOT, KC_SLSH, KC_RSFT,
              KC_LGUI, KC_LALT, KC_LCTL, MO(_NAV_SYM_WIN), KC_SPC,                  KC_ENT, KC_BSPC, KC_LALT, KC_LGUI, KC_RCTL
),

/*
 * Mac / Linux nav overlay (_NAV_SYM):
 * - TG(_BASE_WIN) top-left toggles the Windows profile (tap while holding nav).
 * - TG(_COLOR) on C enters Color Switcher mode for the active profile.
 * - Pressing the left encoder while nav is held zooms the page out.
 * - F1–F10 on left rows 0–1 (1–5 and Q–T); arrows on right hand only (I/J/K/L).
 * - Homerow LALT on A/S so Option+arrows still work when combined with arrow keys.
 * - -/+ shifted one right to ; and ' (KC_MINS / PLU_EQ).
 * KC_NO everywhere else so accidental keys do nothing.
 */
[_NAV_SYM] = LAYOUT(
    TG(_BASE_WIN), KC_F1, KC_F2, KC_F3, KC_F4, KC_F5,               KC_NO, KC_NO, KC_NO, LBR_BRC, RBR_BRC, KC_NO,
    KC_NO, KC_F6, KC_F7, KC_F8, KC_F9, KC_F10,                      KC_NO, KC_NO, KC_UP,   KC_NO,   KC_NO,   KC_NO,
    KC_LALT, KC_LALT, KC_NO, KC_NO, KC_NO, KC_NO,                   KC_NO, KC_LEFT, KC_DOWN, KC_RGHT, KC_MINS, PLU_EQ,
    KC_LSFT, KC_NO, KC_NO, TG(_COLOR), KC_NO, KC_NO, ZOOM_OUT,      KC_MPLY, KC_NO,   KC_NO,    KC_NO,   KC_NO,   KC_NO,   KC_NO,
           KC_NO, KC_NO, KC_LGUI, KC_NO, KC_SPC,                    KC_LALT, KC_BSPC, KC_NO, KC_NO, KC_NO
),

/*
 * Windows nav overlay (_NAV_SYM_WIN):
 * - Same layout as _NAV_SYM, but LCTL replaces LALT so Ctrl+arrows match Windows
 *   word/paragraph navigation (same finger positions as Mac Option+arrows).
 * - TG(_COLOR) on C enters Color Switcher mode for the active profile.
 * - Pressing the left encoder while nav is held zooms the page out.
 * - F1–F10 on left rows 0–1 (1–5 and Q–T); F11 on `; Tab → F12.
 * - Arrows on right hand only (I/J/K/L); H → Ctrl+Alt+Del.
 * - -/+ shifted one right to ; and ' (KC_MINS / PLU_EQ).
 * - TG(_BASE_WIN) top-left switches back to Mac/Linux profile.
 */
[_NAV_SYM_WIN] = LAYOUT(
    TG(_BASE_WIN), KC_F1, KC_F2, KC_F3, KC_F4, KC_F5,               KC_NO, KC_NO, KC_NO, LBR_BRC, RBR_BRC, KC_F11,
    KC_TAB, KC_F6, KC_F7, KC_F8, KC_F9, KC_F10,                    C(A(KC_DEL)), KC_NO, KC_UP,   KC_NO,   KC_NO,   KC_F12,
    KC_LCTL, KC_LCTL, KC_NO, KC_NO, KC_NO, KC_NO,                   KC_NO, KC_LEFT, KC_DOWN, KC_RGHT, KC_MINS, PLU_EQ,
    KC_LSFT, KC_NO, KC_NO, TG(_COLOR), KC_NO, KC_NO, ZOOM_OUT,      KC_MPLY, KC_NO,   KC_NO,    KC_NO,   KC_NO,   KC_NO,   KC_NO,
           KC_NO, KC_NO, KC_LCTL, KC_NO, KC_SPC,                    KC_LCTL, KC_BSPC, KC_NO, KC_NO, KC_NO
),

/*
 * Color switcher mode (_COLOR):
 * Enter from either profile via Hold Nav + Tap C (TG(_COLOR)).
 * Exit with Esc, Space, Enter, or the Nav thumb key (saves changes to EEPROM).
 *
 * LEFT HALF (20 Color Swatches + Profile Controls):
 *   Col 0:        Esc = Exit | Tab = Switch Mac/Win | LCtl = Reset Default | LSft = Off/On
 *   Row 0 (1-5):  Red, Coral, Orange, Amber, Yellow
 *   Row 1 (Q-T):  Lime, Green, Mint, Neon Cyan (Mac def), Sky Blue
 *   Row 2 (A-G):  Royal Blue, Indigo, Amethyst (Win def), Magenta, Hot Pink
 *   Row 3 (Z-B):  Warm White, Pure White, Ice Blue, Lavender, Rose
 *   Left knob:    Turn = Hue -/+  |  Press = Reset Default
 *
 * RIGHT HALF (Live Preview + Dimmer & Fine Tuning):
 *   Row 0 (6-`):  6 direct brightness levels: Off (0%), 20%, 40%, 60%, 80%, 100%
 *   I / K:        Brightness Up / Down
 *   J / L:        Hue - / +
 *   U / O:        Saturation - / + (pastel <-> vivid)
 *   Right knob:   Turn = Brightness Up/Down  |  Press = Off/On
 */
[_COLOR] = LAYOUT(
    CLR_EXIT,      CLR_SW00, CLR_SW01, CLR_SW02, CLR_SW03, CLR_SW04,           CLR_V0,   CLR_V1,     CLR_V2,     CLR_V3,     CLR_V4,   CLR_V5,
    TG(_BASE_WIN), CLR_SW05, CLR_SW06, CLR_SW07, CLR_SW08, CLR_SW09,           KC_NO,    CLR_SAT_DN, CLR_VAL_UP, CLR_SAT_UP, KC_NO,    KC_NO,
    CLR_RESET,     CLR_SW10, CLR_SW11, CLR_SW12, CLR_SW13, CLR_SW14,           KC_NO,    CLR_HUE_DN, CLR_VAL_DN, CLR_HUE_UP, KC_NO,    KC_NO,
    CLR_TOGGLE,    CLR_SW15, CLR_SW16, CLR_SW17, CLR_SW18, CLR_SW19, CLR_RESET, CLR_TOGGLE, KC_NO,   KC_NO,      KC_NO,      KC_NO,    KC_NO,    KC_NO,
                   KC_NO,    KC_NO,    KC_NO,    CLR_EXIT, CLR_EXIT,           CLR_EXIT, KC_NO,      KC_NO,      KC_NO,      KC_NO
)
};

#if defined(ENCODER_MAP_ENABLE)
/*
 * Encoder 0 is the left knob and sends horizontal mouse-wheel movement. Most
 * browsers, editors, and other scrollable views interpret this as side-to-side
 * scrolling without requiring Shift to be held.
 *
 * Encoder 1 is the right knob and controls system volume.
 * ENCODER_CCW_CW(ccw, cw) lists the counter-clockwise action first. Both pairs
 * intentionally look reversed from the usual logical order because these
 * physical encoders are mounted with the opposite rotational orientation.
 * In _COLOR mode, the left knob tunes hue and the right knob dims/brightens.
 */
const uint16_t PROGMEM encoder_map[][NUM_ENCODERS][NUM_DIRECTIONS] = {
    [_BASE]        = { ENCODER_CCW_CW(MS_WHLR, MS_WHLL), ENCODER_CCW_CW(KC_VOLU, KC_VOLD) },
    [_BASE_WIN]    = { ENCODER_CCW_CW(MS_WHLR, MS_WHLL), ENCODER_CCW_CW(KC_VOLU, KC_VOLD) },
    [_NAV_SYM]     = { ENCODER_CCW_CW(MS_WHLR, MS_WHLL), ENCODER_CCW_CW(KC_VOLU, KC_VOLD) },
    [_NAV_SYM_WIN] = { ENCODER_CCW_CW(MS_WHLR, MS_WHLL), ENCODER_CCW_CW(KC_VOLU, KC_VOLD) },
    [_COLOR]       = { ENCODER_CCW_CW(CLR_HUE_UP, CLR_HUE_DN), ENCODER_CCW_CW(CLR_VAL_UP, CLR_VAL_DN) },
};
#endif

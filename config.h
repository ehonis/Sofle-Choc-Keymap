/* Sofle Choc — handedness / split tuning for this keymap.
 *
 * RGB caps were very low (38) when this ran on AVR Pro Micro + OLED to avoid brownout reboots.
 * On RP2040 there is much more headroom — brightness is raised toward stock levels below.
 * If the board ever resets under full white + OLED, nudge RGB_MATRIX_MAXIMUM_BRIGHTNESS down.
 */
#pragma once

#define SPLIT_USB_DETECT
/*
 * EE_HANDS — identical PCBs; each half must know if it is left or right.
 *
 * AVR Pro Micro / Caterina (personal keyboard, TRRS unplugged):
 *   Left half:  ./sofle flash:left
 *   Right half: ./sofle flash:right
 * These use QMK's avrdude-split-left/right targets to store handedness in EEPROM.
 * A plain `qmk flash` does not assign the side; if both halves identify as left,
 * both physical encoders are reported as encoder 0 and receive the left mapping.
 *
 * RP2040 (UF2): `sofle flash:work` builds and flashes both halves in order. By hand,
 * flash EACH half with a different bootloader target (TRRS unplugged):
 *   Left half:  qmk flash -kb sofle_choc -km ethan_keymap -bl uf2-split-left
 *   Right half: qmk flash -kb sofle_choc -km ethan_keymap -bl uf2-split-right
 * (CONVERT_TO in rules.mk is picked up automatically.)
 *
 * Dragging the same .uf2 onto both halves leaves handedness wrong → keys feel swapped.
 * If hands are still reversed, you flashed the wrong side with left/right — swap the commands.
 */
#define EE_HANDS
#define RGB_MATRIX_SLEEP
#define SPLIT_TRANSPORT_MIRROR

/*
 * Lifetime keypress counter, active profile, and per-profile RGB colors.
 *
 * EECONFIG_USER_DATA_SIZE reserves user EEPROM bytes so everything survives unplugging.
 * Layout (see offsets in keymap.c):
 *   bytes 0-3   uint32_t  lifetime keypress total
 *   byte  4     uint8_t   1 = Windows profile, 0 = Mac
 *   bytes 5-7   hsv_t     Mac profile color     {h, s, v}
 *   bytes 8-10  hsv_t     Windows profile color {h, s, v}
 *
 * Upgrading from the previous 5-byte block migrates the stored counter and profile
 * automatically inside eeconfig_init_user_datablock().
 *
 * Only the USB master runs process_record_user(), so it owns the count. The slave half
 * needs the value for its own OLED, which is what the CHARCOUNT_SYNC split RPC carries.
 */
#define EECONFIG_USER_DATA_SIZE 11
#define SPLIT_TRANSACTION_IDS_USER CHARCOUNT_SYNC

/* Not used in this keymap; saves AVR flash. */
#define NO_ACTION_ONESHOT

/* Keep Mac/Win base layer and nav overlay identical on both halves. */
#define SPLIT_LAYER_STATE_ENABLE

/*
 * OLED pulls meaningful current at default “255” brightness. QMK defaults to 255 unless overridden;
 * 255 is brightest; lowering this saves a little panel current — change this if readability suffers.
 */
#define OLED_BRIGHTNESS 68

/* Slightly slower refresh on splits — tiny savings vs hammering I2C every 50 ms on both halves. */
#define OLED_UPDATE_INTERVAL 80

/*
 * Per-key RGB ceiling and default brightness (0–255).
 * Pro Micro (AVR) + OLED + 58 LEDs can brown out at full power, so AVR uses a safer cap
 * and default; RP2040 has plenty of power headroom. Both can still be dimmed or turned
 * off per profile in Color Mode.
 */
#ifdef __AVR__
#    define RGB_MATRIX_MAXIMUM_BRIGHTNESS 120
#    define RGB_MATRIX_DEFAULT_VAL 64
#else
#    define RGB_MATRIX_MAXIMUM_BRIGHTNESS 200
#    define RGB_MATRIX_DEFAULT_VAL 200
#endif

/*
 * Disable the 29 stock RGB Matrix animations enabled by sofle_choc/keyboard.json.
 * This keymap renders solid per-profile colors (plus per-key indicators in Color Mode),
 * and dropping the unused animations reclaims several kilobytes of flash on AVR.
 */
#undef ENABLE_RGB_MATRIX_ALPHAS_MODS
#undef ENABLE_RGB_MATRIX_GRADIENT_UP_DOWN
#undef ENABLE_RGB_MATRIX_GRADIENT_LEFT_RIGHT
#undef ENABLE_RGB_MATRIX_BREATHING
#undef ENABLE_RGB_MATRIX_BAND_SAT
#undef ENABLE_RGB_MATRIX_BAND_VAL
#undef ENABLE_RGB_MATRIX_BAND_PINWHEEL_SAT
#undef ENABLE_RGB_MATRIX_BAND_PINWHEEL_VAL
#undef ENABLE_RGB_MATRIX_BAND_SPIRAL_SAT
#undef ENABLE_RGB_MATRIX_BAND_SPIRAL_VAL
#undef ENABLE_RGB_MATRIX_CYCLE_ALL
#undef ENABLE_RGB_MATRIX_CYCLE_LEFT_RIGHT
#undef ENABLE_RGB_MATRIX_CYCLE_UP_DOWN
#undef ENABLE_RGB_MATRIX_CYCLE_OUT_IN
#undef ENABLE_RGB_MATRIX_CYCLE_OUT_IN_DUAL
#undef ENABLE_RGB_MATRIX_RAINBOW_MOVING_CHEVRON
#undef ENABLE_RGB_MATRIX_CYCLE_PINWHEEL
#undef ENABLE_RGB_MATRIX_CYCLE_SPIRAL
#undef ENABLE_RGB_MATRIX_DUAL_BEACON
#undef ENABLE_RGB_MATRIX_RAINBOW_BEACON
#undef ENABLE_RGB_MATRIX_RAINBOW_PINWHEELS
#undef ENABLE_RGB_MATRIX_RAINDROPS
#undef ENABLE_RGB_MATRIX_JELLYBEAN_RAINDROPS
#undef ENABLE_RGB_MATRIX_HUE_BREATHING
#undef ENABLE_RGB_MATRIX_HUE_PENDULUM
#undef ENABLE_RGB_MATRIX_HUE_WAVE
#undef ENABLE_RGB_MATRIX_PIXEL_FRACTAL
#undef ENABLE_RGB_MATRIX_PIXEL_FLOW
#undef ENABLE_RGB_MATRIX_PIXEL_RAIN

/*
 * “Clear EEPROM” (QMK Toolbox, etc.) does not mean “reset LEDs to off” — it wipes stored settings, then
 * on the next boot QMK re-seeds RGB from compile-time defaults. This keymap forces SOLID_COLOR.
 */
#define RGB_MATRIX_DEFAULT_MODE RGB_MATRIX_SOLID_COLOR

#ifndef __HID_H__
#define __HID_H__

#include <stdint.h>
#include <stdbool.h>

/// Modifier bits of the input report's first byte
#define HID_MOD_NONE        0x00
#define HID_MOD_LEFT_CTRL   0x01
#define HID_MOD_LEFT_SHIFT  0x02
#define HID_MOD_LEFT_ALT    0x04
#define HID_MOD_LEFT_GUI    0x08
#define HID_MOD_RIGHT_CTRL  0x10
#define HID_MOD_RIGHT_SHIFT 0x20
#define HID_MOD_RIGHT_ALT   0x40
#define HID_MOD_RIGHT_GUI   0x80

/// Usage IDs of the keyboard page, for the keys that are not printable and so
/// have no ASCII character to look up
#define HID_KEY_ENTER       0x28
#define HID_KEY_ESC         0x29
#define HID_KEY_BACKSPACE   0x2A
#define HID_KEY_TAB         0x2B
#define HID_KEY_SPACE       0x2C
#define HID_KEY_CAPS_LOCK   0x39
#define HID_KEY_RIGHT       0x4F
#define HID_KEY_LEFT        0x50
#define HID_KEY_DOWN        0x51
#define HID_KEY_UP          0x52

/// How many reports may be waiting to go out. A keystroke is two, and the
/// queue drains one per connection event.
#define HID_QUEUE_LEN 16

/**
 * Queue an input report
 *
 * The report is sent on a later connection event, so this returns before the
 * host has seen it.
 *
 * @param mods modifier bits
 * @param keys up to six usage IDs of keys held down, or NULL for none
 * @param n_keys how many of keys are given
 * @return true if there was room in the queue
 */
bool hid_report(uint8_t mods, const uint8_t *keys, uint8_t n_keys);

/**
 * Queue a press and release of one key
 *
 * @param mods modifier bits held while the key is down
 * @param key usage ID of the key
 * @return true if there was room for both reports
 */
bool hid_tap(uint8_t mods, uint8_t key);

/**
 * Type a string
 *
 * The string is longer than the queue holds, more often than not, so it is
 * fed in as reports go out. That means it is read long after this returns and
 * so has to outlive the typing; a string literal does.
 *
 * Printable ASCII only; anything else is skipped, except for a newline, which
 * is typed as enter.
 *
 * @param s the string to type
 * @return true unless a string is already being typed
 */
bool hid_type(const char *s);

/**
 * Hand the next queued report to the stack
 *
 * Call from the main loop. Does nothing while the host is not subscribed to
 * the input report, and drops anything queued when it unsubscribes.
 */
void hid_poll();

/**
 * Discard anything queued but not yet sent
 */
void hid_flush();

#endif

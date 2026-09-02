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

/// Usage IDs of the consumer page, the media and volume keys. One at a time:
/// a consumer report holds a single usage.
#define HID_CC_NONE         0x0000
#define HID_CC_PLAY_PAUSE   0x00CD
#define HID_CC_SCAN_NEXT    0x00B5
#define HID_CC_SCAN_PREV    0x00B6
#define HID_CC_STOP         0x00B7
#define HID_CC_MUTE         0x00E2
#define HID_CC_VOLUME_UP    0x00E9
#define HID_CC_VOLUME_DOWN  0x00EA
#define HID_CC_BRIGHT_UP    0x006F
#define HID_CC_BRIGHT_DOWN  0x0070

#define HID_CC_BROWSER_SEARCH       (0x0221)  // AC Search
#define HID_CC_BROWSER_HOME         (0x0223)  // AC Home
#define HID_CC_BROWSER_BACK         (0x0224)  // AC Back
#define HID_CC_BROWSER_FORWARD      (0x0225)  // AC Forward
#define HID_CC_BROWSER_STOP         (0x0226)  // AC Stop
#define HID_CC_BROWSER_REFRESH      (0x0227)  // AC Refresh
#define HID_CC_BROWSER_BOOKMARKS    (0x022A)  // AC Bookmarks / Favorites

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
 * Queue a consumer control report
 *
 * The consumer control is a separate report from the keyboard, with its own
 * characteristic, so a host may be subscribed to one and not the other.
 *
 * @param usage a usage ID of the consumer page, or HID_CC_NONE to release
 * @return true if there was room in the queue
 */
bool hid_consumer(uint16_t usage);

/**
 * Queue a press and release of one consumer control key
 *
 * @param usage a usage ID of the consumer page
 * @return true if there was room for both reports
 */
bool hid_consumer_tap(uint16_t usage);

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

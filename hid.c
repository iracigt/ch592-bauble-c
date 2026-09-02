#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "gatt.h"
#include "hid.h"

/// Modifiers, reserved, six keycodes
#define KEYBOARD_REPORT_LEN 8

/// One 16-bit usage
#define CONSUMER_REPORT_LEN 2

/// What is left of the string being typed, or NULL. The queue holds two
/// reports per keystroke, so a string of any length has to be fed into it as
/// room frees up rather than all at once.
static const char *pending;

/// A report waiting to go out, along with the characteristic it belongs to,
/// since the keyboard and the consumer control have one each
typedef struct {
    uint16_t handle;
    uint8_t len;
    uint8_t data[KEYBOARD_REPORT_LEN];
} report_t;

/// Reports waiting for a connection event, oldest first
static report_t queue[HID_QUEUE_LEN];
static uint8_t q_head = 0;  ///< next report to send
static uint8_t q_tail = 0;  ///< where the next report is put
static uint8_t q_count = 0;

/// Put a report at the back of the queue, zero padded to its length
static bool enqueue(uint16_t handle, uint8_t len, const uint8_t *data, uint8_t n) {
    if(q_count == HID_QUEUE_LEN) return false;
    if(n > len) n = len;

    report_t *r = &queue[q_tail];
    r->handle = handle;
    r->len = len;
    memset(r->data, 0, len);
    if(data) memcpy(r->data, data, n);

    q_tail = (q_tail + 1) % HID_QUEUE_LEN;
    q_count++;
    return true;
}

/// The usage ID of a printable character, with bit 7 set if it is typed with
/// shift held. Zero for anything the keyboard cannot produce.
static uint8_t key_for_char(char c) {
    if(c >= 'a' && c <= 'z') return 0x04 + (c - 'a');
    if(c >= 'A' && c <= 'Z') return 0x80 | (0x04 + (c - 'A'));
    if(c >= '1' && c <= '9') return 0x1E + (c - '1');
    if(c == '0') return 0x27;

    switch(c) {
        case ' ':  return HID_KEY_SPACE;
        case '\n': return HID_KEY_ENTER;
        case '\t': return HID_KEY_TAB;

        case '!': return 0x80 | 0x1E;
        case '@': return 0x80 | 0x1F;
        case '#': return 0x80 | 0x20;
        case '$': return 0x80 | 0x21;
        case '%': return 0x80 | 0x22;
        case '^': return 0x80 | 0x23;
        case '&': return 0x80 | 0x24;
        case '*': return 0x80 | 0x25;
        case '(': return 0x80 | 0x26;
        case ')': return 0x80 | 0x27;

        case '-':  return 0x2D;
        case '_':  return 0x80 | 0x2D;
        case '=':  return 0x2E;
        case '+':  return 0x80 | 0x2E;
        case '[':  return 0x2F;
        case '{':  return 0x80 | 0x2F;
        case ']':  return 0x30;
        case '}':  return 0x80 | 0x30;
        case '\\': return 0x31;
        case '|':  return 0x80 | 0x31;
        case ';':  return 0x33;
        case ':':  return 0x80 | 0x33;
        case '\'': return 0x34;
        case '"':  return 0x80 | 0x34;
        case '`':  return 0x35;
        case '~':  return 0x80 | 0x35;
        case ',':  return 0x36;
        case '<':  return 0x80 | 0x36;
        case '.':  return 0x37;
        case '>':  return 0x80 | 0x37;
        case '/':  return 0x38;
        case '?':  return 0x80 | 0x38;

        default: return 0;
    }
}

bool hid_report(uint8_t mods, const uint8_t *keys, uint8_t n_keys) {
    if(n_keys > 6) n_keys = 6;

    uint8_t report[KEYBOARD_REPORT_LEN] = { mods, 0 };
    if(keys) memcpy(&report[2], keys, n_keys);

    return enqueue(GATT_HANDLE_REPORT_IN, KEYBOARD_REPORT_LEN,
                   report, KEYBOARD_REPORT_LEN);
}

bool hid_consumer(uint16_t usage) {
    uint8_t report[CONSUMER_REPORT_LEN] = { usage & 0xff, usage >> 8 };
    return enqueue(GATT_HANDLE_REPORT_CC, CONSUMER_REPORT_LEN,
                   report, CONSUMER_REPORT_LEN);
}

bool hid_consumer_tap(uint16_t usage) {
    // Both halves have to fit, or the host is left holding the key down
    if(q_count + 2 > HID_QUEUE_LEN) return false;

    hid_consumer(usage);
    hid_consumer(HID_CC_NONE);
    return true;
}

bool hid_tap(uint8_t mods, uint8_t key) {
    // Both halves have to fit, or the host is left holding the key down
    if(q_count + 2 > HID_QUEUE_LEN) return false;

    hid_report(mods, &key, 1);
    hid_report(0, NULL, 0);
    return true;
}

/// Queue as many of the pending keystrokes as there is room for
static void fill_from_pending() {
    if(!pending) return;

    for(; *pending; pending++) {
        uint8_t k = key_for_char(*pending);
        if(!k) continue;

        uint8_t mods = (k & 0x80) ? HID_MOD_LEFT_SHIFT : 0;
        if(!hid_tap(mods, k & 0x7f)) return; // no room; the rest waits
    }
    pending = NULL;
}

bool hid_type(const char *s) {
    if(pending) return false;
    pending = s;
    fill_from_pending();
    return true;
}

void hid_poll() {
    // Reports are only meaningful to a host that asked for them
    if(!gatt_notify_enabled(GATT_HANDLE_REPORT_IN) &&
       !gatt_notify_enabled(GATT_HANDLE_REPORT_CC)) {
        hid_flush();
        return;
    }

    fill_from_pending();
    if(q_count == 0) return;

    // A host may subscribe to one report and not the other; anything it is
    // not listening to is dropped rather than left to block the queue
    const report_t *r = &queue[q_head];
    if(gatt_notify_enabled(r->handle)) {
        if(!gatt_write(r->handle, r->data, r->len)) return;
        if(!gatt_notify(r->handle)) return; // radio busy, try later
    }

    q_head = (q_head + 1) % HID_QUEUE_LEN;
    q_count--;
}

void hid_flush() {
    q_head = q_tail = q_count = 0;
    pending = NULL;
}

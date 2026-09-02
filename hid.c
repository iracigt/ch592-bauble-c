#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "gatt.h"
#include "hid.h"

#define REPORT_LEN 8

/// What is left of the string being typed, or NULL. The queue holds two
/// reports per keystroke, so a string of any length has to be fed into it as
/// room frees up rather than all at once.
static const char *pending;

/// Reports waiting for a connection event, oldest first
static uint8_t queue[HID_QUEUE_LEN][REPORT_LEN];
static uint8_t q_head = 0;  ///< next report to send
static uint8_t q_tail = 0;  ///< where the next report is put
static uint8_t q_count = 0;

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
    if(q_count == HID_QUEUE_LEN) return false;
    if(n_keys > 6) n_keys = 6;

    uint8_t *r = queue[q_tail];
    memset(r, 0, REPORT_LEN);
    r[0] = mods;
    if(keys) memcpy(&r[2], keys, n_keys);

    q_tail = (q_tail + 1) % HID_QUEUE_LEN;
    q_count++;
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
    if(!gatt_notify_enabled(GATT_HANDLE_REPORT_IN)) {
        hid_flush();
        return;
    }

    fill_from_pending();
    if(q_count == 0) return;

    if(!gatt_write(GATT_HANDLE_REPORT_IN, queue[q_head], REPORT_LEN)) return;
    if(!gatt_notify(GATT_HANDLE_REPORT_IN)) return; // radio busy, try later

    q_head = (q_head + 1) % HID_QUEUE_LEN;
    q_count--;
}

void hid_flush() {
    q_head = q_tail = q_count = 0;
    pending = NULL;
}

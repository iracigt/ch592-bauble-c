#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "ble.h"
#include "gatt.h"

/// An attribute of the database. Only 16-bit UUIDs are supported, which is
/// enough for the standard types and for a 16-bit vendor service.
typedef struct {
    uint16_t handle;
    uint16_t type;          ///< UUID of the attribute itself
    const uint8_t *value;
    uint8_t len;
    bool writable;
    /// Client configuration of the characteristic this is the value of, or
    /// NULL for anything a client cannot subscribe to
    uint8_t *cccd;
} gatt_attr_t;

/* --- Attribute values --- */

static const uint8_t val_gap_service[]  = { 0x00, 0x18 };
static const uint8_t val_gatt_service[] = { 0x01, 0x18 };
static const uint8_t val_dis_service[]  = { 0x0A, 0x18 };
static const uint8_t val_bas_service[]  = { 0x0F, 0x18 };
static const uint8_t val_hid_service[]  = { 0x12, 0x18 };

/// Characteristic declarations: properties, value handle, value UUID
static const uint8_t val_name_decl[] = { GATT_PROP_READ, 0x03, 0x00, 0x00, 0x2A };
static const uint8_t val_appearance_decl[] = { GATT_PROP_READ, 0x05, 0x00, 0x01, 0x2A };
static const uint8_t val_pnp_decl[] = { GATT_PROP_READ, 0x09, 0x00, 0x50, 0x2A };
static const uint8_t val_manuf_decl[] = { GATT_PROP_READ, 0x0B, 0x00, 0x29, 0x2A };
static const uint8_t val_batt_decl[] = {
    GATT_PROP_READ | GATT_PROP_NOTIFY, 0x0E, 0x00, 0x19, 0x2A
};
static const uint8_t val_hid_info_decl[] = { GATT_PROP_READ, 0x12, 0x00, 0x4A, 0x2A };
static const uint8_t val_report_map_decl[] = { GATT_PROP_READ, 0x14, 0x00, 0x4B, 0x2A };
static const uint8_t val_hid_cp_decl[] = { GATT_PROP_WRITE_NO_RSP, 0x16, 0x00, 0x4C, 0x2A };
static const uint8_t val_proto_mode_decl[] = {
    GATT_PROP_READ | GATT_PROP_WRITE_NO_RSP, 0x18, 0x00, 0x4E, 0x2A
};
static const uint8_t val_report_in_decl[] = {
    GATT_PROP_READ | GATT_PROP_NOTIFY, 0x1A, 0x00, 0x4D, 0x2A
};
static const uint8_t val_report_out_decl[] = {
    GATT_PROP_READ | GATT_PROP_WRITE | GATT_PROP_WRITE_NO_RSP, 0x1E, 0x00, 0x4D, 0x2A
};
static const uint8_t val_report_cc_decl[] = {
    GATT_PROP_READ | GATT_PROP_NOTIFY, 0x21, 0x00, 0x4D, 0x2A
};

static const uint8_t val_name[] = { 'b', 'a', 'u', 'b', 'l', 'e' };

/// HID Keyboard, which is what tells a host to expect a keyboard
static const uint8_t val_appearance[] = { 0xC1, 0x03 };

/// Vendor ID source (2, USB-IF), vendor, product, version. The vendor and
/// product are placeholders, but a host wants the field to exist.
static const uint8_t val_pnp[] = { 0x02, 0xFF, 0xFF, 0x01, 0x00, 0x01, 0x00 };
static const uint8_t val_manuf[] = { 'b', 'a', 'u', 'b', 'l', 'e' };

/// bcdHID 1.11, country code 0 (not localized), NormallyConnectable
static const uint8_t val_hid_info[] = { 0x11, 0x01, 0x00, 0x02 };

/// Two top level collections, so every report carries an ID: a plain keyboard
/// as report 1, being eight modifier bits, a reserved byte, five LED output
/// bits with three bits of padding, and six keycodes; and a consumer control
/// as report 2, one 16-bit usage at a time for keys like volume up. The IDs
/// appear here and in the report reference descriptors below, but not in the
/// reports themselves: over GATT each report has its own characteristic.
static const uint8_t val_report_map[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x06,        // Usage (Keyboard)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x05, 0x07,        //   Usage Page (Keyboard)
    0x19, 0xE0,        //   Usage Minimum (Left Control)
    0x29, 0xE7,        //   Usage Maximum (Right GUI)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x01,        //   Logical Maximum (1)
    0x75, 0x01,        //   Report Size (1)
    0x95, 0x08,        //   Report Count (8)
    0x81, 0x02,        //   Input (Data, Variable, Absolute) - modifiers
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x08,        //   Report Size (8)
    0x81, 0x03,        //   Input (Constant) - reserved byte
    0x95, 0x05,        //   Report Count (5)
    0x75, 0x01,        //   Report Size (1)
    0x05, 0x08,        //   Usage Page (LEDs)
    0x19, 0x01,        //   Usage Minimum (Num Lock)
    0x29, 0x05,        //   Usage Maximum (Kana)
    0x91, 0x02,        //   Output (Data, Variable, Absolute) - LEDs
    0x95, 0x01,        //   Report Count (1)
    0x75, 0x03,        //   Report Size (3)
    0x91, 0x03,        //   Output (Constant) - LED padding
    0x95, 0x06,        //   Report Count (6)
    0x75, 0x08,        //   Report Size (8)
    0x15, 0x00,        //   Logical Minimum (0)
    0x25, 0x65,        //   Logical Maximum (101)
    0x05, 0x07,        //   Usage Page (Keyboard)
    0x19, 0x00,        //   Usage Minimum (0)
    0x29, 0x65,        //   Usage Maximum (101)
    0x81, 0x00,        //   Input (Data, Array) - keycodes
    0xC0,              // End Collection

    0x05, 0x0C,        // Usage Page (Consumer)
    0x09, 0x01,        // Usage (Consumer Control)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x02,        //   Report ID (2)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
    0x19, 0x00,        //   Usage Minimum (0)
    0x2A, 0xFF, 0x03,  //   Usage Maximum (1023)
    0x75, 0x10,        //   Report Size (16)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x00,        //   Input (Data, Array) - one usage held down
    0xC0,              // End Collection
};

/// Report reference descriptors: report ID then type (1 input, 2 output)
static const uint8_t val_report_in_ref[] = { 0x01, 0x01 };
static const uint8_t val_report_out_ref[] = { 0x01, 0x02 };
static const uint8_t val_report_cc_ref[] = { 0x02, 0x01 };

/* Values a client can change, and the client configurations */

static uint8_t val_batt_level[1] = { 100 };
static uint8_t val_batt_cccd[2] = { 0, 0 };

/// Suspend (0) or exit suspend (1). Accepted and otherwise ignored.
static uint8_t val_hid_cp[1] = { 0 };

/// Report protocol mode, the only mode we implement. A host that writes boot
/// mode here is not refused, but the value is put back on the next read.
static uint8_t val_proto_mode[1] = { 1 };

/// Modifiers, reserved, six keycodes
static uint8_t val_report_in[8] = { 0 };
static uint8_t val_report_in_cccd[2] = { 0, 0 };

/// The host's LED state
static uint8_t val_report_out[1] = { 0 };

/// The consumer usage held down, little endian, or zero for none
static uint8_t val_report_cc[2] = { 0 };
static uint8_t val_report_cc_cccd[2] = { 0, 0 };

static const gatt_attr_t attrs[] = {
    /* Generic Access */
    { 0x0001, UUID_PRIMARY_SERVICE, val_gap_service,      2, false, NULL },
    { 0x0002, UUID_CHARACTERISTIC,  val_name_decl,        5, false, NULL },
    { 0x0003, 0x2A00,               val_name,             6, false, NULL },
    { 0x0004, UUID_CHARACTERISTIC,  val_appearance_decl,  5, false, NULL },
    { 0x0005, 0x2A01,               val_appearance,       2, false, NULL },

    /* Generic Attribute. Empty: the table never changes, so there is no
       service changed characteristic. */
    { 0x0006, UUID_PRIMARY_SERVICE, val_gatt_service,     2, false, NULL },

    /* Device Information */
    { 0x0007, UUID_PRIMARY_SERVICE, val_dis_service,      2, false, NULL },
    { 0x0008, UUID_CHARACTERISTIC,  val_pnp_decl,         5, false, NULL },
    { 0x0009, 0x2A50,               val_pnp,              7, false, NULL },
    { 0x000A, UUID_CHARACTERISTIC,  val_manuf_decl,       5, false, NULL },
    { 0x000B, 0x2A29,               val_manuf,            6, false, NULL },

    /* Battery */
    { 0x000C, UUID_PRIMARY_SERVICE, val_bas_service,      2, false, NULL },
    { 0x000D, UUID_CHARACTERISTIC,  val_batt_decl,        5, false, NULL },
    { 0x000E, 0x2A19,               val_batt_level,       1, false, val_batt_cccd },
    { 0x000F, UUID_CCCD,            val_batt_cccd,        2, true,  NULL },

    /* Human Interface Device */
    { 0x0010, UUID_PRIMARY_SERVICE, val_hid_service,      2, false, NULL },
    { 0x0011, UUID_CHARACTERISTIC,  val_hid_info_decl,    5, false, NULL },
    { 0x0012, 0x2A4A,               val_hid_info,         4, false, NULL },
    { 0x0013, UUID_CHARACTERISTIC,  val_report_map_decl,  5, false, NULL },
    { 0x0014, 0x2A4B,               val_report_map,
                                    sizeof(val_report_map), false, NULL },
    { 0x0015, UUID_CHARACTERISTIC,  val_hid_cp_decl,      5, false, NULL },
    { 0x0016, 0x2A4C,               val_hid_cp,           1, true,  NULL },
    { 0x0017, UUID_CHARACTERISTIC,  val_proto_mode_decl,  5, false, NULL },
    { 0x0018, 0x2A4E,               val_proto_mode,       1, true,  NULL },
    { 0x0019, UUID_CHARACTERISTIC,  val_report_in_decl,   5, false, NULL },
    { 0x001A, 0x2A4D,               val_report_in,        8, false, val_report_in_cccd },
    { 0x001B, UUID_CCCD,            val_report_in_cccd,   2, true,  NULL },
    { 0x001C, UUID_REPORT_REF,      val_report_in_ref,    2, false, NULL },
    { 0x001D, UUID_CHARACTERISTIC,  val_report_out_decl,  5, false, NULL },
    { 0x001E, 0x2A4D,               val_report_out,       1, true,  NULL },
    { 0x001F, UUID_REPORT_REF,      val_report_out_ref,   2, false, NULL },
    { 0x0020, UUID_CHARACTERISTIC,  val_report_cc_decl,   5, false, NULL },
    { 0x0021, 0x2A4D,               val_report_cc,        2, false, val_report_cc_cccd },
    { 0x0022, UUID_CCCD,            val_report_cc_cccd,   2, true,  NULL },
    { 0x0023, UUID_REPORT_REF,      val_report_cc_ref,    2, false, NULL },
};

#define NUM_ATTRS (sizeof(attrs) / sizeof(attrs[0]))

/// The attribute a client wrote most recently, for the application to look at
/// once it sees BLE_STATUS_ATT_WRITE
static volatile uint16_t written_handle = 0;

/* --- Helpers --- */

static void put_u16(uint8_t *p, uint16_t v) {
    p[0] = v & 0xff;
    p[1] = v >> 8;
}

static uint16_t get_u16(const uint8_t *p) {
    return p[0] | (p[1] << 8);
}

/// The attribute with the given handle, or NULL
static const gatt_attr_t *attr_by_handle(uint16_t handle) {
    for(unsigned i = 0; i < NUM_ATTRS; i++) {
        if(attrs[i].handle == handle) return &attrs[i];
    }
    return NULL;
}

/// The last handle of the service beginning at the given index, which runs
/// until the next primary service declaration
static uint16_t group_end(unsigned idx) {
    for(unsigned i = idx + 1; i < NUM_ATTRS; i++) {
        if(attrs[i].type == UUID_PRIMARY_SERVICE) return attrs[i - 1].handle;
    }
    return attrs[NUM_ATTRS - 1].handle;
}

/// First handle of the HID service, which runs to the end of the table
#define HID_FIRST_HANDLE 0x0010

/// Whether an attribute may not be used yet because the link is in the clear.
/// HID over GATT allows the values of the HID service only on an encrypted
/// link, and answering ATT_ERR_INSUFFICIENT_AUTH is what makes a host pair:
/// iOS never starts pairing on its own, so without this it stays connected
/// and silently drops every report. Declarations stay readable so that
/// service discovery still completes before pairing.
static bool attr_blocked(const gatt_attr_t *a) {
    if(a->handle < HID_FIRST_HANDLE) return false;
    if(a->type == UUID_PRIMARY_SERVICE || a->type == UUID_CHARACTERISTIC) return false;
    return !ble_encrypted();
}

/// Build an error response, which is always the same length
static uint8_t att_error(uint8_t *rsp, uint8_t opcode, uint16_t handle, uint8_t err) {
    rsp[0] = ATT_ERROR_RSP;
    rsp[1] = opcode;
    put_u16(&rsp[2], handle);
    rsp[4] = err;
    return 5;
}

/* --- Requests --- */

/// Discover primary services: every attribute of the requested group type in
/// range, with the handle range of the service it starts
static uint8_t att_read_by_group(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len != 7) return att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU);

    uint16_t start = get_u16(&req[1]);
    uint16_t end = get_u16(&req[3]);
    uint16_t type = get_u16(&req[5]);

    if(type != UUID_PRIMARY_SERVICE) {
        return att_error(rsp, req[0], start, ATT_ERR_UNSUPPORTED_GROUP);
    }

    uint8_t n = 0;
    uint8_t entry_len = 0;
    for(unsigned i = 0; i < NUM_ATTRS; i++) {
        if(attrs[i].handle < start || attrs[i].handle > end) continue;
        if(attrs[i].type != type) continue;

        // Every entry of a response must be the same length
        if(n == 0) entry_len = 4 + attrs[i].len;
        else if(entry_len != 4 + attrs[i].len) break;
        if(2 + (n + 1) * entry_len > rsp_max) break;

        uint8_t *e = &rsp[2 + n * entry_len];
        put_u16(&e[0], attrs[i].handle);
        put_u16(&e[2], group_end(i));
        memcpy(&e[4], attrs[i].value, attrs[i].len);
        n++;
    }

    if(n == 0) return att_error(rsp, req[0], start, ATT_ERR_ATTR_NOT_FOUND);

    rsp[0] = ATT_READ_BY_GROUP_RSP;
    rsp[1] = entry_len;
    return 2 + n * entry_len;
}

/// Discover characteristics, and read any other attribute type by type
static uint8_t att_read_by_type(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len != 7) return att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU);

    uint16_t start = get_u16(&req[1]);
    uint16_t end = get_u16(&req[3]);
    uint16_t type = get_u16(&req[5]);

    uint8_t n = 0;
    uint8_t entry_len = 0;
    for(unsigned i = 0; i < NUM_ATTRS; i++) {
        if(attrs[i].handle < start || attrs[i].handle > end) continue;
        if(attrs[i].type != type) continue;
        if(attr_blocked(&attrs[i])) {
            return att_error(rsp, req[0], attrs[i].handle, ATT_ERR_INSUFFICIENT_AUTH);
        }

        if(n == 0) entry_len = 2 + attrs[i].len;
        else if(entry_len != 2 + attrs[i].len) break;
        if(2 + (n + 1) * entry_len > rsp_max) break;

        uint8_t *e = &rsp[2 + n * entry_len];
        put_u16(&e[0], attrs[i].handle);
        memcpy(&e[2], attrs[i].value, attrs[i].len);
        n++;
    }

    if(n == 0) return att_error(rsp, req[0], start, ATT_ERR_ATTR_NOT_FOUND);

    rsp[0] = ATT_READ_BY_TYPE_RSP;
    rsp[1] = entry_len;
    return 2 + n * entry_len;
}

/// Discover descriptors: the handle and type of every attribute in range
static uint8_t att_find_info(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len != 5) return att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU);

    uint16_t start = get_u16(&req[1]);
    uint16_t end = get_u16(&req[3]);

    uint8_t n = 0;
    for(unsigned i = 0; i < NUM_ATTRS; i++) {
        if(attrs[i].handle < start || attrs[i].handle > end) continue;
        if(2 + (n + 1) * 4 > rsp_max) break;

        uint8_t *e = &rsp[2 + n * 4];
        put_u16(&e[0], attrs[i].handle);
        put_u16(&e[2], attrs[i].type);
        n++;
    }

    if(n == 0) return att_error(rsp, req[0], start, ATT_ERR_ATTR_NOT_FOUND);

    rsp[0] = ATT_FIND_INFO_RSP;
    rsp[1] = 0x01; // handles paired with 16-bit UUIDs
    return 2 + n * 4;
}

/// Discover a service by UUID: the handle ranges of attributes in range whose
/// type and value both match
static uint8_t att_find_by_type(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len < 7) return att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU);

    uint16_t start = get_u16(&req[1]);
    uint16_t end = get_u16(&req[3]);
    uint16_t type = get_u16(&req[5]);
    const uint8_t *value = &req[7];
    uint8_t value_len = len - 7;

    uint8_t n = 0;
    for(unsigned i = 0; i < NUM_ATTRS; i++) {
        if(attrs[i].handle < start || attrs[i].handle > end) continue;
        if(attrs[i].type != type) continue;
        if(attrs[i].len != value_len) continue;
        if(memcmp(attrs[i].value, value, value_len) != 0) continue;
        if(1 + (n + 1) * 4 > rsp_max) break;

        uint8_t *e = &rsp[1 + n * 4];
        put_u16(&e[0], attrs[i].handle);
        put_u16(&e[2], group_end(i));
        n++;
    }

    if(n == 0) return att_error(rsp, req[0], start, ATT_ERR_ATTR_NOT_FOUND);

    rsp[0] = ATT_FIND_BY_TYPE_RSP;
    return 1 + n * 4;
}

/// Read all or part of an attribute value. Offset is nonzero only for a read
/// blob, which is how a client collects a value too long for one response.
static uint8_t att_read_at(const uint8_t *req, uint16_t handle, uint16_t offset,
                           uint8_t *rsp, uint8_t rsp_max) {
    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a) return att_error(rsp, req[0], handle, ATT_ERR_INVALID_HANDLE);
    if(attr_blocked(a)) return att_error(rsp, req[0], handle, ATT_ERR_INSUFFICIENT_AUTH);

    // An offset of exactly the length is legal and returns nothing, which is
    // how a client learns it has read the whole value
    if(offset > a->len) return att_error(rsp, req[0], handle, ATT_ERR_INVALID_OFFSET);

    uint8_t n = a->len - offset;
    if(n > rsp_max - 1) n = rsp_max - 1;
    rsp[0] = (req[0] == ATT_READ_BLOB_REQ) ? ATT_READ_BLOB_RSP : ATT_READ_RSP;
    memcpy(&rsp[1], a->value + offset, n);
    return 1 + n;
}

static uint8_t att_read(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len != 3) return att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU);
    return att_read_at(req, get_u16(&req[1]), 0, rsp, rsp_max);
}

static uint8_t att_read_blob(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len != 5) return att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU);
    return att_read_at(req, get_u16(&req[1]), get_u16(&req[3]), rsp, rsp_max);
}

/// Handle both the write request and the write command, which differ only in
/// whether the client wants a response
static uint8_t att_write(const uint8_t *req, uint8_t len, uint8_t *rsp) {
    bool respond = req[0] == ATT_WRITE_REQ;
    if(len < 3) {
        return respond ? att_error(rsp, req[0], 0, ATT_ERR_INVALID_PDU) : 0;
    }

    uint16_t handle = get_u16(&req[1]);
    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a) {
        return respond ? att_error(rsp, req[0], handle, ATT_ERR_INVALID_HANDLE) : 0;
    }
    if(!a->writable) {
        return respond ? att_error(rsp, req[0], handle, ATT_ERR_WRITE_NOT_PERMITTED) : 0;
    }
    if(attr_blocked(a)) {
        return respond ? att_error(rsp, req[0], handle, ATT_ERR_INSUFFICIENT_AUTH) : 0;
    }

    uint8_t n = len - 3;
    if(n > a->len) n = a->len;
    memcpy((uint8_t *)a->value, &req[3], n);

    // Report protocol mode is all we implement, so a host that writes boot
    // mode is accepted and then sees report mode again on the next read
    if(handle == GATT_HANDLE_PROTO_MODE) val_proto_mode[0] = 1;

    written_handle = handle;
    ble_status_set(BLE_STATUS_ATT_WRITE);
    if(a->type == UUID_CCCD) {
        ble_status_set((a->value[0] & 0x01) ? BLE_STATUS_NOTIFY_ENABLED
                                            : BLE_STATUS_NOTIFY_DISABLED);
    }

    if(!respond) return 0;
    rsp[0] = ATT_WRITE_RSP;
    return 1;
}

uint8_t gatt_att_request(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len < 1) return 0;

    // Never answer with more than we said we would, so that a response of
    // MTU-1 bytes reliably means there is more of the value to come
    if(rsp_max > ATT_MTU) rsp_max = ATT_MTU;

    switch(req[0]) {
        case ATT_EXCHANGE_MTU_REQ:
            // We only ever speak the default MTU, whatever the client offers
            rsp[0] = ATT_EXCHANGE_MTU_RSP;
            put_u16(&rsp[1], ATT_MTU);
            return 3;

        case ATT_READ_BY_GROUP_REQ:
            return att_read_by_group(req, len, rsp, rsp_max);

        case ATT_READ_BY_TYPE_REQ:
            return att_read_by_type(req, len, rsp, rsp_max);

        case ATT_FIND_INFO_REQ:
            return att_find_info(req, len, rsp, rsp_max);

        case ATT_FIND_BY_TYPE_REQ:
            return att_find_by_type(req, len, rsp, rsp_max);

        case ATT_READ_REQ:
            return att_read(req, len, rsp, rsp_max);

        case ATT_READ_BLOB_REQ:
            return att_read_blob(req, len, rsp, rsp_max);

        case ATT_WRITE_REQ:
        case ATT_WRITE_CMD:
            return att_write(req, len, rsp);

        default:
            return att_error(rsp, req[0], 0, ATT_ERR_REQ_NOT_SUPPORTED);
    }
}

bool gatt_notify(uint16_t handle) {
    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a) return false;

    // Notifications have to be enabled through the client configuration
    if(!a->cccd || !(a->cccd[0] & 0x01)) return false;

    uint8_t pdu[3 + 8];
    pdu[0] = ATT_HANDLE_VALUE_NTF;
    put_u16(&pdu[1], handle);
    uint8_t n = a->len;
    if(n > sizeof(pdu) - 3) n = sizeof(pdu) - 3;
    memcpy(&pdu[3], a->value, n);

    return ble_send_l2cap(L2CAP_CID_ATT, pdu, 3 + n);
}

bool gatt_notify_enabled(uint16_t handle) {
    const gatt_attr_t *a = attr_by_handle(handle);
    return a && a->cccd && (a->cccd[0] & 0x01);
}

uint16_t gatt_written_handle() {
    return written_handle;
}

bool gatt_write(uint16_t handle, const uint8_t *in, uint8_t len) {
    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a || len != a->len) return false;

    memcpy((uint8_t *)a->value, in, len);
    return true;
}

uint8_t gatt_read(uint16_t handle, uint8_t *out, uint8_t max) {
    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a) return 0;

    uint8_t n = a->len < max ? a->len : max;
    memcpy(out, a->value, n);
    return n;
}

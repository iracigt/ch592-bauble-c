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
} gatt_attr_t;

/* --- Attribute values --- */

static const uint8_t val_gap_service[]  = { 0x00, 0x18 };
static const uint8_t val_gatt_service[] = { 0x01, 0x18 };
static const uint8_t val_bauble_service[] = { 0xF0, 0xFF };

/// Characteristic declarations: properties, value handle, value UUID
static const uint8_t val_name_decl[] = { GATT_PROP_READ, 0x03, 0x00, 0x00, 0x2A };
static const uint8_t val_appearance_decl[] = { GATT_PROP_READ, 0x05, 0x00, 0x01, 0x2A };
static const uint8_t val_state_decl[] = {
    GATT_PROP_READ | GATT_PROP_WRITE | GATT_PROP_NOTIFY, 0x09, 0x00, 0xF1, 0xFF
};

static const uint8_t val_name[] = { 'b', 'a', 'u', 'b', 'l', 'e' };
static const uint8_t val_appearance[] = { 0x00, 0x00 };

/// The one value a client can change, and its client configuration
static uint8_t val_state[1] = { 0 };
static uint8_t val_cccd[2] = { 0, 0 };

static const gatt_attr_t attrs[] = {
    { 0x0001, UUID_PRIMARY_SERVICE, val_gap_service,     2, false },
    { 0x0002, UUID_CHARACTERISTIC,  val_name_decl,       5, false },
    { 0x0003, 0x2A00,               val_name,            6, false },
    { 0x0004, UUID_CHARACTERISTIC,  val_appearance_decl, 5, false },
    { 0x0005, 0x2A01,               val_appearance,      2, false },
    { 0x0006, UUID_PRIMARY_SERVICE, val_gatt_service,    2, false },
    { 0x0007, UUID_PRIMARY_SERVICE, val_bauble_service,  2, false },
    { 0x0008, UUID_CHARACTERISTIC,  val_state_decl,      5, false },
    { 0x0009, 0xFFF1,               val_state,           1, true  },
    { 0x000A, UUID_CCCD,            val_cccd,            2, true  },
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

    uint8_t n = len - 3;
    if(n > a->len) n = a->len;
    memcpy((uint8_t *)a->value, &req[3], n);

    written_handle = handle;
    ble_status_set(BLE_STATUS_ATT_WRITE);
    if(handle == GATT_HANDLE_CCCD) {
        ble_status_set((val_cccd[0] & 0x01) ? BLE_STATUS_NOTIFY_ENABLED
                                            : BLE_STATUS_NOTIFY_DISABLED);
    }

    if(!respond) return 0;
    rsp[0] = ATT_WRITE_RSP;
    return 1;
}

uint8_t gatt_att_request(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len < 1) return 0;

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
    // Notifications have to be enabled through the client configuration
    if(!(val_cccd[0] & 0x01)) return false;

    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a) return false;

    uint8_t pdu[3 + 4];
    pdu[0] = ATT_HANDLE_VALUE_NTF;
    put_u16(&pdu[1], handle);
    uint8_t n = a->len;
    if(n > sizeof(pdu) - 3) n = sizeof(pdu) - 3;
    memcpy(&pdu[3], a->value, n);

    return ble_send_l2cap(L2CAP_CID_ATT, pdu, 3 + n);
}

uint16_t gatt_written_handle() {
    return written_handle;
}

uint8_t gatt_read(uint16_t handle, uint8_t *out, uint8_t max) {
    const gatt_attr_t *a = attr_by_handle(handle);
    if(!a) return 0;

    uint8_t n = a->len < max ? a->len : max;
    memcpy(out, a->value, n);
    return n;
}

#ifndef __GATT_H__
#define __GATT_H__

#include <stdint.h>
#include <stdbool.h>

/// Default ATT MTU, which is all we speak. A PDU this long does not fit in one
/// data PDU once the L2CAP header and the encryption check are taken out of
/// the 27 byte payload, so the link layer fragments it. The default has to be
/// honoured rather than reduced: a client only asks for the rest of a long
/// value when a read response is exactly MTU-1 bytes, and a client is free
/// never to negotiate, as BlueZ does not, so a smaller MTU here just makes a
/// truncated value look complete.
#define ATT_MTU 23

/// ATT opcodes
#define ATT_ERROR_RSP               0x01
#define ATT_EXCHANGE_MTU_REQ        0x02
#define ATT_EXCHANGE_MTU_RSP        0x03
#define ATT_FIND_INFO_REQ           0x04
#define ATT_FIND_INFO_RSP           0x05
#define ATT_FIND_BY_TYPE_REQ        0x06
#define ATT_FIND_BY_TYPE_RSP        0x07
#define ATT_READ_BY_TYPE_REQ        0x08
#define ATT_READ_BY_TYPE_RSP        0x09
#define ATT_READ_REQ                0x0A
#define ATT_READ_RSP                0x0B
#define ATT_READ_BLOB_REQ           0x0C
#define ATT_READ_BLOB_RSP           0x0D
#define ATT_READ_BY_GROUP_REQ       0x10
#define ATT_READ_BY_GROUP_RSP       0x11
#define ATT_WRITE_REQ               0x12
#define ATT_WRITE_RSP               0x13
#define ATT_HANDLE_VALUE_NTF        0x1B
#define ATT_WRITE_CMD               0x52

/// ATT error codes
#define ATT_ERR_INVALID_HANDLE      0x01
#define ATT_ERR_READ_NOT_PERMITTED  0x02
#define ATT_ERR_WRITE_NOT_PERMITTED 0x03
#define ATT_ERR_INVALID_PDU         0x04
#define ATT_ERR_INSUFFICIENT_AUTH   0x05
#define ATT_ERR_INVALID_OFFSET      0x07
#define ATT_ERR_REQ_NOT_SUPPORTED   0x06
#define ATT_ERR_ATTR_NOT_FOUND      0x0A
#define ATT_ERR_UNSUPPORTED_GROUP   0x10

/// Attribute type UUIDs
#define UUID_PRIMARY_SERVICE        0x2800
#define UUID_CHARACTERISTIC         0x2803
#define UUID_CCCD                   0x2902
#define UUID_REPORT_REF             0x2908

/// GATT characteristic properties
#define GATT_PROP_READ              0x02
#define GATT_PROP_WRITE_NO_RSP      0x04
#define GATT_PROP_WRITE             0x08
#define GATT_PROP_NOTIFY            0x10

/**
 * Handle an ATT request received on the ATT channel
 *
 * @param req the ATT PDU, starting with its opcode
 * @param len length of the request
 * @param rsp buffer for the response, starting with its opcode
 * @param rsp_max space available for the response
 * @return length of the response, or 0 if there is nothing to send back
 */
uint8_t gatt_att_request(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max);

/**
 * Send a notification of an attribute's current value
 *
 * Only succeeds if the client has enabled notifications on the characteristic
 * and the radio is not already holding a PDU for transmission.
 *
 * @param handle the characteristic value handle
 * @return true if the notification was queued
 */
bool gatt_notify(uint16_t handle);

/**
 * Whether a client has subscribed to a characteristic
 *
 * @param handle the characteristic value handle
 * @return true if notifications are enabled on it
 */
bool gatt_notify_enabled(uint16_t handle);

/**
 * The attribute a client wrote most recently
 *
 * Meaningful once BLE_STATUS_ATT_WRITE has been seen in the status register.
 *
 * @return the handle written
 */
uint16_t gatt_written_handle();

/**
 * Read the current value of an attribute
 *
 * @param handle the attribute to read
 * @param out destination for the value
 * @param max space available at out
 * @return length copied, or 0 if there is no such attribute
 */
uint8_t gatt_read(uint16_t handle, uint8_t *out, uint8_t max);

/**
 * Set the current value of an attribute
 *
 * The length must match the attribute exactly, since the table is static.
 *
 * @param handle the attribute to write
 * @param in the new value
 * @param len length of the new value
 * @return true if the attribute was written
 */
bool gatt_write(uint16_t handle, const uint8_t *in, uint8_t len);

/// Handle of the input report, the keystrokes we notify the host of
#define GATT_HANDLE_REPORT_IN  0x001A

/// Handle of the output report, the keyboard LED state the host writes
#define GATT_HANDLE_REPORT_OUT 0x001E

/// Handle of the consumer control input report, for media and volume keys
#define GATT_HANDLE_REPORT_CC  0x0021

/// Handle of the protocol mode, which we hold at report mode
#define GATT_HANDLE_PROTO_MODE 0x0018

/// Handle of the battery level
#define GATT_HANDLE_BATTERY    0x000E

#endif

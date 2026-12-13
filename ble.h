#ifndef __BLE_H__
#define __BLE_H__

#include <stdint.h>
#include <stdbool.h>

#define ADV_ADDRESS 0x8E89BED6
#define ADV_CRCINIT 0x555555

/// PDU types (advertising channel)
#define PDU_ADV_IND         0x0
#define PDU_ADV_DIRECT_IND  0x1
#define PDU_ADV_NONCONN_IND 0x2
#define PDU_SCAN_REQ        0x3
#define PDU_SCAN_RSP        0x4
#define PDU_CONNECT_IND     0x5
#define PDU_ADV_SCAN_IND    0x6

/// Header flags
#define PDU_TXADD_RANDOM    (1 << 6)
#define PDU_RXADD_RANDOM    (1 << 7)

/// AD types
#define AD_FLAGS            0x01
#define AD_UUID16_COMPLETE  0x03
#define AD_NAME_SHORT       0x08
#define AD_NAME_COMPLETE    0x09
#define AD_APPEARANCE       0x19
#define AD_MANUFACTURER     0xFF

#define ADV_FLAGS_LE_GENERAL_DISC   0x02
#define ADV_FLAGS_BR_EDR_NOT_SUP    0x04

/// LL control PDU opcodes
#define LL_CONNECTION_UPDATE_IND    0x00
#define LL_CHANNEL_MAP_IND          0x01
#define LL_TERMINATE_IND            0x02
#define LL_ENC_REQ                  0x03
#define LL_ENC_RSP                  0x04
#define LL_START_ENC_REQ            0x05
#define LL_START_ENC_RSP            0x06
#define LL_UNKNOWN_RSP              0x07
#define LL_FEATURE_REQ              0x08
#define LL_FEATURE_RSP              0x09
#define LL_VERSION_IND              0x0C
#define LL_PERIPHERAL_FEATURE_REQ   0x0E
#define LL_PING_REQ                 0x12
#define LL_PING_RSP                 0x13
#define LL_LENGTH_REQ               0x14
#define LL_REJECT_IND               0x0D
#define LL_LENGTH_RSP               0x15

/// Link layer error codes
#define LL_ERR_PIN_OR_KEY_MISSING   0x06

/// Link layer feature set bits
#define LL_FEATURE_LE_ENCRYPTION    0x01

/// Bluetooth Core Specification 5.0
#define LL_VERSNR                   0x09

/// Company identifier used in LL_VERSION_IND (0xFFFF is the unassigned value)
#define LL_COMPANY_ID               0xFFFF

/// L2CAP channel identifiers
#define L2CAP_CID_ATT               0x0004
#define L2CAP_CID_SMP               0x0006

/// Advertising channel indices
#define ADV_CHAN_37 37
#define ADV_CHAN_38 38
#define ADV_CHAN_39 39

typedef struct {
    int tx_irqs;
    int rx_irqs;
    int timer_irqs;
    int adv_sent;
    int connects;
    int disconnects;
    int conn_events;
    int conn_rx;
    int rx_crc_ok;      ///< receptions that passed CRC
    int scan_reqs;      ///< SCAN_REQs addressed to us
    int conn_reqs;      ///< CONNECT_INDs addressed to us
    uint8_t last_hdr;   ///< header of the last PDU received with a good CRC
    uint8_t last_len;   ///< and its length
    int rx_crc_bad;     ///< receptions that failed CRC
    uint8_t bad_hdr;    ///< header of the last of those
    uint8_t bad_len;    ///< and its length
    int win_timeouts;   ///< receive windows that closed empty
    int conn_misses;    ///< connection receive windows that closed empty
    int mic_fails;      ///< encrypted PDUs whose integrity check failed
    int connect_seen;   ///< PDUs of type CONNECT_IND received at all
    uint8_t creq_hdr;   ///< header of the last of those
    uint8_t creq_len;   ///< its length
    uint8_t creq_crc;   ///< and whether its CRC checked out
    int drops;          ///< requests dropped because the last answer was unsent
    uint8_t drop_hdr;   ///< header of the last dropped PDU
    uint8_t drop_op;    ///< its first payload byte, so the opcode or the length
    int ctrl_rx;        ///< LL control PDUs received
    uint8_t ctrl_op;    ///< opcode of the last of them
    int smp_rx;         ///< SMP PDUs received
    uint8_t smp_op;     ///< opcode of the last of them
    uint8_t smp_rsp;    ///< opcode of the last SMP PDU we answered with
    uint8_t smp_err;    ///< reason of the last pairing failure we sent
    int enc_reqs;       ///< LL_ENC_REQs received
    int key_missing;    ///< of those, ones rejected for having no key yet
    uint8_t enc_state;  ///< where the encryption handshake has got to
    int l2cap_tx;       ///< frames the application queued for sending
    int l2cap_busy;     ///< frames it could not queue because one was in flight
    int frags;          ///< fragments loaded into a connection event
} ble_counters_t;

extern ble_counters_t ble_counters;

/**
 * Status register bits
 *
 * The stack runs in interrupt context, so it never calls up into the
 * application. It sets a bit here instead, and the application polls for it
 * from its main loop and handles the event outside the interrupt.
 */
#define BLE_STATUS_CONNECTED        (1u << 0)   ///< a connection was taken up
#define BLE_STATUS_DISCONNECTED     (1u << 1)   ///< the connection was dropped
#define BLE_STATUS_ATT_WRITE        (1u << 2)   ///< a client wrote an attribute
#define BLE_STATUS_NOTIFY_ENABLED   (1u << 3)   ///< notifications were enabled
#define BLE_STATUS_NOTIFY_DISABLED  (1u << 4)   ///< and disabled again
#define BLE_STATUS_ENCRYPTED        (1u << 5)   ///< the link is now encrypted

/// The top bit is reserved to mean that something went wrong: a request the
/// stack had to drop, or a peer that asked for something it cannot have
#define BLE_STATUS_ERROR            (1u << 31)

/**
 * Read the status register
 *
 * @return the events reported since they were last cleared
 */
uint32_t ble_status();

/**
 * Clear status register bits
 *
 * @param mask the bits to clear; those not named are left set
 */
void ble_status_clear(uint32_t mask);

/**
 * Report an event to the application
 *
 * For the stack's own use; sets the given bits of the status register.
 *
 * @param mask the bits to set
 */
void ble_status_set(uint32_t mask);

/**
 * Initialize the link layer and radio.
 * 
 * @param addr 6-byte random static address, little endian
 */
void ble_init(const uint8_t addr[6]);

/**
 * Set the advertising payload (the AD structures)
 * 
 * @param data AD structures, at most 31 bytes
 * @param len length of data
 */
void ble_set_adv_data(const uint8_t *data, uint8_t len);

/**
 * Set the scan response payload (the AD structures)
 * 
 * @param data AD structures, at most 31 bytes
 * @param len length of data
 */
void ble_set_scan_rsp_data(const uint8_t *data, uint8_t len);

/**
 * Begin advertising
 * 
 * @param interval_us advertising interval, in microseconds
 */
void ble_adv_start(uint32_t interval_us);

/**
 * Stop advertising
 */
void ble_adv_stop();

/**
 * Send an L2CAP frame on the current connection
 *
 * Fails if there is no connection, or if the radio is still holding a PDU
 * that the central has yet to acknowledge.
 *
 * @param cid channel identifier to send on
 * @param data the frame payload
 * @param len length of the payload
 * @return true if the frame was queued for the next connection event
 */
bool ble_send_l2cap(uint16_t cid, const uint8_t *data, uint8_t len);

/**
 * Whether the connection is encrypted in both directions
 *
 * @return true once the encryption start handshake has completed
 */
bool ble_encrypted();

#endif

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
#define AD_NAME_SHORT       0x08
#define AD_NAME_COMPLETE    0x09
#define AD_MANUFACTURER     0xFF

#define ADV_FLAGS_LE_GENERAL_DISC   0x02
#define ADV_FLAGS_BR_EDR_NOT_SUP    0x04

/// LL control PDU opcodes
#define LL_CONNECTION_UPDATE_IND    0x00
#define LL_CHANNEL_MAP_IND          0x01
#define LL_TERMINATE_IND            0x02
#define LL_UNKNOWN_RSP              0x07
#define LL_FEATURE_REQ              0x08
#define LL_FEATURE_RSP              0x09
#define LL_VERSION_IND              0x0C
#define LL_PERIPHERAL_FEATURE_REQ   0x0E
#define LL_PING_REQ                 0x12
#define LL_PING_RSP                 0x13
#define LL_LENGTH_REQ               0x14
#define LL_LENGTH_RSP               0x15

/// Bluetooth Core Specification 5.0
#define LL_VERSNR                   0x09

/// Company identifier used in LL_VERSION_IND (0xFFFF is the unassigned value)
#define LL_COMPANY_ID               0xFFFF

/// L2CAP channel identifiers
#define L2CAP_CID_ATT               0x0004
#define L2CAP_CID_SMP               0x0006

/// SMP opcodes and error codes we need in order to decline pairing
#define SMP_PAIRING_REQ             0x01
#define SMP_PAIRING_FAILED          0x05
#define SMP_ERR_PAIRING_NOT_SUPPORTED 0x05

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
} ble_counters_t;

extern ble_counters_t ble_counters;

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

#endif

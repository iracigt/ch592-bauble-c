#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "ch32fun.h"
#include "rf.h"
#include "ble.h"

/// Timer used to schedule the start of each advertising or connection event
#define TIMER_ANCHOR 0

/// Timer used to bound the receive window following an advertising PDU
#define TIMER_RX_WINDOW 1

/// Time on the air of a PDU with a payload of len bytes, in microseconds:
/// preamble, access address, header, payload and CRC, at 1 us per bit
#define PDU_AIR_TIME_US(len) (8 * (1 + 4 + 2 + (len) + 3))

/// How long to hold the receive window open after an advertising PDU.
/// Long enough for the T_IFS gap plus a whole CONNECT_IND on the air, the
/// longest reply we accept, with margin for the initiator's clock accuracy.
#define ADV_RX_WINDOW_US (RF_T_IFS + PDU_AIR_TIME_US(34) + 50)

/// The unit of the connection timing fields in a CONNECT_IND, in microseconds
#define CONN_UNIT_US 1250

/// Delay from the end of the CONNECT_IND to the start of the transmit window,
/// fixed by the spec at 1.25 ms
#define CONN_WIN_DELAY_US CONN_UNIT_US

/// Advertising channels, visited in order each advertising event
static const uint8_t adv_chans[] = { ADV_CHAN_37, ADV_CHAN_38, ADV_CHAN_39 };

/// ADV_IND PDU: 2 byte header, 6 byte AdvA, up to 31 bytes of AdvData
static uint8_t adv_pdu[2 + 6 + 31] __attribute__((aligned(4)));

/// SCAN_RSP PDU, same layout as the advertising PDU
static uint8_t scan_rsp_pdu[2 + 6 + 31] __attribute__((aligned(4)));

/// Buffer for an incoming SCAN_REQ
static uint8_t rx_buf[RF_MAX_PDU] __attribute__((aligned(4)));

/// Our own address, for matching the AdvA of an incoming SCAN_REQ
static uint8_t own_addr[6];

/// Stage of the advertising event currently on the air
typedef enum {
    ADV_STAGE_IND,      ///< transmitting the advertising PDU
    ADV_STAGE_SCAN_REQ, ///< listening for a SCAN_REQ
    ADV_STAGE_SCAN_RSP, ///< transmitting the scan response
} adv_stage_t;

/// Connection parameters, as carried in the LLData of a CONNECT_IND
typedef struct {
    uint32_t access_addr;
    uint32_t crc_init;
    uint32_t win_size_us;   ///< width of the first receive window
    uint32_t win_offset_us; ///< extra delay before the first receive window
    uint32_t interval_us;   ///< time between connection events
    uint16_t latency;       ///< connection events the peripheral may skip
    uint32_t timeout_us;    ///< supervision timeout
    uint8_t chan_map[5];    ///< bitmap of the channels in use
    uint8_t hop;            ///< hop increment for channel selection
    uint8_t sca;            ///< the central's sleep clock accuracy, as a code
} conn_params_t;

/// What the link layer is currently doing
typedef enum {
    LL_STATE_IDLE,
    LL_STATE_ADVERTISING,
    LL_STATE_CONNECTED,
} ll_state_t;

static ll_state_t ll_state;
static conn_params_t conn;

static uint32_t adv_interval;
static uint8_t adv_chan_idx;
static adv_stage_t adv_stage;

ble_counters_t ble_counters = {0};

void ble_init(const uint8_t addr[6]) {
    ll_state = LL_STATE_IDLE;

    memcpy(own_addr, addr, 6);

    adv_pdu[0] = PDU_ADV_IND | PDU_TXADD_RANDOM;
    adv_pdu[1] = 6;
    memcpy(&adv_pdu[2], addr, 6);

    scan_rsp_pdu[0] = PDU_SCAN_RSP | PDU_TXADD_RANDOM;
    scan_rsp_pdu[1] = 6;
    memcpy(&scan_rsp_pdu[2], addr, 6);

    rf_init();
    rf_set_rx_buf(rx_buf);
    rf_set_access_addr(ADV_ADDRESS);
    rf_set_crcinit(ADV_CRCINIT);
}

void ble_set_adv_data(const uint8_t *data, uint8_t len) {
    if(len > 31) len = 31;
    memcpy(&adv_pdu[2 + 6], data, len);
    adv_pdu[1] = 6 + len;
}

void ble_set_scan_rsp_data(const uint8_t *data, uint8_t len) {
    if(len > 31) len = 31;
    memcpy(&scan_rsp_pdu[2 + 6], data, len);
    scan_rsp_pdu[1] = 6 + len;
}

/// Run an advertising event on the channel at adv_chan_idx: transmit the
/// advertising PDU, listen for a SCAN_REQ, and respond to one if it comes
static void adv_tx_current() {
    ble_counters.adv_sent++;
    adv_stage = ADV_STAGE_IND;
    rf_set_chan(adv_chans[adv_chan_idx]);
    rf_set_tx_buf(adv_pdu);
    rf_start_tx();
    // Nothing closes the window on its own, so bound it here. The timer runs
    // from the start of the transmission, so it has to cover that too.
    rf_set_timer(TIMER_RX_WINDOW, PDU_AIR_TIME_US(adv_pdu[1]) + ADV_RX_WINDOW_US);
}

/// Move on to the next advertising channel, or schedule the next event
static void adv_advance() {
    rf_clear_timer(TIMER_RX_WINDOW);
    adv_chan_idx++;
    if(adv_chan_idx < sizeof(adv_chans)) {
        // Next channel of this advertising event, back to back
        adv_tx_current();
    }
    else {
        // Event complete; wait out the interval before the next one
        adv_chan_idx = 0;
        rf_set_timer(TIMER_ANCHOR, adv_interval);
    }
}

/// True if the PDU in rx_buf is a SCAN_REQ whose AdvA matches our address
static bool is_scan_req_for_us() {
    if((rx_buf[0] & 0x0f) != PDU_SCAN_REQ) return false;
    if(!(rx_buf[0] & PDU_RXADD_RANDOM)) return false;
    if(rx_buf[1] != 12) return false;
    // Payload is ScanA[6] then AdvA[6]
    return memcmp(&rx_buf[2 + 6], own_addr, 6) == 0;
}

/// True if the PDU in rx_buf is a CONNECT_IND whose AdvA matches our address
static bool is_connect_ind_for_us() {
    if((rx_buf[0] & 0x0f) != PDU_CONNECT_IND) return false;
    if(!(rx_buf[0] & PDU_RXADD_RANDOM)) return false;
    if(rx_buf[1] != 34) return false;
    // Payload is InitA[6], AdvA[6], then 22 bytes of LLData
    return memcmp(&rx_buf[2 + 6], own_addr, 6) == 0;
}

/// Read a little endian 16-bit field of the received PDU
static uint16_t rx_u16(uint8_t off) {
    return rx_buf[off] | (rx_buf[off + 1] << 8);
}

/// Take up the connection described by the CONNECT_IND in rx_buf
static void conn_accept() {
    const uint8_t ll = 2 + 6 + 6; // offset of the LLData

    conn.access_addr = rx_buf[ll] | (rx_buf[ll+1] << 8) |
                       (rx_buf[ll+2] << 16) | ((uint32_t)rx_buf[ll+3] << 24);
    conn.crc_init = rx_buf[ll+4] | (rx_buf[ll+5] << 8) | ((uint32_t)rx_buf[ll+6] << 16);
    conn.win_size_us = rx_buf[ll+7] * CONN_UNIT_US;
    conn.win_offset_us = rx_u16(ll+8) * CONN_UNIT_US;
    conn.interval_us = rx_u16(ll+10) * CONN_UNIT_US;
    conn.latency = rx_u16(ll+12);
    conn.timeout_us = rx_u16(ll+14) * 10000;
    memcpy(conn.chan_map, &rx_buf[ll+16], 5);
    conn.hop = rx_buf[ll+21] & 0x1f;
    conn.sca = rx_buf[ll+21] >> 5;

    ll_state = LL_STATE_CONNECTED;
    ble_counters.connects++;

    // The first connection event is anchored a fixed delay plus the window
    // offset after the end of the CONNECT_IND, which is where we are now
    rf_clear_timer(TIMER_RX_WINDOW);
    rf_set_timer(TIMER_ANCHOR, CONN_WIN_DELAY_US + conn.win_offset_us);
}

void ble_adv_start(uint32_t interval_us) {
    adv_interval = interval_us;
    ll_state = LL_STATE_ADVERTISING;
    adv_chan_idx = 0;
    adv_tx_current();
}

void ble_adv_stop() {
    ll_state = LL_STATE_IDLE;
    rf_clear_timer(TIMER_ANCHOR);
    rf_clear_timer(TIMER_RX_WINDOW);
    rf_cancel();
}

bool rf_on_tx_done() {
    ble_counters.tx_irqs++;
    if(ll_state != LL_STATE_ADVERTISING) return false;

    if(adv_stage == ADV_STAGE_IND) {
        // Listen for a SCAN_REQ over the window that follows
        adv_stage = ADV_STAGE_SCAN_REQ;
        return true;
    }

    // Scan response sent; the event on this channel is over
    adv_advance();
    return false;
}

bool rf_on_rx_done(bool crc_ok) {
    ble_counters.rx_irqs++;
    if(ll_state != LL_STATE_ADVERTISING) return false;

    if(crc_ok && is_scan_req_for_us()) {
        // Turning around sends this T_IFS after the SCAN_REQ
        rf_clear_timer(TIMER_RX_WINDOW);
        adv_stage = ADV_STAGE_SCAN_RSP;
        rf_set_tx_buf(scan_rsp_pdu);
        return true;
    }

    if(crc_ok && is_connect_ind_for_us()) {
        // Connection requested; the advertising event ends here
        conn_accept();
        return false;
    }

    // Not for us: say nothing and move on
    adv_advance();
    return false;
}

void rf_on_timer(uint8_t timer) {
    ble_counters.timer_irqs++;
    if(ll_state != LL_STATE_ADVERTISING) return;

    switch(timer) {
        case TIMER_ANCHOR:
            adv_tx_current();
            break;

        case TIMER_RX_WINDOW:
            // No SCAN_REQ arrived; shut the receiver down and carry on
            rf_cancel();
            adv_advance();
            break;
    }
}

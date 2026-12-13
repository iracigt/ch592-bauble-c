#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "ch32fun.h"
#include "rf.h"
#include "aes.h"
#include "ble.h"
#include "smp.h"
#include "gatt.h"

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
#define ADV_RX_WINDOW_US (RF_T_IFS + PDU_AIR_TIME_US(34) + 300)

/// Gap between the channels of one advertising event, in microseconds
///
/// The spec allows up to 10 ms; this only has to be long enough for the
/// anchor timer to take us back out of the completion callback.
#define ADV_CHAN_GAP_US 200

/// The unit of the connection timing fields in a CONNECT_IND, in microseconds
#define CONN_UNIT_US 1250

/// Delay from the end of the CONNECT_IND to the start of the transmit window,
/// fixed by the spec at 1.25 ms
#define CONN_WIN_DELAY_US CONN_UNIT_US

/// Largest data PDU payload we will send or expect to receive
#define CONN_MAX_PAYLOAD 27

/// Our own sleep clock accuracy, in ppm
#define CONN_OWN_SCA_PPM 50

/// Slop added to every connection receive window, covering interrupt latency
/// and the uncertainty in when we take a packet to have ended
#define CONN_WIN_MARGIN_US 30

/// How early the receiver has to be told to start, in microseconds
///
/// Neither the anchor timer's interrupt nor rf_start_rx() is instantaneous:
/// the interrupt is taken, this file's code runs out of flash, and the radio
/// takes its time coming up. The receiver has to be listening before the
/// central's packet begins or its preamble is missed and nothing is received
/// at all. Measured on the bench: a 400 us lead still misses every event
/// after the first, 1000 us misses none. The window is widened by twice this,
/// since it opens early by the same amount.
#define CONN_RX_LEAD_US 1000

/// Air time quoted in an LL_LENGTH_RSP: the spec's minimum, which is a
/// 27 byte payload plus the 4 byte MIC an encrypted link would carry
#define CONN_MAX_TIME_US 328

/// How long after dropping a connection to resume advertising
#define CONN_CLOSE_DELAY_US 1000

/// Length of the integrity check the radio appends to an encrypted payload.
/// It is not in the buffer - the hardware adds it on the way out and strips
/// it on the way in - but it is on the air, so it comes out of the payload
/// budget the connection was told about.
#define CCM_MIC_LEN 4

/// L2CAP header: a two byte length and a two byte channel identifier
#define L2CAP_HDR_LEN 4

/// LLID field of a data PDU header
#define LLID_CONTINUATION   0x01
#define LLID_START          0x02
#define LLID_CONTROL        0x03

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

/// Sleep clock accuracy of the central, in ppm, worst case for each code
static const uint16_t sca_ppm[] = { 500, 250, 150, 100, 75, 50, 30, 20 };

/// Data PDU we send in each connection event
static uint8_t data_pdu[2 + CONN_MAX_PAYLOAD] __attribute__((aligned(4)));

/// How far encryption has got
typedef enum {
    ENC_OFF,        ///< the connection is in the clear
    ENC_RSP_SENT,   ///< we answered LL_ENC_REQ; the central encrypts from now
    ENC_STARTING,   ///< we asked to start; the central has yet to confirm
    ENC_ON,         ///< both directions are encrypted
} enc_state_t;

static enc_state_t enc_state;

/// The two packet counters of the encrypted connection. Each counts the
/// packets accepted in its direction: a retransmission repeats a counter
/// value, so the transmit one only moves once what we sent is acknowledged.
static uint64_t tx_count, rx_count;

/// The channels the connection's channel map leaves in use
static uint8_t used_chans[37];
static uint8_t num_used_chans;

/// Channel selection algorithm #1 carries the last unmapped channel forward
static uint8_t last_unmapped_chan;

/// The channel chosen for the connection event now in progress
static uint8_t conn_chan;

/// Connection events since we last heard from the central
static uint32_t conn_missed;

/// Half width of the receive window currently in use
static uint32_t conn_widening;

/// Width of the receive window currently on the air, so that a window which
/// expires knows how far the anchor timer has already run
static uint32_t conn_rx_window_us;

/// Sequence numbers: what we are sending, and what we expect to receive next
static bool conn_sn, conn_nesn;

/// True once the central has been heard from in this connection event
static bool conn_synced;

/// True when the next receive window is a transmit window, wider than usual:
/// the first event of the connection, and the first after an update
static bool conn_win_open;

/// The connection event counter, as the central counts it
static uint16_t conn_event_count;

/// Set to run the instant event's receive window rather than a normal one,
/// when a connection update has just moved it
static bool conn_resume_event;

/// What is loaded in the data PDU, held until the central acknowledges it
static uint8_t tx_llid;
static uint8_t tx_len;

/// An L2CAP frame on its way out. A frame can be longer than one data PDU
/// holds, so it is kept here and sent a fragment per connection event: the
/// first as a start PDU, the rest as continuations.
static uint8_t tx_frame[L2CAP_HDR_LEN + ATT_MTU];
static uint8_t tx_frame_len;    ///< length of the whole frame, 0 if none
static uint8_t tx_frame_sent;   ///< how much of it the central has taken

/// A channel map or connection update the central has scheduled, to be
/// applied at the connection event with the matching counter
static bool chan_map_pending;
static uint16_t chan_map_instant;
static uint8_t chan_map_next[5];
static bool update_pending;
static uint16_t update_instant;
static conn_params_t update_params;

/// Set when the central has terminated the connection, so that we drop it
/// once our acknowledgement has gone out
static bool conn_terminating;

static uint32_t adv_interval;
static uint8_t adv_chan_idx;
static adv_stage_t adv_stage;

ble_counters_t ble_counters = {0};

/// Events reported to the application, set from interrupt context and
/// cleared by the application once it has handled them
static volatile uint32_t ble_status_reg = 0;

uint32_t ble_status() {
    return ble_status_reg;
}

void ble_status_clear(uint32_t mask) {
    // Read modify write against an interrupt that only ever sets bits, so
    // clearing has to be atomic or an event could be lost
    __disable_irq();
    ble_status_reg &= ~mask;
    __enable_irq();
}

bool ble_encrypted() {
    return enc_state == ENC_ON;
}

void ble_status_set(uint32_t mask) {
    ble_status_reg |= mask;
}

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
    // Clear the header so a failed reception cannot show the last one's
    rx_buf[0] = 0;
    rx_buf[1] = 0;
    rf_set_chan(adv_chans[adv_chan_idx]);
    rf_set_tx_buf(adv_pdu);
    rf_start_tx();
    // Nothing closes the window on its own, so bound it here. The timer runs
    // from the start of the transmission, so it has to cover that too.
    rf_set_timer(TIMER_RX_WINDOW, PDU_AIR_TIME_US(adv_pdu[1]) + ADV_RX_WINDOW_US);
}

/// Move on to the next advertising channel, or schedule the next event.
///
/// This only ever arms the anchor timer; the radio is started from there. Two
/// of the three callers are completion callbacks, which may not start the
/// radio -- a transmission started from one is cancelled again the moment the
/// callback returns.
static void adv_advance() {
    rf_clear_timer(TIMER_RX_WINDOW);
    adv_chan_idx++;
    if(adv_chan_idx < sizeof(adv_chans)) {
        // Next channel of this advertising event, as soon as we can
        rf_set_timer(TIMER_ANCHOR, ADV_CHAN_GAP_US);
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
static void conn_accept();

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

static bool adv_on_tx_done() {
    if(adv_stage == ADV_STAGE_IND) {
        // Listen for a SCAN_REQ over the window that follows
        adv_stage = ADV_STAGE_SCAN_REQ;
        return true;
    }

    // Scan response sent; the event on this channel is over
    adv_advance();
    return false;
}

static bool adv_on_rx_done(bool crc_ok) {
    if(crc_ok) {
        ble_counters.rx_crc_ok++;
        ble_counters.last_hdr = rx_buf[0];
        ble_counters.last_len = rx_buf[1];
    }
    else {
        ble_counters.rx_crc_bad++;
        ble_counters.bad_hdr = rx_buf[0];
        ble_counters.bad_len = rx_buf[1];
    }

    if((rx_buf[0] & 0x0f) == PDU_CONNECT_IND) {
        // Whether or not it is for us, or even intact: knowing one arrived at
        // all separates "never heard it" from "heard it and turned it down"
        ble_counters.connect_seen++;
        ble_counters.creq_hdr = rx_buf[0];
        ble_counters.creq_len = rx_buf[1];
        ble_counters.creq_crc = crc_ok;
    }

    if(crc_ok && is_scan_req_for_us()) {
        // Turning around sends this T_IFS after the SCAN_REQ
        rf_clear_timer(TIMER_RX_WINDOW);
        ble_counters.scan_reqs++;
        adv_stage = ADV_STAGE_SCAN_RSP;
        rf_set_tx_buf(scan_rsp_pdu);
        return true;
    }

    if(crc_ok && is_connect_ind_for_us()) {
        // Connection requested; the advertising event ends here
        ble_counters.conn_reqs++;
        conn_accept();
        return false;
    }

    // Not for us: say nothing and move on
    adv_advance();
    return false;
}

static void adv_on_timer(uint8_t timer) {
    switch(timer) {
        case TIMER_ANCHOR:
            adv_tx_current();
            break;

        case TIMER_RX_WINDOW:
            // No SCAN_REQ arrived; shut the receiver down and carry on
            ble_counters.win_timeouts++;
            rf_cancel();
            adv_advance();
            break;
    }
}

/* --- Connections --- */

/// Expand the connection's channel map into the list of channels in use
static void conn_build_chan_list() {
    num_used_chans = 0;
    for(uint8_t c = 0; c < 37; c++) {
        if(conn.chan_map[c / 8] & (1 << (c % 8))) {
            used_chans[num_used_chans++] = c;
        }
    }
}

/// Channel selection algorithm #1: step the unmapped channel by the hop
/// increment, and remap it into the channels in use if it has been excluded
static uint8_t conn_next_chan() {
    last_unmapped_chan = (last_unmapped_chan + conn.hop) % 37;
    if(conn.chan_map[last_unmapped_chan / 8] & (1 << (last_unmapped_chan % 8))) {
        return last_unmapped_chan;
    }
    return used_chans[last_unmapped_chan % num_used_chans];
}

/// Half width of the receive window needed to cover the clock drift that
/// accumulates over the given number of connection intervals
static uint32_t conn_widening_for(uint32_t events) {
    uint32_t ppm = sca_ppm[conn.sca] + CONN_OWN_SCA_PPM;
    return (conn.interval_us / 1000) * ppm * events / 1000 + CONN_WIN_MARGIN_US;
}

/// Drop the connection and go back to advertising. Advertising restarts from
/// the anchor timer rather than from here, so that this is safe to call from
/// a completion callback, where the radio may not be started.
static void conn_close() {
    ble_counters.disconnects++;
    ble_status_set(BLE_STATUS_DISCONNECTED);
    rf_clear_timer(TIMER_RX_WINDOW);
    rf_cancel();
    enc_state = ENC_OFF;
    rf_crypt_off();
    rf_set_access_addr(ADV_ADDRESS);
    rf_set_crcinit(ADV_CRCINIT);
    ll_state = LL_STATE_ADVERTISING;
    adv_chan_idx = 0;
    rf_set_timer(TIMER_ANCHOR, CONN_CLOSE_DELAY_US);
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

    conn_build_chan_list();
    if(num_used_chans == 0 || conn.hop < 5 || conn.hop > 16) {
        // Unusable parameters; ignore the request and keep advertising
        ble_status_set(BLE_STATUS_ERROR);
        adv_advance();
        return;
    }

    last_unmapped_chan = 0;
    conn_sn = false;
    conn_nesn = false;
    conn_missed = 0;
    conn_win_open = true;
    conn_resume_event = false;
    chan_map_pending = false;
    update_pending = false;
    conn_terminating = false;
    tx_llid = LLID_CONTINUATION;
    tx_len = 0;
    tx_frame_len = 0;
    tx_frame_sent = 0;
    enc_state = ENC_OFF;
    rf_crypt_off();
    // The first connection event is event zero
    conn_event_count = 0xffff;
    conn_widening = conn_widening_for(1);

    // The confirm value covers the addresses that were on the air here: the
    // initiator's, from this PDU's header and payload, and our own, which we
    // only ever advertise as a random static address
    smp_conn_start(&rx_buf[2], (rx_buf[0] & PDU_TXADD_RANDOM) != 0,
                   own_addr, true);

    ll_state = LL_STATE_CONNECTED;
    ble_counters.connects++;
    ble_status_set(BLE_STATUS_CONNECTED);

    // The first connection event is anchored a fixed delay plus the window
    // offset after the end of the CONNECT_IND, which is where we are now.
    // Listening starts a window's width before that.
    rf_clear_timer(TIMER_RX_WINDOW);
    rf_set_timer(TIMER_ANCHOR, CONN_WIN_DELAY_US + conn.win_offset_us
                               - conn_widening - CONN_RX_LEAD_US);
}

/// Set the radio up to encrypt the packet we are about to send, if this
/// connection has got that far. Empty PDUs go in the clear and do not count.
static void conn_arm_tx() {
    if(enc_state == ENC_ON && tx_len != 0) rf_crypt_arm(true, tx_count);
}

/// Set the radio up to decrypt the packet we are about to receive. From the
/// moment the central has our LL_ENC_RSP everything it sends is encrypted,
/// except empty PDUs, which the hardware leaves alone.
static void conn_arm_rx() {
    if(enc_state != ENC_OFF) rf_crypt_arm(false, rx_count);
}

/// Refresh the header of the data PDU with the current sequence numbers. The
/// payload is whatever is loaded, which is an empty PDU unless a control
/// response is waiting to be acknowledged.
static void conn_load_pdu() {
    data_pdu[0] = tx_llid | (conn_nesn << 2) | (conn_sn << 3);
    data_pdu[1] = tx_len;
}

/// Load as much of the outgoing frame as a data PDU has room for. The check
/// takes four of those bytes once the link is encrypted.
static void conn_load_fragment() {
    uint8_t room = CONN_MAX_PAYLOAD;
    if(enc_state == ENC_ON) room -= CCM_MIC_LEN;

    uint8_t n = tx_frame_len - tx_frame_sent;
    if(n > room) n = room;

    ble_counters.frags++;
    memcpy(&data_pdu[2], &tx_frame[tx_frame_sent], n);
    tx_llid = (tx_frame_sent == 0) ? LLID_START : LLID_CONTINUATION;
    tx_len = n;
    tx_frame_sent += n;
}

/// Queue an L2CAP frame, which must not already be in progress. The first
/// fragment is not loaded here: the connection event does that, so that only
/// the interrupt ever touches the data PDU.
static void conn_send_frame(uint16_t cid, const uint8_t *payload, uint8_t len) {
    tx_frame[0] = len;
    tx_frame[1] = 0;
    tx_frame[2] = cid & 0xff;
    tx_frame[3] = cid >> 8;
    memcpy(&tx_frame[L2CAP_HDR_LEN], payload, len);

    tx_frame_len = L2CAP_HDR_LEN + len;
    tx_frame_sent = 0;
}

/// Load a control PDU of the given payload length for transmission
static void conn_load_control(uint8_t len) {
    tx_llid = LLID_CONTROL;
    tx_len = len;
}

/// Build the response to a received LL control PDU into the data PDU
static void conn_handle_control(uint8_t len) {
    if(len < 1) return;
    const uint8_t *req = &rx_buf[2];
    uint8_t *rsp = &data_pdu[2];

    ble_counters.ctrl_rx++;
    ble_counters.ctrl_op = req[0];

    switch(req[0]) {
        case LL_TERMINATE_IND:
            // Acknowledge, then drop the connection once that has gone out
            conn_terminating = true;
            break;

        case LL_FEATURE_REQ:
        case LL_PERIPHERAL_FEATURE_REQ:
            // Only one optional feature supported: encryption
            rsp[0] = LL_FEATURE_RSP;
            rsp[1] = LL_FEATURE_LE_ENCRYPTION;
            memset(&rsp[2], 0, 7);
            conn_load_control(9);
            break;

        case LL_VERSION_IND:
            rsp[0] = LL_VERSION_IND;
            rsp[1] = LL_VERSNR;
            rsp[2] = LL_COMPANY_ID & 0xff;
            rsp[3] = LL_COMPANY_ID >> 8;
            rsp[4] = 0;
            rsp[5] = 0;
            conn_load_control(6);
            break;

        case LL_LENGTH_REQ:
            // We neither send nor accept more than the default packet length
            rsp[0] = LL_LENGTH_RSP;
            rsp[1] = CONN_MAX_PAYLOAD;
            rsp[2] = 0;
            rsp[3] = CONN_MAX_TIME_US & 0xff;
            rsp[4] = CONN_MAX_TIME_US >> 8;
            rsp[5] = CONN_MAX_PAYLOAD;
            rsp[6] = 0;
            rsp[7] = CONN_MAX_TIME_US & 0xff;
            rsp[8] = CONN_MAX_TIME_US >> 8;
            conn_load_control(9);
            break;

        case LL_ENC_REQ: {
            // Opcode, then the key identifiers, then the central's half of
            // the diversifier and of the initialization vector
            if(len < 23) break;

            ble_counters.enc_reqs++;

            // The key is named by the random number and diversifier that
            // follow the opcode; both are zero at the end of pairing
            uint8_t ltk[16];
            if(!smp_get_enc_key(&req[1], &req[9], ltk)) {
                // Nothing was paired, so there is no key to start with
                ble_counters.key_missing++;
                rsp[0] = LL_REJECT_IND;
                rsp[1] = LL_ERR_PIN_OR_KEY_MISSING;
                conn_load_control(2);
                break;
            }

            // Both halves of each value, ours picked at random, the
            // central's as it sent them
            uint8_t skd[16], iv[8];
            memcpy(&skd[0], &req[11], 8);
            rand_bytes(&skd[8], 8);
            memcpy(&iv[0], &req[19], 4);
            rand_bytes(&iv[4], 4);

            // The radio derives the session key itself, so it takes the long
            // term key and the diversifier as they are
            rf_crypt_set_key(ltk, skd, iv);
            tx_count = 0;
            rx_count = 0;

            rsp[0] = LL_ENC_RSP;
            memcpy(&rsp[1], &skd[8], 8);
            memcpy(&rsp[9], &iv[4], 4);
            conn_load_control(13);

            // This answer goes out in the clear, but everything the central
            // sends after receiving it is encrypted
            enc_state = ENC_RSP_SENT;
            break;
        }

        case LL_START_ENC_RSP:
            if(enc_state != ENC_STARTING) break;
            // Encrypted, and it checked out, so the central has the same key.
            // Our answer is the first thing we encrypt.
            enc_state = ENC_ON;
            ble_status_set(BLE_STATUS_ENCRYPTED);
            rsp[0] = LL_START_ENC_RSP;
            conn_load_control(1);
            break;

        case LL_PING_REQ:
            rsp[0] = LL_PING_RSP;
            conn_load_control(1);
            break;

        case LL_CHANNEL_MAP_IND:
            if(len < 8) break;
            memcpy(chan_map_next, &req[1], 5);
            chan_map_instant = req[6] | (req[7] << 8);
            chan_map_pending = true;
            break;

        case LL_CONNECTION_UPDATE_IND:
            if(len < 12) break;
            update_params = conn;
            update_params.win_size_us = req[1] * CONN_UNIT_US;
            update_params.win_offset_us = (req[2] | (req[3] << 8)) * CONN_UNIT_US;
            update_params.interval_us = (req[4] | (req[5] << 8)) * CONN_UNIT_US;
            update_params.latency = req[6] | (req[7] << 8);
            update_params.timeout_us = (req[8] | (req[9] << 8)) * 10000;
            update_instant = req[10] | (req[11] << 8);
            update_pending = true;
            break;

        case LL_FEATURE_RSP:
        case LL_LENGTH_RSP:
        case LL_PING_RSP:
        case LL_UNKNOWN_RSP:
            // Answers to things we never asked; nothing to say back
            break;

        default:
            rsp[0] = LL_UNKNOWN_RSP;
            rsp[1] = req[0];
            conn_load_control(2);
            break;
    }
}

/// Hand an L2CAP frame to whichever protocol owns its channel, and load the
/// answer, if there is one, for transmission in this connection event
static void l2cap_recv(const uint8_t *frame, uint8_t len) {
    if(len < L2CAP_HDR_LEN) return;

    uint16_t payload_len = frame[0] | (frame[1] << 8);
    uint16_t cid = frame[2] | (frame[3] << 8);

    // The client was told our packets hold no more than a default ATT PDU,
    // so a frame that does not fit in one is not one we can reassemble
    if(payload_len + L2CAP_HDR_LEN > len) {
        ble_status_set(BLE_STATUS_ERROR);
        return;
    }

    // The answer is built at full MTU and fragmented on the way out, so the
    // room in one data PDU does not limit it
    const uint8_t *payload = &frame[L2CAP_HDR_LEN];
    uint8_t *out = &tx_frame[L2CAP_HDR_LEN];
    uint8_t out_max = ATT_MTU;
    uint8_t n = 0;

    switch(cid) {
        case L2CAP_CID_ATT:
            n = gatt_att_request(payload, payload_len, out, out_max);
            break;

        case L2CAP_CID_SMP:
            ble_counters.smp_rx++;
            ble_counters.smp_op = payload_len ? payload[0] : 0;
            n = smp_request(payload, payload_len, out, out_max);
            if(n) {
                ble_counters.smp_rsp = out[0];
                if(out[0] == SMP_PAIRING_FAILED) ble_counters.smp_err = out[1];
            }
            break;

        default:
            break;
    }

    if(n == 0) return;

    // The response is already sitting in the frame buffer's payload
    tx_frame[0] = n;
    tx_frame[1] = 0;
    tx_frame[2] = cid & 0xff;
    tx_frame[3] = cid >> 8;
    tx_frame_len = L2CAP_HDR_LEN + n;
    tx_frame_sent = 0;
    conn_load_fragment();
}

bool ble_send_l2cap(uint16_t cid, const uint8_t *data, uint8_t len) {
    if(len > ATT_MTU) return false;

    // The connection event that carries this runs from interrupt context and
    // owns the data PDU. Queueing the frame is all we may do from here: the
    // radio can already be armed with a PDU whose header says how long it is,
    // so loading a fragment now would put our payload behind a header that
    // does not describe it, and the acknowledgement of that packet would then
    // retire a frame that never went out.
    bool sent = false;
    __disable_irq();
    if(ll_state == LL_STATE_CONNECTED && tx_len == 0 && tx_frame_len == 0) {
        conn_send_frame(cid, data, len);
        ble_counters.l2cap_tx++;
        sent = true;
    }
    else {
        ble_counters.l2cap_busy++;
    }
    __enable_irq();
    return sent;
}

/// Open the receive window of a connection event
static void conn_start_event() {
    if(conn_resume_event) {
        // Second entry for the instant event of a connection update, whose
        // window an update moved; the channel is already chosen
        conn_resume_event = false;
    }
    else {
        ble_counters.conn_events++;
        conn_event_count++;

        if(chan_map_pending && conn_event_count == chan_map_instant) {
            memcpy(conn.chan_map, chan_map_next, 5);
            conn_build_chan_list();
            chan_map_pending = false;
        }

        conn_chan = conn_next_chan();

        if(update_pending && conn_event_count == update_instant) {
            // The updated parameters take effect from this event, whose
            // window starts a fixed delay and the new offset after the
            // anchor we are sitting a widening short of
            uint32_t delay = conn_widening + CONN_WIN_DELAY_US;
            conn = update_params;
            update_pending = false;
            conn_win_open = true;
            conn_widening = conn_widening_for(1);
            conn_resume_event = true;
            rf_clear_timer(TIMER_RX_WINDOW);
            rf_set_timer(TIMER_ANCHOR,
                         delay + conn.win_offset_us - conn_widening);
            return;
        }
    }

    conn_synced = false;

    rf_set_chan(conn_chan);
    rf_set_access_addr(conn.access_addr);
    rf_set_crcinit(conn.crc_init);

    // Ready whatever we owe the central, an empty PDU if nothing
    conn_load_pdu();
    rf_set_tx_buf(data_pdu);
    rf_set_rx_buf(rx_buf);
    conn_arm_rx();
    rf_start_rx();

    // Nominal timing until the central's packet tells us where the anchor
    // really was. Both timers run from here, the start of the window.
    rf_set_timer(TIMER_ANCHOR, conn.interval_us);
    conn_rx_window_us = 2 * conn_widening + 2 * CONN_RX_LEAD_US
                        + PDU_AIR_TIME_US(CONN_MAX_PAYLOAD);
    if(conn_win_open) {
        conn_rx_window_us += conn.win_size_us;
        conn_win_open = false;
    }
    rf_set_timer(TIMER_RX_WINDOW, conn_rx_window_us);
}

static bool conn_on_rx_done(bool crc_ok) {
    if(!crc_ok) {
        // Nothing trustworthy to reply to, and nothing to resynchronize on
        return false;
    }

    if(!conn_synced) {
        // The central's packet started at the anchor point, so the next
        // anchor is one interval on from the start of this packet
        conn_synced = true;
        conn_missed = 0;
        conn_widening = conn_widening_for(1);
        rf_clear_timer(TIMER_RX_WINDOW);
        rf_set_timer(TIMER_ANCHOR, conn.interval_us
                     - PDU_AIR_TIME_US(rx_buf[1]) - conn_widening
                     - CONN_RX_LEAD_US);
    }

    bool sn = (rx_buf[0] >> 3) & 1;
    bool nesn = (rx_buf[0] >> 2) & 1;

    if(nesn != conn_sn) {
        // What we sent was acknowledged, so we need not hold on to it. If it
        // was encrypted it has now been used up, and the next packet gets the
        // next counter value.
        conn_sn = nesn;
        if(enc_state == ENC_ON && tx_len != 0) tx_count++;
        tx_llid = LLID_CONTINUATION;
        tx_len = 0;

        // The central has taken all of the frame, so the buffer is free again
        if(tx_frame_sent == tx_frame_len) {
            tx_frame_len = 0;
            tx_frame_sent = 0;
        }
    }

    if(sn == conn_nesn) {
        // Empty PDUs are sent in the clear and carry no check; everything
        // else the central sends is encrypted once it has our LL_ENC_RSP
        if(enc_state != ENC_OFF && rx_buf[1] != 0) {
            // The payload has been decrypted in place either way, so the
            // verdict has to be asked before any of it is believed
            if(!rf_crypt_mic_ok(rx_buf)) {
                // Not from whoever we think we are talking to, or corrupted
                // past the CRC: leave it unacknowledged and say nothing. The
                // counter stays put, since nothing was accepted.
                ble_counters.mic_fails++;
                conn_load_pdu();
                conn_arm_tx();
                rf_set_tx_buf(data_pdu);
                return true;
            }
            rx_count++;
        }

        // New data rather than a retransmission; acknowledge it
        conn_nesn = !conn_nesn;
        ble_counters.conn_rx++;

        // Only answer once the last answer is off our hands. A central will
        // not ask again before acknowledging, so this only drops requests
        // that were out of turn anyway.
        if(rx_buf[1] == 0) {
            // An empty PDU carries no request, so there is nothing to answer
            // and nothing to drop; it is only here to keep the link ticking
        }
        else if(tx_len != 0 || tx_frame_len != 0) {
            // Something arrived that we have no room to answer, either
            // because the last answer is unacknowledged or because it is a
            // frame we have not finished sending
            ble_counters.drops++;
            ble_counters.drop_hdr = rx_buf[0];
            ble_counters.drop_op = rx_buf[1] ? rx_buf[2] : 0;
            ble_status_set(BLE_STATUS_ERROR);
        }
        else {
            switch(rx_buf[0] & 0x03) {
                case LLID_CONTROL:
                    conn_handle_control(rx_buf[1]);
                    break;

                case LLID_START:
                    l2cap_recv(&rx_buf[2], rx_buf[1]);
                    break;

                default:
                    // A continuation fragment of a frame we never expected
                    break;
            }
        }
    }

    // Once our LL_ENC_RSP has been acknowledged, ask to start encrypting.
    // This request is the last thing we send in the clear.
    if(enc_state == ENC_RSP_SENT && tx_len == 0) {
        data_pdu[2] = LL_START_ENC_REQ;
        conn_load_control(1);
        enc_state = ENC_STARTING;
    }

    // Once the link is encrypted, hand over the keys pairing agreed to
    // distribute, one frame at a time as the buffer comes free
    if(enc_state == ENC_ON && tx_len == 0 && tx_frame_len == 0) {
        uint8_t pdu[SMP_KEY_PDU_LEN];
        uint8_t n = smp_next_key_pdu(pdu, sizeof(pdu));
        if(n) conn_send_frame(L2CAP_CID_SMP, pdu, n);
    }

    // Nothing else has claimed the PDU and a frame is still going out: the
    // next fragment of it rides this event
    if(tx_len == 0 && tx_frame_len != 0) conn_load_fragment();

    // The handshake only ever moves on in here, so this is the one place it
    // has to be published for the application to read
    ble_counters.enc_state = enc_state;

    conn_load_pdu();
    conn_arm_tx();
    rf_set_tx_buf(data_pdu);
    return true;
}

static bool conn_on_tx_done() {
    if(conn_terminating) {
        conn_close();
        return false;
    }

    bool more_data = (rx_buf[0] >> 4) & 1;
    if(!more_data) {
        // Neither side has anything else to say this connection event
        return false;
    }

    // Listen for the central's next packet, bounding the wait as before
    rf_set_timer(TIMER_RX_WINDOW,
                 RF_T_IFS + PDU_AIR_TIME_US(CONN_MAX_PAYLOAD) + CONN_WIN_MARGIN_US);
    conn_arm_rx();
    return true;
}

static void conn_on_timer(uint8_t timer) {
    switch(timer) {
        case TIMER_ANCHOR:
            conn_start_event();
            break;

        case TIMER_RX_WINDOW:
            rf_cancel();
            ble_counters.conn_misses++;
            if(conn_synced) {
                // The event is simply over; the anchor is already scheduled
                break;
            }

            conn_missed++;
            if(conn_missed * conn.interval_us >= conn.timeout_us) {
                conn_close();
                break;
            }

            // Widen the next window to cover the drift we have accumulated,
            // which also means opening it earlier. The anchor timer has been
            // running since the start of this window.
            uint32_t widened = conn_widening_for(conn_missed + 1);
            uint32_t delta = widened - conn_widening;
            conn_widening = widened;
            rf_set_timer(TIMER_ANCHOR,
                         conn.interval_us - conn_rx_window_us - delta);
            break;
    }
}

/* --- Radio callbacks --- */

bool rf_on_tx_done() {
    ble_counters.tx_irqs++;
    switch(ll_state) {
        case LL_STATE_ADVERTISING: return adv_on_tx_done();
        case LL_STATE_CONNECTED:   return conn_on_tx_done();
        default:                   return false;
    }
}

bool rf_on_rx_done(bool crc_ok) {
    // No entropy source has been found on this part yet; the noise in the
    // signal strength is what stands in for one
    rand_mix(rf_last_rssi());

    ble_counters.rx_irqs++;
    switch(ll_state) {
        case LL_STATE_ADVERTISING: return adv_on_rx_done(crc_ok);
        case LL_STATE_CONNECTED:   return conn_on_rx_done(crc_ok);
        default:                   return false;
    }
}

void rf_on_timer(uint8_t timer) {
    ble_counters.timer_irqs++;
    switch(ll_state) {
        case LL_STATE_ADVERTISING: adv_on_timer(timer); break;
        case LL_STATE_CONNECTED:   conn_on_timer(timer); break;
        default: break;
    }
}

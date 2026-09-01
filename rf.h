#ifndef __RF_H__
#define __RF_H__

#include <stdint.h>
#include <stdbool.h>

/// Maximum PDU size (2 byte header + 255 byte payload)
#define RF_MAX_PDU  257

/**
 * Inter Frame Space, in microseconds
 * 
 * The mandated gap between the end of one packet and the start of its reply.
 */
#define RF_T_IFS 150

/**
 * Initialize the BLE radio
 * 
 * Must be called prior to any other RF functions.
 */
void rf_init();

/**
 * Set BLE channel
 * 
 * Configures RF frequency and whitening.
 * 
 * @param chan BLE channel index (0-39)
 */
void rf_set_chan(uint8_t chan);

/**
 * Set the access address
 * 
 * Used for both TX and RX
 * 
 * @param addr 32-bit access address
 */
void rf_set_access_addr(uint32_t addr);

/**
 * Set the initial CRC register value
 * 
 * @param init 24-bit initial value
 */
void rf_set_crcinit(uint32_t init);

/**
 * Set a timer to fire after a delay
 * 
 * @param timer index of the timer to set (0-1)
 * @param micros time from now in microseconds
 */
void rf_set_timer(uint8_t timer, uint32_t micros);

/**
 * Cancel a pending timer
 * 
 * @param timer index of the timer to cancel (0-1)
 */
void rf_clear_timer(uint8_t timer);

/**
 * Set the buffer to transmit from
 * 
 * The buffer must remain valid until the transmission completes.
 * The length transmitted is the length byte of the PDU header.
 * 
 * @param buf PDU to transmit, starting with the 2-byte header
 */
void rf_set_tx_buf(const uint8_t *buf);

/**
 * Set the buffer to receive into
 * 
 * The buffer must remain valid until the reception completes.
 * 
 * @param buf destination for received PDUs, at least RF_MAX_PDU bytes
 */
void rf_set_rx_buf(uint8_t *buf);

/**
 * Transmit the PDU in the TX buffer on the current channel
 * 
 * Starts a packet sequence and returns immediately.
 * rf_on_tx_done() is called from interrupt context once the packet has been sent
 */
void rf_start_tx();

/**
 * Receive a single PDU on the current channel
 * 
 * Starts a packet sequence and returns immediately. 
 * rf_on_rx_done() is called from interrupt context when a packet arrives.
 */
void rf_start_rx();

/**
 * Set the keys for an encrypted connection
 *
 * All three arguments are in the order they went over the air.
 *
 * @param ltk the long term key
 * @param skd the session key diversifier, the central's half first
 * @param iv the initialization vector, the central's half first
 */
void rf_crypt_set_key(const uint8_t ltk[16], const uint8_t skd[16],
                      const uint8_t iv[8]);

/**
 * Encrypt or decrypt the next packet
 *
 * @param tx true to encrypt the next transmission, false to decrypt the next
 *           reception
 * @param counter the packet counter for this direction, 39 bits
 */
void rf_crypt_arm(bool tx, uint64_t counter);

/**
 * Stop routing packets through the AES block
 *
 * Cancels any arm that has not been consumed.
 */
void rf_crypt_off();

/**
 * Check the integrity check of a decrypted reception
 *
 * @param buf the buffer the packet was received into
 * @return true if the packet passed MIC
 */
bool rf_crypt_mic_ok(const uint8_t *buf);

/**
 * Abort any in-progress or pending TX or RX and idle the radio
 * 
 * May be called from on_done callbacks
 */
void rf_cancel();

/**
 * Get the signal strength of the most recent reception
 *
 * Sampled by the driver on every reception, whether or not the CRC checked
 * out, and valid until the next one.
 *
 * @return the received signal strength, in dBm
 */
int8_t rf_last_rssi();

/* --- Callbacks, implemented by the link layer (ble.c) --- */

/**
 * Called from interrupt context when a transmission completes
 * 
 * The turnaround is armed in hardware, so the sequence continues at RF_T_IFS
 * however long this takes to decide. Set the buffer for the next packet with
 * rf_set_rx_buf() before returning.
 * 
 * @return true to turn around and receive, false to end the sequence
 */
bool rf_on_tx_done();

/**
 * Called from interrupt context when a reception completes
 * 
 * The turnaround is armed in hardware, so the sequence continues at RF_T_IFS
 * however long this takes to decide. Choose what to send with
 * rf_set_tx_buf() before returning.
 * 
 * The PDU is in the buffer set by rf_set_rx_buf(); its length is the length
 * byte of its header.
 * 
 * @param crc_ok true if the CRC checked out
 * @return true to turn around and transmit, false to end the sequence
 */
bool rf_on_rx_done(bool crc_ok);

/**
 * Called from interrupt context when a timer set by rf_set_timer() expires
 * 
 * @param timer index of the timer that fired
 */
void rf_on_timer(uint8_t timer);

#endif

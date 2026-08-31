#ifndef __AES_H__
#define __AES_H__

#include <stdint.h>

/// Size of an AES block, in bytes
#define AES_BLOCK_SIZE 16

/**
 * Encrypt one block with AES-128
 *
 * Plain ECB, in FIPS-197 byte order: key[0] is key byte 0. The security
 * functions in the Bluetooth spec number their arguments the other way round,
 * so a caller working from the spec has to reverse them itself.
 *
 * The hardware keeps the key in registers between calls, so a run of blocks
 * under one key costs no more than the data traffic.
 *
 * @param key the 128-bit key
 * @param in the block to encrypt
 * @param out the result; may alias in
 */
void aes_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

/**
 * Decrypt one block with AES-128
 *
 * @param key the 128-bit key
 * @param in the block to decrypt
 * @param out the result; may alias in
 */
void aes_decrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]);

/**
 * Get 32 random bits
 *
 * Stands in for a hardware entropy source, which has not been found on this
 * part yet. This is an LFSR stirred with the signal strength of received
 * packets: fine for getting the pairing exchange to run, not fit to key
 * anything that has to stay secret.
 *
 * @return the next 32 bits of the sequence
 */
uint32_t rand32();

/**
 * Fill a buffer with random bytes
 *
 * @param buf destination
 * @param len number of bytes to write
 */
void rand_bytes(uint8_t *buf, uint8_t len);

/**
 * Stir the random state with the signal strength of a received packet
 *
 * Called from interrupt context by the radio driver, once per reception.
 *
 * @param rssi the received signal strength, in dBm
 */
void rand_mix(int8_t rssi);

#endif

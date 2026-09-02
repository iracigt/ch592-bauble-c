#ifndef __SMP_H__
#define __SMP_H__

#include <stdint.h>
#include <stdbool.h>

/// SMP opcodes
#define SMP_PAIRING_REQ             0x01
#define SMP_PAIRING_RSP             0x02
#define SMP_PAIRING_CONFIRM         0x03
#define SMP_PAIRING_RANDOM          0x04
#define SMP_PAIRING_FAILED          0x05
#define SMP_ENCRYPTION_INFO         0x06
#define SMP_MASTER_IDENT            0x07

/// SMP error codes
#define SMP_ERR_OOB_NOT_AVAILABLE   0x02
#define SMP_ERR_AUTH_REQUIREMENTS   0x03
#define SMP_ERR_CONFIRM_FAILED      0x04
#define SMP_ERR_PAIRING_NOT_SUPPORTED 0x05
#define SMP_ERR_ENCRYPTION_KEY_SIZE 0x06
#define SMP_ERR_CMD_NOT_SUPPORTED   0x07
#define SMP_ERR_UNSPECIFIED         0x08

/// Length of an encryption key, in bytes
#define SMP_KEY_LEN 16

/// Longest key distribution PDU: the opcode and the long term key
#define SMP_KEY_PDU_LEN (1 + SMP_KEY_LEN)

/**
 * Tell the pairing code who is on the other end of a new connection
 *
 * The addresses go into the confirm value, so they have to be the ones that
 * were on the air in the connection request.
 *
 * @param peer_addr the initiator's address, little endian
 * @param peer_random true if that address is a random address
 * @param own_addr our own advertising address, little endian
 * @param own_random true if that address is a random address
 */
void smp_conn_start(const uint8_t peer_addr[6], bool peer_random,
                    const uint8_t own_addr[6], bool own_random);

/**
 * Handle a PDU received on the SMP channel
 *
 * @param req the SMP PDU, starting with its opcode
 * @param len length of the PDU
 * @param rsp buffer for the response, starting with its opcode
 * @param rsp_max space available for the response
 * @return length of the response, or 0 if there is nothing to send back
 */
uint8_t smp_request(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max);

/**
 * Fetch the key the central is asking to encrypt with
 *
 * The pairing exchange's own short term key is the one asked for with both
 * identifiers zero, which is what happens at the end of pairing. Anything
 * else is a reconnection, and has to match the bond pairing left behind.
 *
 * @param rand the random number from the encryption request
 * @param ediv the diversifier from the encryption request
 * @param key where to put the key, least significant byte first
 * @return true if there is a key for those identifiers
 */
bool smp_get_enc_key(const uint8_t rand[8], const uint8_t ediv[2],
                     uint8_t key[SMP_KEY_LEN]);

/**
 * Take the next key the pairing agreed to distribute
 *
 * The keys go to the central over the encrypted link once pairing is done,
 * one PDU at a time, which is what makes the bond it keeps. There is nothing
 * to send unless the central asked to bond.
 *
 * @param out buffer for the PDU, starting with its opcode
 * @param max space available, at least SMP_KEY_PDU_LEN
 * @return length of the PDU, or 0 if there is nothing left to send
 */
uint8_t smp_next_key_pdu(uint8_t *out, uint8_t max);

#endif

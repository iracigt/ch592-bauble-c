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

/// SMP error codes
#define SMP_ERR_OOB_NOT_AVAILABLE   0x02
#define SMP_ERR_AUTH_REQUIREMENTS   0x03
#define SMP_ERR_CONFIRM_FAILED      0x04
#define SMP_ERR_PAIRING_NOT_SUPPORTED 0x05
#define SMP_ERR_ENCRYPTION_KEY_SIZE 0x06
#define SMP_ERR_CMD_NOT_SUPPORTED   0x07
#define SMP_ERR_UNSPECIFIED         0x08

/// Length of a short term key, in bytes
#define SMP_KEY_LEN 16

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
 * Fetch the short term key the pairing exchange arrived at
 *
 * Valid once the random values have been exchanged, which is where the
 * central starts encryption.
 *
 * @param stk where to put the key, least significant byte first
 * @return true if pairing has got far enough for there to be one
 */
bool smp_get_stk(uint8_t stk[SMP_KEY_LEN]);

#endif

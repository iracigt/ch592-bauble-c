#ifndef __CCM_H__
#define __CCM_H__

#include <stdint.h>
#include <stdbool.h>

/// Length of the message integrity check appended to an encrypted payload
#define CCM_MIC_LEN 4

/// The state of one direction pair of an encrypted connection
typedef struct {
    uint8_t key[16];    ///< session key, in the order the block cipher wants
    uint8_t iv[8];      ///< initialization vector, as it went over the air
    uint64_t tx_count;  ///< packets we have encrypted
    uint64_t rx_count;  ///< packets we have decrypted
} ccm_t;

/**
 * Derive the session key from the long term key and the diversifier
 *
 * @param ltk the long term key, least significant byte first
 * @param skd the session key diversifier, the central's half first
 * @param key where to put the session key, ready for ccm_start()
 */
void ccm_session_key(const uint8_t ltk[16], const uint8_t skd[16], uint8_t key[16]);

/**
 * Begin encrypting a connection
 *
 * Both packet counters start at zero, as they must at the start of every
 * encrypted connection.
 *
 * @param ccm the state to set up
 * @param key the session key from ccm_session_key()
 * @param iv the initialization vector, the central's half first
 */
void ccm_start(ccm_t *ccm, const uint8_t key[16], const uint8_t iv[8]);

/**
 * Encrypt a data PDU payload in place and append its integrity check
 *
 * @param ccm the connection's state
 * @param hdr the PDU header; only the bits that do not change on
 *            retransmission are covered
 * @param payload the payload, with room for four more bytes
 * @param len length of the payload
 * @return the length to send, four more than it was
 */
uint8_t ccm_encrypt(ccm_t *ccm, uint8_t hdr, uint8_t *payload, uint8_t len);

/**
 * Check and decrypt a received data PDU payload in place
 *
 * @param ccm the connection's state
 * @param hdr the PDU header
 * @param payload the payload, ending with its integrity check
 * @param len length of the payload, including the integrity check
 * @param out_len where to put the length of the plaintext
 * @return true if the integrity check passed; the payload is only decrypted
 *         then, and the packet must be dropped otherwise
 */
bool ccm_decrypt(ccm_t *ccm, uint8_t hdr, uint8_t *payload, uint8_t len,
                 uint8_t *out_len);

#endif

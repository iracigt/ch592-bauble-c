#include "ccm.h"

#include <string.h>

#include "aes.h"

/**
 * AES-CCM as the link layer uses it.
 *
 * The hardware has a CCM mode of its own, but it is wired to the link layer
 * and has not been worked out, so this drives the plain block cipher: CCM is
 * a CBC-MAC for the integrity check and counter mode for the payload, and
 * both are built out of encryptions.
 *
 * Values here are in the order the block cipher wants, which is the reverse
 * of the order the keys and the diversifier arrive in.
 */

/// Direction bit of the nonce: set for packets the central sent
#define CCM_DIR_CENTRAL 0x80

/// Header bits that change when a PDU is retransmitted, and so cannot be
/// covered by the integrity check: NESN, SN and MD
#define CCM_HDR_MASK 0xE3

/// First block: flags, then the nonce, then the payload length. The flags say
/// there is one block of additional data, a four byte check, and a two byte
/// length.
#define CCM_B0_FLAGS 0x49

/// Counter blocks carry the same two byte length field and nothing else
#define CCM_A_FLAGS 0x01

static void reverse16(const uint8_t in[16], uint8_t out[16]) {
    for(int i = 0; i < 16; i++) out[i] = in[15 - i];
}

static void xor_block(uint8_t dst[16], const uint8_t src[16]) {
    for(int i = 0; i < 16; i++) dst[i] ^= src[i];
}

void ccm_session_key(const uint8_t ltk[16], const uint8_t skd[16], uint8_t key[16]) {
    uint8_t k[16], d[16];
    reverse16(ltk, k);
    reverse16(skd, d);
    aes_encrypt(k, d, key);
}

void ccm_start(ccm_t *ccm, const uint8_t key[16], const uint8_t iv[8]) {
    memcpy(ccm->key, key, 16);
    memcpy(ccm->iv, iv, 8);
    ccm->tx_count = 0;
    ccm->rx_count = 0;
}

/// Fill in the thirteen nonce bytes shared by every block of one packet
static void ccm_nonce(const ccm_t *ccm, uint8_t *nonce, uint64_t count,
                      bool from_central) {
    for(int i = 0; i < 5; i++) nonce[i] = count >> (8 * i);
    nonce[4] = (nonce[4] & 0x7f) | (from_central ? CCM_DIR_CENTRAL : 0);
    memcpy(&nonce[5], ccm->iv, 8);
}

/// Run the CBC-MAC over the header and payload, leaving the check in mac
static void ccm_mac(const ccm_t *ccm, const uint8_t nonce[13], uint8_t hdr,
                    const uint8_t *payload, uint8_t len, uint8_t mac[16]) {
    uint8_t block[16];

    // B0: the flags, the nonce and the length of what is being protected
    block[0] = CCM_B0_FLAGS;
    memcpy(&block[1], nonce, 13);
    block[14] = 0;
    block[15] = len;
    aes_encrypt(ccm->key, block, mac);

    // B1: the length of the additional data, then the data itself, which is
    // the one header byte, padded out with zeros
    memset(block, 0, sizeof(block));
    block[1] = 1;
    block[2] = hdr & CCM_HDR_MASK;
    xor_block(mac, block);
    aes_encrypt(ccm->key, mac, mac);

    // Then the payload, in whole blocks, the last one zero padded
    for(uint8_t off = 0; off < len; off += 16) {
        uint8_t n = len - off;
        if(n > 16) n = 16;
        memset(block, 0, sizeof(block));
        memcpy(block, &payload[off], n);
        xor_block(mac, block);
        aes_encrypt(ccm->key, mac, mac);
    }
}

/// Exclusive-or the payload with the counter mode key stream, and hand back
/// the first block of it, which is what the integrity check is masked with
static void ccm_crypt(const ccm_t *ccm, const uint8_t nonce[13],
                      uint8_t *payload, uint8_t len, uint8_t s0[16]) {
    uint8_t block[16], s[16];

    block[0] = CCM_A_FLAGS;
    memcpy(&block[1], nonce, 13);

    block[14] = 0;
    block[15] = 0;
    aes_encrypt(ccm->key, block, s0);

    for(uint8_t off = 0, i = 1; off < len; off += 16, i++) {
        block[14] = 0;
        block[15] = i;
        aes_encrypt(ccm->key, block, s);

        uint8_t n = len - off;
        if(n > 16) n = 16;
        for(uint8_t j = 0; j < n; j++) payload[off + j] ^= s[j];
    }
}

uint8_t ccm_encrypt(ccm_t *ccm, uint8_t hdr, uint8_t *payload, uint8_t len) {
    uint8_t nonce[13], mac[16], s0[16];

    ccm_nonce(ccm, nonce, ccm->tx_count, false);
    ccm->tx_count++;

    // The check is taken over the plaintext, then encrypted along with it
    ccm_mac(ccm, nonce, hdr, payload, len, mac);
    ccm_crypt(ccm, nonce, payload, len, s0);

    for(int i = 0; i < CCM_MIC_LEN; i++) payload[len + i] = mac[i] ^ s0[i];
    return len + CCM_MIC_LEN;
}

bool ccm_decrypt(ccm_t *ccm, uint8_t hdr, uint8_t *payload, uint8_t len,
                 uint8_t *out_len) {
    uint8_t nonce[13], mac[16], s0[16];

    if(len < CCM_MIC_LEN) return false;
    len -= CCM_MIC_LEN;

    ccm_nonce(ccm, nonce, ccm->rx_count, true);

    // Decrypting is the same key stream, and the check can only be worked out
    // once the plaintext is back
    ccm_crypt(ccm, nonce, payload, len, s0);
    ccm_mac(ccm, nonce, hdr, payload, len, mac);

    for(int i = 0; i < CCM_MIC_LEN; i++) {
        if(payload[len + i] != (mac[i] ^ s0[i])) {
            // Leave the counter alone: nothing was accepted, so nothing was
            // received as far as the sequence is concerned
            ccm_crypt(ccm, nonce, payload, len, s0);
            return false;
        }
    }

    ccm->rx_count++;
    *out_len = len;
    return true;
}

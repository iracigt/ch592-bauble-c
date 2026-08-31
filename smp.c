#include "smp.h"

#include <string.h>

#include "aes.h"

/**
 * Legacy pairing, Just Works, peripheral side.
 *
 * Just Works is legacy pairing with a temporary key of zero, so there is no
 * passkey to show and no protection against a man in the middle. It is what a
 * device with no display and no keyboard can do, which is what this is.
 *
 * LE Secure Connections would be better, but it needs P-256, which is a great
 * deal more work than the block cipher the hardware gives us.
 *
 * Everything here is in the byte order it has on the air, least significant
 * byte first. The security functions in the spec are written the other way
 * round, so the block cipher is wrapped to reverse its arguments.
 */

/// Pairing request and response are an opcode and six parameter bytes
#define SMP_PAIRING_PDU_LEN 7

/// Our IO capability: no display and no keyboard, so Just Works it is
#define SMP_IO_NO_INPUT_NO_OUTPUT   0x03

/// Out of band data is not available
#define SMP_OOB_NOT_PRESENT         0x00

/// Authentication requirements: bonding is not offered, and we cannot do MITM
/// protection or Secure Connections
#define SMP_AUTH_REQ                0x00

/// The only key size we accept, in bytes
#define SMP_MAX_KEY_SIZE            16

/// Neither side needs to distribute any keys: without bonding there is
/// nothing to keep, and the short term key comes out of the exchange itself
#define SMP_KEY_DIST                0x00

/// How far the exchange has got
typedef enum {
    SMP_STATE_IDLE,         ///< nothing has been asked of us
    SMP_STATE_CONFIRM,      ///< we answered a pairing request
    SMP_STATE_RANDOM,       ///< we sent our confirm value
    SMP_STATE_DONE,         ///< the key is settled
} smp_state_t;

static smp_state_t smp_state;

/// The pairing request and response, kept because they go into the confirm
/// value exactly as they were sent
static uint8_t preq[SMP_PAIRING_PDU_LEN];
static uint8_t pres[SMP_PAIRING_PDU_LEN];

/// The addresses, likewise
static uint8_t init_addr[6];
static uint8_t resp_addr[6];
static uint8_t init_addr_type;
static uint8_t resp_addr_type;

/// The random values the two sides commit to, and the confirm value we were
/// given before seeing the central's
static uint8_t srand[16];
static uint8_t mrand[16];
static uint8_t mconfirm[16];

/// The short term key the exchange arrives at
static uint8_t stk[SMP_KEY_LEN];

/// The temporary key: Just Works means it is zero
static const uint8_t tk[16] = { 0 };

static void reverse16(const uint8_t in[16], uint8_t out[16]) {
    for(int i = 0; i < 16; i++) out[i] = in[15 - i];
}

/// The security function e(), with everything least significant byte first
///
/// The block cipher works in the order the standard for it uses, which is the
/// opposite of the order these values have on the air.
static void smp_e(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
    uint8_t k[16], b[16];
    reverse16(key, k);
    reverse16(in, b);
    aes_encrypt(k, b, b);
    reverse16(b, out);
}

static void xor16(const uint8_t a[16], const uint8_t b[16], uint8_t out[16]) {
    for(int i = 0; i < 16; i++) out[i] = a[i] ^ b[i];
}

/// The confirm function c1()
///
/// c1(k, r) = e(k, e(k, r XOR p1) XOR p2), where p1 is built from the two
/// pairing PDUs and the address types, and p2 from the two addresses.
static void smp_c1(const uint8_t k[16], const uint8_t r[16], uint8_t out[16]) {
    uint8_t p[16], t[16];

    // p1 = pres || preq || rat || iat
    p[0] = init_addr_type;
    p[1] = resp_addr_type;
    memcpy(&p[2], preq, SMP_PAIRING_PDU_LEN);
    memcpy(&p[9], pres, SMP_PAIRING_PDU_LEN);

    xor16(r, p, t);
    smp_e(k, t, t);

    // p2 = padding || ia || ra
    memcpy(&p[0], resp_addr, 6);
    memcpy(&p[6], init_addr, 6);
    memset(&p[12], 0, 4);

    xor16(t, p, t);
    smp_e(k, t, out);
}

/// The key generation function s1()
///
/// s1(k, r1, r2) = e(k, r1' || r2'), keeping the low half of each random
/// value, with the initiator's half the less significant one.
static void smp_s1(const uint8_t k[16], const uint8_t r1[16],
                   const uint8_t r2[16], uint8_t out[16]) {
    uint8_t r[16];
    memcpy(&r[0], r2, 8);
    memcpy(&r[8], r1, 8);
    smp_e(k, r, out);
}

/// Give up on the exchange and say why
static uint8_t smp_fail(uint8_t *rsp, uint8_t reason) {
    smp_state = SMP_STATE_IDLE;
    rsp[0] = SMP_PAIRING_FAILED;
    rsp[1] = reason;
    return 2;
}

void smp_conn_start(const uint8_t peer_addr[6], bool peer_random,
                    const uint8_t own_addr[6], bool own_random) {
    smp_state = SMP_STATE_IDLE;
    memcpy(init_addr, peer_addr, 6);
    memcpy(resp_addr, own_addr, 6);
    init_addr_type = peer_random ? 1 : 0;
    resp_addr_type = own_random ? 1 : 0;
    memset(stk, 0, sizeof(stk));
}

uint8_t smp_request(const uint8_t *req, uint8_t len, uint8_t *rsp, uint8_t rsp_max) {
    if(len < 1 || rsp_max < 2) return 0;

    switch(req[0]) {
        case SMP_PAIRING_REQ:
            if(len < SMP_PAIRING_PDU_LEN) return smp_fail(rsp, SMP_ERR_UNSPECIFIED);
            if(rsp_max < SMP_PAIRING_PDU_LEN) return smp_fail(rsp, SMP_ERR_UNSPECIFIED);

            memcpy(preq, req, SMP_PAIRING_PDU_LEN);

            pres[0] = SMP_PAIRING_RSP;
            pres[1] = SMP_IO_NO_INPUT_NO_OUTPUT;
            pres[2] = SMP_OOB_NOT_PRESENT;
            pres[3] = SMP_AUTH_REQ;
            pres[4] = SMP_MAX_KEY_SIZE;
            pres[5] = SMP_KEY_DIST;    // what the initiator should send us
            pres[6] = SMP_KEY_DIST;    // and what we will send it

            smp_state = SMP_STATE_CONFIRM;
            memcpy(rsp, pres, SMP_PAIRING_PDU_LEN);
            return SMP_PAIRING_PDU_LEN;

        case SMP_PAIRING_CONFIRM:
            if(smp_state != SMP_STATE_CONFIRM) return smp_fail(rsp, SMP_ERR_UNSPECIFIED);
            if(len < 1 + 16 || rsp_max < 1 + 16) return smp_fail(rsp, SMP_ERR_UNSPECIFIED);

            memcpy(mconfirm, &req[1], 16);

            // Commit to a random value of our own by sending its confirm
            rand_bytes(srand, sizeof(srand));
            smp_state = SMP_STATE_RANDOM;

            rsp[0] = SMP_PAIRING_CONFIRM;
            smp_c1(tk, srand, &rsp[1]);
            return 1 + 16;

        case SMP_PAIRING_RANDOM: {
            if(smp_state != SMP_STATE_RANDOM) return smp_fail(rsp, SMP_ERR_UNSPECIFIED);
            if(len < 1 + 16 || rsp_max < 1 + 16) return smp_fail(rsp, SMP_ERR_UNSPECIFIED);

            memcpy(mrand, &req[1], 16);

            // The central's random value has to be the one it committed to
            uint8_t check[16];
            smp_c1(tk, mrand, check);
            if(memcmp(check, mconfirm, 16) != 0) {
                return smp_fail(rsp, SMP_ERR_CONFIRM_FAILED);
            }

            smp_s1(tk, srand, mrand, stk);
            smp_state = SMP_STATE_DONE;

            rsp[0] = SMP_PAIRING_RANDOM;
            memcpy(&rsp[1], srand, 16);
            return 1 + 16;
        }

        case SMP_PAIRING_FAILED:
            smp_state = SMP_STATE_IDLE;
            return 0;

        default:
            return smp_fail(rsp, SMP_ERR_CMD_NOT_SUPPORTED);
    }
}

bool smp_get_stk(uint8_t out[SMP_KEY_LEN]) {
    if(smp_state != SMP_STATE_DONE) return false;
    memcpy(out, stk, SMP_KEY_LEN);
    return true;
}

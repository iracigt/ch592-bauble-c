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

/// Authentication requirements: we bond, but we cannot do MITM protection or
/// Secure Connections. Bonding is what lets a central keep a key and come
/// back to it, which a host will not use a HID device without.
#define SMP_AUTH_REQ                0x01

/// Bonding flags of the authentication requirements byte
#define SMP_AUTH_BONDING_MASK       0x03
#define SMP_AUTH_BONDING            0x01

/// The only key size we accept, in bytes
#define SMP_MAX_KEY_SIZE            16

/// Key distribution flags. We give out a long term key and ask for nothing:
/// the central identifies itself by the key identifiers when it reconnects,
/// so its identity key would buy us nothing.
#define SMP_KEY_DIST_ENC            0x01
#define SMP_KEY_DIST_NONE           0x00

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

/// The bond the last pairing left behind: a long term key of our choosing and
/// the two identifiers the central names it by when it reconnects. It
/// outlives the connection it was made on, but not a reset.
static bool bonded;
static uint8_t ltk[SMP_KEY_LEN];
static uint8_t ediv[2];
static uint8_t erand[8];

/// Key distribution PDUs still to hand to the central, counted down as they
/// are taken: the long term key first, then the identifiers for it
static uint8_t keys_left;

/// Whether this pairing agreed that we hand over a long term key
static bool distribute;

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
    distribute = false;
    keys_left = 0;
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
            pres[5] = SMP_KEY_DIST_NONE;   // what the initiator should send us

            // and what we will send it: a long term key, if it wants to bond
            // and asked us for one
            distribute = (req[3] & SMP_AUTH_BONDING_MASK) == SMP_AUTH_BONDING
                         && (req[6] & SMP_KEY_DIST_ENC) != 0;
            pres[6] = distribute ? SMP_KEY_DIST_ENC : SMP_KEY_DIST_NONE;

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

            // The bond is ours to invent: the central keeps whatever we hand
            // it and asks for it back by the identifiers we choose here
            if(distribute) {
                rand_bytes(ltk, sizeof(ltk));
                rand_bytes(ediv, sizeof(ediv));
                rand_bytes(erand, sizeof(erand));
                keys_left = 2;
            }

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

bool smp_get_enc_key(const uint8_t rand[8], const uint8_t div[2],
                     uint8_t key[SMP_KEY_LEN]) {
    bool zero = div[0] == 0 && div[1] == 0;
    for(int i = 0; i < 8; i++) if(rand[i]) zero = false;

    if(zero) {
        // The end of pairing, where the key is the one the exchange just
        // arrived at rather than anything either side has kept
        if(smp_state != SMP_STATE_DONE) return false;
        memcpy(key, stk, SMP_KEY_LEN);
        return true;
    }

    if(!bonded) return false;
    if(memcmp(rand, erand, 8) != 0) return false;
    if(memcmp(div, ediv, 2) != 0) return false;
    memcpy(key, ltk, SMP_KEY_LEN);
    return true;
}

uint8_t smp_next_key_pdu(uint8_t *out, uint8_t max) {
    if(smp_state != SMP_STATE_DONE || keys_left == 0) return 0;

    if(keys_left == 2) {
        if(max < 1 + SMP_KEY_LEN) return 0;
        out[0] = SMP_ENCRYPTION_INFO;
        memcpy(&out[1], ltk, SMP_KEY_LEN);
        keys_left = 1;
        return 1 + SMP_KEY_LEN;
    }

    if(max < 1 + 2 + 8) return 0;
    out[0] = SMP_MASTER_IDENT;
    memcpy(&out[1], ediv, 2);
    memcpy(&out[3], erand, 8);
    keys_left = 0;

    // The central has everything it needs to come back to this key
    bonded = true;
    return 1 + 2 + 8;
}

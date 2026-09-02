#include "aes.h"

#include <stdbool.h>

#include "ch32fun.h"
#include "ch592-rf.h"

// HEADS UP: This code is no longer used.
// It implements block ECB encryption as functions
// the BLE stack now uses on-the-fly encryption which is mostly transparent
// All relevant details are over in ch592-rf.c

/**
 * The AES accelerator
 *
 * A 128-bit AES block sitting between the link layer and the radio front end.
 * The registers are declared with the rest of the radio's; the meaning of each
 * comes from the reverse engineering in ch592-ble-re/notes/aes-accelerator.md.

 *
 * This is the memory to memory half of the block. The packet mode the same
 * registers also offer, which does the link layer's AES-CCM in the radio's
 * datapath, lives in the radio driver.
 */
#define AES_CTRL    AES0
#define AES_STAT    AES1
#define AES_DATA    AES6
#define AES_KEY     AES10

#define AES_CTRL_START      (1 << 0)
#define AES_CTRL_DECRYPT    (1 << 1)

/// Set by the hardware when the block is finished; cleared by writing zero
#define AES_STAT_DONE       (1 << 1)

/// Bit 7 of the link layer's mode register: a self-clearing strobe that hands
/// the engine to us for one block
#define CTRL_MOD_AES        (1 << 7)

static uint32_t ld32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void st32le(uint8_t *p, uint32_t v) {
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

/// Run one block through the engine
///
/// The key registers are ordinary state, but they are rewritten every time:
/// this is called from the pairing code and from the packet path, which do not
/// share a key, so tracking whose key is loaded would cost more than the four
/// stores it saves.
static void aes_block(const uint8_t key[16], const uint8_t in[16],
                      uint8_t out[16], bool decrypt) {
    // Hand the engine to us for this block: bit 7 of the link layer's mode
    // register is a self-clearing strobe, and without it about one block in
    // fifty comes back wrong once the radio is running
    LL->CTRL_MOD |= CTRL_MOD_AES;

    AES->AES_CTRL = decrypt ? AES_CTRL_DECRYPT : 0;
    for(int i = 0; i < 4; i++) AES->AES_KEY[i] = ld32le(key + 4 * i);
    for(int i = 0; i < 4; i++) AES->AES_DATA[i] = ld32le(in + 4 * i);

    AES->AES_STAT = 0;
    AES->AES_CTRL |= AES_CTRL_START;

    // The result is one access late; waiting on the done bit covers that as
    // well as the twenty-odd cycles the engine takes
    while(!(AES->AES_STAT & AES_STAT_DONE)) { }

    for(int i = 0; i < 4; i++) st32le(out + 4 * i, AES->AES_DATA[i]);
}

void aes_encrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
    aes_block(key, in, out, false);
}

void aes_decrypt(const uint8_t key[16], const uint8_t in[16], uint8_t out[16]) {
    aes_block(key, in, out, true);
}

/* --- Random numbers --- */

/// State of the stand-in generator; any non-zero value will do to start
static volatile uint32_t rand_state = 0x1d872b41;

void rand_mix(int8_t rssi) {
    // Interrupt context, and rand32() may be running underneath: fold the
    // sample in with a single store so neither can see a torn state
    rand_state ^= (uint32_t)(uint8_t)rssi * 0x9e3779b9u;
}

uint32_t rand32() {
    // xorshift32, so the sequence cannot fall into the all-zero state
    uint32_t x = rand_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rand_state = x;
    return x;
}

void rand_bytes(uint8_t *buf, uint8_t len) {
    while(len) {
        uint32_t r = rand32();
        for(int i = 0; i < 4 && len; i++, len--) *buf++ = r >> (8 * i);
    }
}

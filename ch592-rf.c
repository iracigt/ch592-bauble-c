#include "ch592-rf.h"

#include <stdint.h>
#include <stdbool.h>

#include "ch32fun.h"

/// Bring-up instrumentation: pulse PA9 high for the duration of LLE_IRQHandler
#define RF_ISR_TRACE 1
#if RF_ISR_TRACE
#define RF_TRACE_PIN PA9
#define RF_TRACE_HIGH() (R32_PA_SET = RF_TRACE_PIN)
#define RF_TRACE_LOW()  (R32_PA_CLR = RF_TRACE_PIN)
#else
#define RF_TRACE_HIGH()
#define RF_TRACE_LOW()
#endif

/// BLE channel to RF channel LUT
static const uint8_t channel_map[] = {1,2,3,4,5,6,7,8,9,10,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32,33,34,35,36,37,38,0,11,39};

static void set_mode(uint16_t mode) {
    if(mode) {
        BB->CTRL_CFG = DEVSETMODE_ON;
        RF->RF2 |= 0x330000;
    }
    else {
        BB->CTRL_CFG = DEVSETMODE_OFF;
        RF->RF2 &= 0xffcdffff;
    }

    LL->CTRL_MOD = 0x30000 | mode;
}

/* --- Packet encryption --- */

/// The connection's CCM context, in the register order the engine wants
static uint32_t crypt_skd[4];
static uint32_t crypt_ltk[4];
static uint32_t crypt_ivm, crypt_ivs;

/// Whether the next packet is to go through the AES block. The arm itself is
/// held in the engine; this is the datapath half of it, which has to be ored
/// into the mode word every time the radio is started or turned around.
static volatile bool crypt_next;

/// Load a word the way the engine reads its key and diversifier registers:
/// most significant octet of the value at the lowest address
static uint32_t ld32be(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16)
         | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t ld32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

void rf_crypt_set_key(const uint8_t ltk[16], const uint8_t skd[16],
                      const uint8_t iv[8]) {
    // The key and the diversifier go in reversed, most significant octet
    // first, which is what makes the engine's internal derivation come out as
    // the spec's SK = AES-128(LTK, SKD). The nonce's IV is not reversed: it
    // is used in the order it went over the air.
    for(int i = 0; i < 4; i++) {
        crypt_ltk[i] = ld32be(&ltk[12 - 4 * i]);
        crypt_skd[i] = ld32be(&skd[12 - 4 * i]);
    }
    crypt_ivm = ld32le(&iv[0]);
    crypt_ivs = ld32le(&iv[4]);
}

void rf_crypt_arm(bool tx, uint64_t counter) {
    // We are the peripheral, so our own packets carry a zero direction bit
    // and the central's a one
    uint32_t ctrl = AES_CTRL_CCM_MODE | (tx ? 0 : AES_CTRL_CCM_DIR);

    LL->CTRL_MOD |= (1 << 7);
    AES->AES_CTRL = ctrl;
    AES->AES_CNT_LO = (uint32_t)counter;
    AES->AES_CNT_HI = (uint32_t)(counter >> 32) & 0x7f;
    for(int i = 0; i < 4; i++) AES->AES_DATA[i] = crypt_skd[i];
    for(int i = 0; i < 4; i++) AES->AES_KEY[i] = crypt_ltk[i];
    AES->AES_IVM = crypt_ivm;
    AES->AES_IVS = crypt_ivs;
    AES->AES_CTRL = ctrl | AES_CTRL_CCM_ARM;

    crypt_next = true;
}

void rf_crypt_off() {
    crypt_next = false;
    AES->AES_CTRL = 0;
    AES->AES_STAT = 0;
}

bool rf_crypt_mic_ok(const uint8_t *buf) {
    // The radio writes a status footer behind the frame; for an encrypted one
    // bit 7 of it is the authentication failure flag. LENGTH has already been
    // rewritten to the plaintext length by the time we look.
    int plaintext_len = buf[1];
    return !(buf[plaintext_len + 9] & 0x80);
}

static uint32_t txc_tune(uint16_t freq_mhz) {
    uint8_t ch = (freq_mhz - 2401)/2;
    // 0xbf = 2401 MHz
    RF->RF1 &= 0xfffffffe;
    RF->TXTUNE_CTRL = (RF->TXTUNE_CTRL & 0xfffe00ff) | (0xbf00 + (ch << 8));
    RF->RF1 |= 1;

    LL->LLTMR0 = 8000;
    while(!(RF->TXCTUNE_CO_CTRL & (1 << 25)) || !(RF->TXCTUNE_CO_CTRL & (1 << 26))) {
        if(LL->LLTMR0 == 0) {
            break;
        }
    }

    uint8_t nCO = (uint8_t)RF->TXCTUNE_CO_CTRL & 0x3f;
    uint8_t nGA = (uint8_t)(RF->TXCTUNE_GA_CTRL >> 10) & 0x7f;

    return (nGA << 24) | nCO;
}

static void tx_tune() {
    RF->RF1 &= 0xfffffeff;
    RF->RF10 &= 0xffffefff;
    RF->RF11 &= 0xffffffef;
    RF->RF2 |= 0x20000;
    RF->RF1 |= 0x10;

    // 2401 MHz
    uint32_t tune2401 = txc_tune(2401);
    uint8_t nCO2401 = (uint8_t)(tune2401 & 0x3f);
    uint8_t nGA2401 = (uint8_t)(tune2401 >> 24) & 0x7f;

    // 2480 MHz
    uint32_t tune2480 = txc_tune(2480);
    uint8_t nCO2480 = (uint8_t)(tune2480 & 0x3f);
    uint8_t nGA2480 = (uint8_t)(tune2480 >> 24) & 0x7f;

    // 2440 MHz
    uint32_t tune2440 = txc_tune(2440);
    uint8_t nCO2440 = (uint8_t)(tune2440 & 0x3f);
    uint8_t nGA2440 = (uint8_t)(tune2440 >> 24) & 0x7f;

    uint32_t dCO0140 = nCO2401 - nCO2440;
    uint32_t dCO4080 = nCO2440 - nCO2480;
    uint8_t tune = 0;
    uint8_t int_points = sizeof(RF->TXCTUNE_CO) /2;
    uint8_t txctune_co[sizeof(RF->TXCTUNE_CO)] = {0};
    for(int f = 0; f < int_points; f++) {
        tune = (dCO0140 * (int_points -f)) / int_points;
        txctune_co[f] = tune | (tune << 4);
    }
    for(int f = int_points; f < sizeof(RF->TXCTUNE_CO); f++) {
        tune = (dCO4080 * (f -int_points)) / int_points;
        txctune_co[f] = tune | (tune << 4);
    }
    for(int i = 0; i < sizeof(txctune_co) /4; i++) {
        RF->TXCTUNE_CO[i] = ((uint32_t*)txctune_co)[i];
    }

    // This GA interpolating is not exactly what is done in EVT
    // Actually the reception on a BLE monitor is better when this is left out completely
    // This will need some proper experimentation by people with 2.4GHz SDRs
    uint32_t dGA0140 = nGA2401 - nGA2440;
    uint32_t dGA4080 = nGA2440 - nGA2480;
    int_points = sizeof(RF->TXCTUNE_GA) /2;
    uint8_t txctune_ga[sizeof(RF->TXCTUNE_GA)] = {0};
    for(int f = 1; f < int_points; f++) {
        tune = (dGA0140 * (int_points -f)) / int_points;
        txctune_ga[f] = tune | (tune << 4);
    }
    for(int f = int_points; f < sizeof(RF->TXCTUNE_GA) -1; f++) {
        tune = (dGA4080 * (f -int_points)) / int_points;
        txctune_ga[f] = tune | (tune << 4);
    }
    for(int i = 0; i < (sizeof(txctune_ga) /4); i++) {
        RF->TXCTUNE_GA[i] = ((uint32_t*)txctune_ga)[i];
    }

    RF->RF1 &= 0xffffffef;
    RF->RF1 &= 0xfffffffe;
    RF->RF10 |= 0x1000;
    RF->RF11 |= 0x10;
    RF->TXTUNE_CTRL = (RF->TXTUNE_CTRL & 0xffffffc0) | (tune2440 & 0x3f);
    RF->TXTUNE_CTRL = (RF->TXTUNE_CTRL & 0x80ffffff) | (tune2440 & 0x7f000000);

    // FTune
    RF->RF1 |= 0x100;
}

static void rx_tune() {
    RF->RF20 &= 0xfffeffff;
    RF->RF2 |= 0x200000;
    RF->RF3 = (RF->RF3 & 0xffffffef) | 0x10;
    RF->RF1 |= 0x1000;

    LL->LLTMR0 = 100;
    while(LL->LLTMR0 && ((RF->RXTUNE >> 8) & 1));

    uint32_t tuneFilter = RF->RXTUNE & 0x1f;
    RF->RF20 |= 0x10000;
    RF->RF20 = (RF->RF20 & 0xffffffe0) | tuneFilter;
    RF->RF2 &= 0xffdfffff;
    // uint32_t tuneFilter2M = (tuneFilter +2 < 0x1f) ? (tuneFilter +2) : 0x1f;

    // RXADC
    RF->RF22 &= 0xfffeffff;
    RF->RF2 |= 0x10000;
    RF->RF3 = (RF->RF3 & 0xfffffeff) | 0x100;
    RF->RF1 = (RF->RF1 & 0xfffeffff) | 0x100000;
}

static void rf_tune() {
    set_mode(DEVMODE_TUNE);
    tx_tune();
    rx_tune();
    set_mode(0);
}

static void dev_init(uint8_t tx_pwr) {

    LL->LL21 = 0x0; // 0x14 ch591/2
    LL->LLINT_EN = 0x000f;

    // LL->RXBUF = (uint32_t)LLE_BUF;
    LL->LLSTATUS = 0xffffffff;
    RF->RF10 = 0x480;

    BB->CTRL_CFG |= 0x800000;
    BB->BBSTATUS = 0x3ff; // ch584/5
    BB->BBINT_EN = 0;
    BB->CTRL_TX = (BB->CTRL_TX & 0x81ffffff) | (tx_pwr & 0x3f) << 0x19;
    
    uint32_t uVar3 = 0;
    uint32_t uVar4 = 0;
    if(tx_pwr < 29) { // ch585: 27
        uVar3 = 0x1000000;
        uVar4 = RF->RF23 & 0xf8ffffff;
    }
    else if(tx_pwr < 35) {
        uVar3 = 0x3000000;
        uVar4 = RF->RF23 & 0xf8ffffff;
    }
    else if(tx_pwr < 59) {
        uVar3 = 0x5000000;
        uVar4 = RF->RF23 & 0xf8ffffff;
    }
    else {
        uVar3 = 0x7000000;
        uVar4 = RF->RF23;
    }
    RF->RF23 = uVar4 | uVar3;

    BB->BB15 = 0x2020c;
    BB->BB4 = (BB->BB4 & 0xffffffc0) | 0xe;

    NVIC->VTFIDR[3] = 0x14;
}

static void phy_init() {
    BB->CRCINIT = 0x555555;
    BB->CTRL_CFG = CTRL_CFG_PHY_1M;

    BB->BB6 = (BB->BB6 & 0xfffffc00) | (0x132);
    BB->BB4 = (BB->BB4 & 0x00ffffff) | (0x7f000000);

    // sets T_IFS pairs in auto mode

    LL->LL5  = 0x8c;
    LL->LL7  = 0x76;

    LL->LL9  = 0x8c;
    LL->LL11 = 0x6e;
    
    LL->LL13 = 0x8c;
    LL->LL15 = 0x6e;
    
    LL->LL17 = 0x8c;
    LL->LL19 = 0x76;
}

void rf_init() {
#if RF_ISR_TRACE
    funPinMode(RF_TRACE_PIN, GPIO_ModeOut_PP_5mA);
    RF_TRACE_LOW();
#endif
    dev_init(LL_TX_POWER_0_DBM);
    rf_tune();
    phy_init();
    
    NVIC->IPRIOR[0x15] |= 0x80;
    NVIC_EnableIRQ(LLE_IRQn);
}

void rf_set_access_addr(uint32_t access_addr) {
    BB->ACCESSADDRESS = access_addr;
}

void rf_set_crcinit(uint32_t init) {
    BB->CRCINIT = init;
}

void rf_set_tx_buf(const uint8_t *buf) {
    LL->TXBUF = (uint32_t) buf;
}

void rf_set_rx_buf(uint8_t *buf) {
    LL->RXBUF = (uint32_t) buf;
}

void rf_set_chan(uint8_t channel) {
    RF->RF11 &= 0xfffffffd;
    BB->CTRL_CFG = (BB->CTRL_CFG & 0xffffff80) | (channel & 0x7f);
}

void rf_set_timer(uint8_t timer, uint32_t micros) {
    (&LL->LLTMRn)[timer] = micros * 2;
    LL->LLINT_EN |= (LL_IRQ_TMRn << timer);
}

void rf_clear_timer(uint8_t timer) {
    LL->LLINT_EN &= ~(LL_IRQ_TMRn << timer);
    (&LL->LLTMRn)[timer] = 0;
}

void rf_start_tx() {
    rf_cancel();

    BB->CTRL_CFG = DEVSETMODE_ON;
    RF->RF2 |= 0x330000;
    LL->CTRL_MOD = 0x30000 | DEVMODE_TX | (crypt_next ? DEVMODE_AES : 0);

    BB->CTRL_CFG = CTRL_CFG_PHY_1M;
    BB->CTRL_CFG |= CTRL_CFG_START_TX;
    BB->CTRL_TX &= ~((1 << 0) | (1 << 1));

    LL->LL1 |= LL_AUTO;
	LL->LL0 = LL_TX;
}

void rf_start_rx() {
    rf_cancel();

    BB->CTRL_CFG = DEVSETMODE_ON;
    RF->RF2 |= 0x330000;
    LL->CTRL_MOD = 0x30000 | DEVMODE_RX | (crypt_next ? DEVMODE_AES : 0);

    BB->CTRL_CFG = CTRL_CFG_PHY_1M;
    BB->CTRL_TX |= (1 << 1);

    LL->LL1 |= LL_AUTO;
	LL->LL0 = LL_RX;
}

void rf_cancel() {
    BB->CTRL_CFG = DEVSETMODE_OFF;
	LL->CTRL_MOD = 0x30000;
    LL->CTRL_MOD &= CTRL_MOD_RFSTOP;
	LL->LL0 |= LL_STOP;
}

/// Signal strength of the last packet received, in dBm
static volatile int8_t rx_rssi = 0;

int8_t rf_last_rssi() {
    return rx_rssi;
}

__HIGH_CODE
__INTERRUPT
void LLE_IRQHandler() {
    RF_TRACE_HIGH();

    uint32_t status = LL->LLSTATUS;
    uint32_t mask = LL->LLINT_EN;

    LL->LLSTATUS = status; // acknowledge
    asm volatile("fence" ::: "memory");
    uint32_t irqs = status & mask;

    // TX completion
    if (irqs & ((1<<0) | (1<<3))) {
        // The packet just sent consumed whatever was armed for it; the
        // callback arms the turnaround, if it wants one encrypted
        crypt_next = false;
        bool do_rx = rf_on_tx_done();
        if (do_rx) {
            LL->CTRL_MOD = 0x30000 | DEVMODE_RX | (crypt_next ? DEVMODE_AES : 0);
            BB->CTRL_CFG = CTRL_CFG_PHY_1M;
            BB->CTRL_TX |= (1 << 1);
        } else {
            rf_cancel();
        }
    }

    // RX completion
    if (irqs & ((1<<1) | (1<<2))) {
        rx_rssi = BB->RSSI >> 15;
        bool crc_ok = !(BB->BBSTATUS & BB_IRQ_CRC_FAIL);
        BB->BBSTATUS = BB_IRQ_CRC_FAIL; // sticky, so clear it for the next one
        crypt_next = false;
        bool do_tx = rf_on_rx_done(crc_ok);
        if (do_tx) {
            LL->CTRL_MOD = 0x30000 | DEVMODE_TX | (crypt_next ? DEVMODE_AES : 0);
            BB->CTRL_CFG = CTRL_CFG_PHY_1M;
            BB->CTRL_CFG |= CTRL_CFG_START_TX;
            BB->CTRL_TX &= ~((1 << 0) | (1 << 1));
        } else {
            rf_cancel();
        }
    }

    // LL Timers
    if(irqs & LL_IRQ_TMR0) {
        rf_on_timer(0);
    }
    
    if(irqs & LL_IRQ_TMR1) {
        rf_on_timer(1);
    }

    if(irqs & LL_IRQ_TMR2) {
        rf_on_timer(2);
    }
    
    if(irqs & LL_IRQ_TMR3) {
        rf_on_timer(3);
    }
    
    if(irqs & LL_IRQ_TMR4) {
        rf_on_timer(4);
    }

    RF_TRACE_LOW();
}
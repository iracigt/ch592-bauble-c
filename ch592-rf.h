#ifndef __CH592_RF_H__
#define __CH592_RF_H__

#include "ch32fun.h"
#include "rf.h"

#ifndef CH591_CH592
#error "This example only works on the CH592"
#endif

#define BB_BASE     (0x4000c100)
#define LL_BASE     (0x4000c200)
#define AES_BASE    (0x4000c300)
#define RF_BASE     (0x4000d000)

#define BB  ((BB_Type *)  BB_BASE)
#define LL  ((LL_Type *)  LL_BASE)
#define AES ((AES_Type *)  AES_BASE)
#define RF  ((RF_Type *)  RF_BASE)

typedef struct {
    volatile uint32_t BB0;
    volatile uint32_t BB1;
    volatile uint32_t BB2;
    volatile uint32_t BB3;
    volatile uint32_t BB4;
    volatile uint32_t BB5;
    volatile uint32_t BB6;
    volatile uint32_t BB7;
    volatile uint32_t BB8;
    volatile uint32_t BB9;
    volatile uint32_t BB10;
    volatile uint32_t BB11;
    volatile uint32_t BB12;
    volatile uint32_t BB13;
    volatile uint32_t BB14;
    volatile uint32_t BB15;
    volatile uint32_t BB16;
    volatile uint32_t BB17;
    volatile uint32_t BB18;
    volatile uint32_t BB19;
    volatile uint32_t BB20;
    volatile uint32_t BB21;
    volatile uint32_t BB22;
    volatile uint32_t BB23;
    volatile uint32_t BB24;
} BB_Type;

typedef struct {
    volatile uint32_t LL0;
    volatile uint32_t LL1;
    volatile uint32_t LL2;
    volatile uint32_t LL3;
    volatile uint32_t LL4;
    volatile uint32_t LL5;
    volatile uint32_t LL6;
    volatile uint32_t LL7;
    volatile uint32_t LL8;
    volatile uint32_t LL9;
    volatile uint32_t LL10;
    volatile uint32_t LL11;
    volatile uint32_t LL12;
    volatile uint32_t LL13;
    volatile uint32_t LL14;
    volatile uint32_t LL15;
    volatile uint32_t LL16;
    volatile uint32_t LL17;
    volatile uint32_t LL18;
    volatile uint32_t LL19;
    volatile uint32_t LL20;
    volatile uint32_t LL21;
    volatile uint32_t LL22;
    volatile uint32_t LL23;
    volatile uint32_t LL24;
    volatile uint32_t LL25;
    volatile uint32_t LL26;
    volatile uint32_t LL27;
    volatile uint32_t LL28;
    volatile uint32_t LL29;
    volatile uint32_t LL30;
    volatile uint32_t LL31;
} LL_Type;

typedef struct {
    volatile uint32_t AES0;
    volatile uint32_t AES1;
    volatile uint32_t AES2;
    volatile uint32_t AES3;
    volatile uint32_t AES4;
    volatile uint32_t AES5;
    volatile uint32_t AES6[4];
    volatile uint32_t AES10[4];
} AES_Type;

typedef struct {
    volatile uint32_t RF0;
    volatile uint32_t RF1;
    volatile uint32_t RF2;
    volatile uint32_t RF3;
    volatile uint32_t RF4;
    volatile uint32_t RF5;
    volatile uint32_t RF6;
    volatile uint32_t RF7;
    volatile uint32_t RF8;
    volatile uint32_t RF9;
    volatile uint32_t RF10;
    volatile uint32_t RF11;
    volatile uint32_t RF12;
    volatile uint32_t RF13;
    volatile uint32_t RF14;
    volatile uint32_t RF15;
    volatile uint32_t RF16;
    volatile uint32_t RF17;
    volatile uint32_t RF18;
    volatile uint32_t RF19;
    volatile uint32_t RF20;
    volatile uint32_t RF21;
    volatile uint32_t RF22;
    volatile uint32_t RF23;
    volatile uint32_t RF24;
    volatile uint32_t RF25;
    volatile uint32_t RF26;
    volatile uint32_t RF27;
    volatile uint32_t RF28;
    volatile uint32_t RF29;
    volatile uint32_t RF30;
    volatile uint32_t RF31;
    volatile uint32_t RF32;
    volatile uint32_t RF33;
    volatile uint32_t RF34;
    volatile uint32_t RF35;
    volatile uint32_t RF36;
    volatile uint32_t RF37;
    volatile uint32_t RF38;
    volatile uint32_t RF39;
    volatile uint32_t RF40[10];
    volatile uint32_t RF50[3];
} RF_Type;

#define CTRL_CFG            BB0
#define CTRL_CFG_PHY_1M     (BB->CTRL_CFG & 0xffffff7f)
#define CTRL_CFG_PHY_2M     (BB->CTRL_CFG | 0x80)
#define CTRL_CFG_START_TX   0x800000


#define CRCINIT             BB1

#define ACCESSADDRESS       BB2

#define CTRL_TX             BB11
#define TX_POWER_MINUS_25_DBM    0x01
#define TX_POWER_MINUS_20_DBM    0x02
#define TX_POWER_MINUS_15_DBM    0x03
#define TX_POWER_MINUS_10_DBM    0x05
#define TX_POWER_MINUS_8_DBM     0x07
#define TX_POWER_MINUS_5_DBM     0x0A
#define TX_POWER_MINUS_3_DBM     0x0C
#define TX_POWER_MINUS_1_DBM     0x10
#define TX_POWER_0_DBM           0x12
#define TX_POWER_1_DBM           0x15
#define TX_POWER_2_DBM           0x18
#define TX_POWER_3_DBM           0x1B
#define TX_POWER_4_DBM           0x1F
#define TX_POWER_5_DBM           0x25
#define TX_POWER_6_DBM           0x2D
#define TX_POWER_7_DBM           0x3B

#define RSSI                BB12

#define BBINT_EN            BB13
#define BBSTATUS            BB14
#define BB_IRQ_CRC_FAIL     (1 << 5)

// LL0
#define LL_RX               (1 << 0)
#define LL_TX               (1 << 1)
#define LL_STOP             (1 << 3)

// LL1
#define LL_AUTO             (1 << 0)

#define LLSTATUS            LL2
#define LLINT_EN            LL3

#define LL_IRQ_TMRn         (1 << 16)
#define LL_IRQ_TMR0         (1 << 16)
#define LL_IRQ_TMR1         (1 << 17)
#define LL_IRQ_TMR2         (1 << 18)
#define LL_IRQ_TMR3         (1 << 19)
#define LL_IRQ_TMR4         (1 << 20)
#define LL_IRQ_TMR5         (1 << 21)

#define CTRL_MOD            LL20
#define CTRL_MOD_RFSTOP     0xfffff8ff

#define LLTMRn              LL24
#define LLTMR0              LL24
#define LLTMR1              LL25
#define LLTMR2              LL26
#define LLTMR3              LL27
#define LLTMR4              LL28
#define LLTMR5              LL29
#define TXBUF               LL30
#define RXBUF               LL31

#define AES_CTRL            AES0
#define AES_STAT            AES1
#define AES_DATA            AES6
#define AES_KEY             AES10

// In packet mode:
// AES_DATA is the session key diversifier (SKD)
// AES_KEY is the long term key (LTK)
// the hardware derives the session key internally
#define AES_IVM             AES2
#define AES_IVS             AES3
#define AES_CNT_LO          AES4
#define AES_CNT_HI          AES5

#define AES_CTRL_CCM_DIR    (1 << 5)
#define AES_CTRL_CCM_ARM    (1 << 6)
#define AES_CTRL_CCM_MODE   (1 << 7)

// Set by the hardware once a packet has been through the engine
#define AES_STAT_CCM_DONE   (1 << 1)

#define TXTUNE_CTRL         RF14
#define TXCTUNE_CO_CTRL     RF36
#define TXCTUNE_GA_CTRL     RF37
#define RXTUNE              RF39
#define TXCTUNE_CO          RF40
#define TXCTUNE_GA          RF50


#define DEVSETMODE_ON      ((BB->CTRL_CFG & 0xfffffcff) | 0x280)
#define DEVSETMODE_OFF     ((BB->CTRL_CFG & 0xfffffcff) | 0x100)

#define DEVMODE_TUNE       0x0558
#define DEVMODE_TX         0x0258
#define DEVMODE_RX         0x0158
#define DEVMODE_AES        0x0020


#define LL_STATUS_TX       0x20000



#endif
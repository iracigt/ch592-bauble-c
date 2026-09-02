#include "ch32fun.h"
#include "ble.h"
#include "gatt.h"
#include "hid.h"
#include <stdio.h>

// LED is on PA8 active low
#define LED_PIN PA8
#define LED_ON FUN_LOW
#define LED_OFF FUN_HIGH

// Button is between PB22 and GND, no external pull
#define BTN_PIN PB22

/// Random static address (top two bits of the MSB must be 1)
static const uint8_t ble_addr[6] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0xC0 };

static const uint8_t scan_rsp_data[] = {
    5, AD_MANUFACTURER, 0xFF, 0xFF, 'h', 'i',
};

static const uint8_t adv_data[] = {
    2, AD_FLAGS, ADV_FLAGS_LE_GENERAL_DISC | ADV_FLAGS_BR_EDR_NOT_SUP,
    3, AD_APPEARANCE, 0xC1, 0x03,           // HID Keyboard
    3, AD_UUID16_COMPLETE, 0x12, 0x18,      // Human Interface Device
    7, AD_NAME_COMPLETE, 'b', 'a', 'u', 'b', 'l', 'e',
};


void blink(int n) {
    for(int i = n-1; i >= 0; i--) {
        funDigitalWrite(LED_PIN, LED_ON);
        Delay_Ms(33);
        funDigitalWrite(LED_PIN, LED_OFF);
        if(i) Delay_Ms(33);
    }
}


/// Main loop ticks left before the greeting is typed, so there is time to put
/// the cursor in a text box after subscribing. Zero once it has been sent.
static int greet_ticks = 0;

#define GREET_DELAY_TICKS 100 // 10 ms per tick, so one second

/// Handle whatever the stack has reported since we last looked
static void handle_ble_events() {
    uint32_t status = ble_status();
    if(!status) return;
    ble_status_clear(status);

    if(status & BLE_STATUS_CONNECTED) {
        printf("connected\n");
    }

    if(status & BLE_STATUS_ENCRYPTED) {
        printf("encrypted\n");
    }

    // The status does not say which characteristic was subscribed to, so ask
    // about the one we care about
    if(status & (BLE_STATUS_NOTIFY_ENABLED | BLE_STATUS_NOTIFY_DISABLED)) {
        bool kbd = gatt_notify_enabled(GATT_HANDLE_REPORT_IN);
        bool cc = gatt_notify_enabled(GATT_HANDLE_REPORT_CC);
        printf("keyboard %s, consumer %s\n",
               kbd ? "subscribed" : "unsubscribed",
               cc ? "subscribed" : "unsubscribed");
    }

    if(status & BLE_STATUS_DISCONNECTED) {
        printf("disconnected\n");
    }

    if(status & BLE_STATUS_ERROR) {
        printf("stack error\n");
    }

    if(status & BLE_STATUS_ATT_WRITE) {
        // The host writes the keyboard LEDs as an output report. Caps Lock is
        // bit 1; show it on our one LED.
        if(gatt_written_handle() == GATT_HANDLE_REPORT_OUT) {
            uint8_t leds = 0;
            gatt_read(GATT_HANDLE_REPORT_OUT, &leds, sizeof(leds));
            funDigitalWrite(LED_PIN, (leds & 0x02) ? LED_ON : LED_OFF);
        }
    }
}

int main()
{
    SystemInit();

    funGpioInitAll();
    funPinMode( LED_PIN, GPIO_CFGLR_OUT_2Mhz_PP );
    funPinMode( BTN_PIN, GPIO_CFGLR_IN_PU );

    blink(5);
    printf(".~ bauble ~.\n");

    ble_init(ble_addr);
    ble_set_adv_data(adv_data, sizeof(adv_data));
    ble_set_scan_rsp_data(scan_rsp_data, sizeof(scan_rsp_data));
    ble_adv_start(100000); // 100 ms

    while(1) {
        // Poll often enough to react promptly; report far less often
        for(int i = 0; i < 50; i++) {
            handle_ble_events();

            // Count down from when when button is released (HIGH)
            // So reset to initial count while held (LOW)
            if (!funDigitalRead(BTN_PIN) && gatt_notify_enabled(GATT_HANDLE_REPORT_IN)) {
                greet_ticks = GREET_DELAY_TICKS;
            }

            if(greet_ticks && --greet_ticks == 0) {
                printf("typing\n");
                hid_consumer_tap(HID_CC_BROWSER_HOME);
                hid_type("youtu.be/dQw4w9WgXcQ\n");
            }

            hid_poll();
            Delay_Ms(10);
        }

        printf("tx=%d rx=%d ok=%d(%02x/%d) bad=%d(%02x/%d) to=%d scan=%d creq=%d cseen=%d(%02x/%d crc=%d) | conn %d/%d ev=%d rx=%d miss=%d mic=%d\n",
               ble_counters.tx_irqs, ble_counters.rx_irqs,
               ble_counters.rx_crc_ok, ble_counters.last_hdr, ble_counters.last_len,
               ble_counters.rx_crc_bad, ble_counters.bad_hdr, ble_counters.bad_len,
               ble_counters.win_timeouts,
               ble_counters.scan_reqs, ble_counters.conn_reqs,
               ble_counters.connect_seen, ble_counters.creq_hdr,
               ble_counters.creq_len, ble_counters.creq_crc,
               ble_counters.connects, ble_counters.disconnects,
               ble_counters.conn_events, ble_counters.conn_rx,
               ble_counters.conn_misses, ble_counters.mic_fails);

        printf("  ctrl=%d(%02x) smp=%d(%02x->%02x err=%02x) enc=%d(miss=%d st=%d) drop=%d(%02x/%02x)\n",
               ble_counters.ctrl_rx, ble_counters.ctrl_op,
               ble_counters.smp_rx, ble_counters.smp_op,
               ble_counters.smp_rsp, ble_counters.smp_err,
               ble_counters.enc_reqs, ble_counters.key_missing,
               ble_counters.enc_state,
               ble_counters.drops, ble_counters.drop_hdr, ble_counters.drop_op);

        printf("  l2cap tx=%d busy=%d frags=%d\n",
               ble_counters.l2cap_tx, ble_counters.l2cap_busy,
               ble_counters.frags);
    }
}

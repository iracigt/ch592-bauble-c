#include "ch32fun.h"
#include "ble.h"
#include "gatt.h"
#include <stdio.h>

#define LED_PIN PA8
#define LED_ON FUN_LOW
#define LED_OFF FUN_HIGH

/// Random static address (top two bits of the MSB must be 1)
static const uint8_t ble_addr[6] = { 0x01, 0x02, 0x03, 0x04, 0x05, 0xC0 };

static const uint8_t scan_rsp_data[] = {
    5, AD_MANUFACTURER, 0xFF, 0xFF, 'h', 'i',
};

static const uint8_t adv_data[] = {
    2, AD_FLAGS, ADV_FLAGS_LE_GENERAL_DISC | ADV_FLAGS_BR_EDR_NOT_SUP,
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


/// A client writing the state characteristic turns the LED on or off
void gatt_on_write(uint16_t handle, const uint8_t *data, uint8_t len) {
    if(handle != GATT_HANDLE_STATE || len < 1) return;
    funDigitalWrite(LED_PIN, data[0] ? LED_ON : LED_OFF);
}

int main()
{
    SystemInit();

    funGpioInitAll();
    funPinMode( LED_PIN, GPIO_CFGLR_OUT_2Mhz_PP );

    blink(5);
    printf(".~ bauble ~.\n");

    ble_init(ble_addr);
    ble_set_adv_data(adv_data, sizeof(adv_data));
    ble_set_scan_rsp_data(scan_rsp_data, sizeof(scan_rsp_data));
    ble_adv_start(100000); // 100 ms

    while(1) {
        // blink(1);
        printf("IRQs: tx = %6d rx = %6d tmr = %6d | conn: %d/%d events = %6d rx = %6d\n",
               ble_counters.tx_irqs, ble_counters.rx_irqs, ble_counters.timer_irqs,
               ble_counters.connects, ble_counters.disconnects,
               ble_counters.conn_events, ble_counters.conn_rx);
        Delay_Ms(500);
    }
}

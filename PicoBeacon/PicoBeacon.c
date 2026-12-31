#include "PicoBeacon.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "pico/stdlib.h"
#include "btstack.h"



#define PICO_BEACON_ADV_MIN_INTERVAL   0x0020   // 20 ms
#define PICO_BEACON_ADV_MAX_INTERVAL   0x0028   // 25 ms

#ifndef PICO_BEACON_ADVERTISING_TIME_MS
#define PICO_BEACON_ADVERTISING_TIME_MS 2000
#endif


static btstack_packet_callback_registration_t hci_event_cb;

static volatile bool ble_ready = false;
static volatile bool advertising_active = false;

static absolute_time_t advertising_stop_time;

static uint8_t current_adv_data[31];
static uint8_t current_adv_len = 0;



static void packet_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size){
    (void)channel;
    (void)size;

    if (packet_type != HCI_EVENT_PACKET) {
        return;
    }

    if (hci_event_packet_get_type(packet) == BTSTACK_EVENT_STATE) {

        uint8_t state = btstack_event_state_get_state(packet);

        if (state == HCI_STATE_WORKING) {
            printf("[BLE] Stack up\n");
            ble_ready = true;
        }
    }
}


void picobeacon_init(void)
{
    printf("[BLE] Initialising...\n");

    ble_ready = false;
    advertising_active = false;
    current_adv_len = 0;


    l2cap_init();

    hci_event_cb.callback = &packet_handler;
    hci_add_event_handler(&hci_event_cb);

    hci_power_control(HCI_POWER_ON);

    bd_addr_t null_addr = {
        0, 0, 0, 0, 0, 0
    };

    gap_advertisements_set_params(
        PICO_BEACON_ADV_MIN_INTERVAL,
        PICO_BEACON_ADV_MAX_INTERVAL,
        0,
        0,
        null_addr,
        0x07,
        0x00
    );



    gap_advertisements_enable(0);

    advertising_active = false;
    ble_ready = true;

    printf("[BLE] Initialisation complete\n");
}



bool picobeacon_is_ready(void)
{
    return ble_ready;
}


bool picobeacon_is_advertising(void)
{
    return advertising_active;
}


static bool build_advertisement(const uint8_t *data,
                                uint8_t length)
{
    if (data == NULL || length == 0) {
        printf("[BLE] Refusing empty packet\n");
        return false;
    }


    size_t start_idx = 0;

    if (length >= 2 &&
        data[0] == 0x83 &&
        data[1] == 0x01)
    {
        start_idx = 2;
    }


    size_t payload_len = length - start_idx;

    size_t manufacturer_data_len = 2 + payload_len;

    size_t total_len =
        3 +
        1 +
        1 +
        manufacturer_data_len;


    if (total_len > sizeof(current_adv_data)) {
        printf(
            "[BLE] Packet too large: %u bytes\n",
            (unsigned)total_len
        );

        return false;
    }


    uint8_t idx = 0;


    current_adv_data[idx++] = 0x02;
    current_adv_data[idx++] = 0x01;
    current_adv_data[idx++] = 0x06;


    current_adv_data[idx++] =
        (uint8_t)(manufacturer_data_len + 1);


    current_adv_data[idx++] = 0xFF;


    current_adv_data[idx++] = 0x83;
    current_adv_data[idx++] = 0x01;


    memcpy(
        &current_adv_data[idx],
        data + start_idx,
        payload_len
    );

    idx += payload_len;


    current_adv_len = idx;


    return true;
}


static void start_current_advertisement(void)
{
    if (!ble_ready) {
        printf("[BLE] Cannot advertise - stack not ready\n");
        return;
    }

    if (current_adv_len == 0) {
        printf("[BLE] Cannot advertise - no packet\n");
        return;
    }


    gap_advertisements_enable(0);

    advertising_active = false;


    gap_advertisements_set_data(
        current_adv_len,
        current_adv_data
    );



    gap_advertisements_enable(1);

    advertising_active = true;


    advertising_stop_time =
        make_timeout_time_ms(
            PICO_BEACON_ADVERTISING_TIME_MS
        );


    printf(
        "[BLE] Advertising started: %u bytes for %u ms\n",
        current_adv_len,
        PICO_BEACON_ADVERTISING_TIME_MS
    );
}



void broadcast_packet(uint8_t *data, uint8_t length)
{
    if (!ble_ready) {
        printf(
            "[BLE] Packet dropped - BLE stack not ready\n"
        );

        return;
    }


    if (data == NULL || length == 0) {
        printf(
            "[BLE] Packet dropped - invalid data\n"
        );

        return;
    }


    for (uint8_t i = 0; i < length; i++) {
        printf("%02X", data[i]);

        if (i + 1 < length) {
            printf(" ");
        }
    }

    printf("\n");



    if (!build_advertisement(data, length)) {
        return;
    }



    for (uint8_t i = 0; i < current_adv_len; i++) {
        printf("%02X", current_adv_data[i]);

        if (i + 1 < current_adv_len) {
            printf(" ");
        }
    }

    printf("\n");


    start_current_advertisement();
}


void picobeacon_update(void)
{
    if (!advertising_active) {
        return;
    }


    if (absolute_time_diff_us(
            get_absolute_time(),
            advertising_stop_time
        ) <= 0)
    {
        gap_advertisements_enable(0);

        advertising_active = false;

        printf("[BLE] Advertising stopped\n");
    }
}



void picobeacon_stop(void)
{
    if (advertising_active) {
        gap_advertisements_enable(0);
    }

    advertising_active = false;

    current_adv_len = 0;

    printf("[BLE] Advertising stopped\n");
}


void location(uint8_t choice, LocationVariant variant)
{
    uint8_t b4 = 0x02;
    uint8_t b5 = 0xA6;

    switch (variant) {
        case LOC_ALT_18BA:
            b4 = 0x18;
            b5 = 0xBA;
            break;
        case LOC_OGAS_FFA6:
            b4 = 0xFF;
            b5 = 0xA6;
            break;
        case LOC_STANDARD_02A6:
        default:
            b4 = 0x02;
            b5 = 0xA6;
            break;
    }

    uint8_t packet[] = {
        0x0A,
        0x04,
        choice,
        b4,
        b5,
        0x01
    };

    broadcast_packet(packet, sizeof(packet));
}


void droidbeacon(uint8_t yy, uint8_t zz)
{
    uint8_t packet[] = {
        0x03,
        0x04,
        0x44,
        0x81,
        yy,
        zz
    };

    broadcast_packet(packet, sizeof(packet));
}
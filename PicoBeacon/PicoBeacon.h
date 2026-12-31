#ifndef PICO_BEACON_H
#define PICO_BEACON_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>



// --- Core API Functions ---
bool picobeacon_is_ready(void);
void picobeacon_init(void);
void broadcast_packet(uint8_t *data, uint8_t length);
void picobeacon_update(void);
void picobeacon_stop(void);

typedef enum {
    LOC_STANDARD_02A6,
    LOC_ALT_18BA,
    LOC_OGAS_FFA6
} LocationVariant;

void location(uint8_t choice, LocationVariant variant);
void droidbeacon(uint8_t yy, uint8_t zz);

#endif
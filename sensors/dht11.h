#ifndef DHT11_H
#define DHT11_H
#include <stdbool.h>
#include "pico/stdlib.h"

// Rakenne mittaustuloksille
typedef struct {
    float humidity;
    float temp_celsius;
    bool is_valid;
} dht11_reading_t;

dht11_reading_t dht11_read(uint gpio_pin);

#endif //DHT11_h


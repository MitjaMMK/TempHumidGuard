#include "dht11.h"
#include "hardware/gpio.h"

#define MAX_TIMINGS 85

dht11_reading_t dht11_read(uint gpio_pin) {
    dht11_reading_t result = { .humidity = 0.0f, .temp_celsius = 0.0f, .is_valid = false};
    uint8_t data[5] = {0, 0, 0, 0, 0};
    uint8_t last_state = 1;
    uint8_t counter = 0;
    uint8_t j = 0;


// 1. Isäntälaite lähettää herätesignaalin: vedä alas vähintään 18 ms
gpio_init(gpio_pin);
gpio_set_dir(gpio_pin, GPIO_OUT);
gpio_put(gpio_pin, 0);
sleep_ms(20);

// 2. Vapauta linja ylös (20 - 40ms) ja vaihda suunta sisääntuloksi
gpio_put(gpio_pin, 1);
sleep_us(30);
gpio_set_dir(gpio_pin, GPIO_IN);
gpio_pull_up(gpio_pin);

// 3. Luetaan kahdeksanbittiset pulssit anturilta 
for (int i = 0; i < MAX_TIMINGS; i++) {
    counter = 0;
    while (gpio_get(gpio_pin) == last_state) {
        counter++;
        sleep_us(1);
        if (counter == 255) {
            break;
        }
    }
    last_state = gpio_get(gpio_pin);

    if (counter == 255) break;

    // Ohitetaan anturin 3 ensimmäistä vahvistuspulssia
    if ((i >= 4) && (i % 2 == 0)) {
        data[j / 8] <<= 1;
        // Jos pulssi kesti pidempään kuin n. 35 us, se on looginen '1'
        if (counter > 36) {
            data[j /8] |= 1;
        }
        j++;
    }
}

// 4. Tarkistussumman laskenta (40 bittiä = 5 tavua)
if ((j >= 40) && (data[4] == ((data[0] + data[1] + data[2] + data[3]) & 0xFF))) {
    result.humidity = (float)data[0];
    result.temp_celsius = (float)data[2];
    result.is_valid = true;
    }
    return result;
}
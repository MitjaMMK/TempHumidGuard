#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dht11.h"
#include "wifi_config.h"
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include <string.h>

// Valitse  datanastat (esim GPIO 15 ja GPIO 14, fyysinen nasta 20 ja 19)
#define DHT_PIN 15
#define BUTTON_PIN 14
#define RED_LED_PIN 16
#define YELLOW_LED_PIN 17
#define GREEN_LED_PIN 18

// Ajoitukset (millisekunneissa)
#define FLASH_LONG_MS 600      // Vihreän "Kaikki OK"-pulssin pituus
#define FLASH_HALF_MS (FLASH_LONG_MS / 2) // Puolikas välähndys
#define FLASH_SHORT_MS (FLASH_LONG_MS / 3)   // Nopea välähdys
#define FLASH_VERY_SHORT_MS (FLASH_LONG_MS / 6) // Erittäin nopea välähdys
#define FLASH_SUPER_SHORT_MS (FLASH_LONG_MS / 10) // Super nopea välähdys
#define PAUSE_SHORT_MS FLASH_LONG_MS // Tauko lämpötila- ja kosteusnäytön välissä
#define PAUSE_LONG_MS (FLASH_LONG_MS * 4)     // Tauko syklien välillä

// Huoltotilan kesto: 15 sekuntia testaukseen
#define MAINTENANCE_DURATION_MS 15 * 1000

// Viestinviejä verkkokoodin ja pääsilmukan välillä
// 0 = Ei mitään, 1 = Lähetetään, 2 = OK, 3 = Virhe
// volatile kertoo, että tätä muuttujaa muokataan taustaprosesseista käsin, jolloin se on luettava muistista aina uudelleen.
volatile int network_led_trigger = 0;

// Tila-automaatin tilat
typedef enum {
    STATE_EVAL_TEMP,
    STATE_EVAL_HUMID,
    STATE_FLASH_ON,
    STATE_FLASH_OFF
} led_sequence_state_t;

// Raja-arvot soittimen ihannelämpötilalle ja ihannekosteudelle
const float TEMP_ALARM_LOW = 15.0f, TEMP_WARN_LOW = 17.0f;
const float TEMP_WARN_HIGH = 24.0f, TEMP_ALARM_HIGH = 27.0f;

const float HUM_ALARM_LOW = 35.0f, HUM_WARN_LOW = 40.0f;
const float HUM_WARN_HIGH = 60.0f, HUM_ALARM_HIGH = 65.0f;

// Apufunktio, joka päättelee LED:N ja tarvittavien vilkahdusten määrän
void evaluate_condition(float value, float alarm_low, float warn_low, float warn_high, float alarm_high, uint *led_pin, int *flash_count, uint32_t *blink_duration) {
    if (value <= alarm_low) {
        *led_pin = RED_LED_PIN; // Hälytys LED
        *flash_count = 3; // Liian matala = 3 vilkahdusta
        *blink_duration = FLASH_SHORT_MS;
    }
    else if (value <= warn_low) {
        *led_pin =YELLOW_LED_PIN; // Varoitus LED
        *flash_count = 3; // Liian matala = 3 vilkahdusta
        *blink_duration = FLASH_SHORT_MS;
    }
    else if (value >= alarm_high) {
        *led_pin = RED_LED_PIN; // Hälytys LED
        *flash_count = 5; // Liian korkea = 5 vilkahdusta
        *blink_duration = FLASH_VERY_SHORT_MS;
    }
    else if (value >= warn_high) {
        *led_pin = YELLOW_LED_PIN; // Varoitus LED
        *flash_count = 5; //Liian korkea = 5 vilkahdusta
        *blink_duration = FLASH_VERY_SHORT_MS;
    } else {
        *led_pin = GREEN_LED_PIN; // Normaali tila LED
        *flash_count = 1; // OK = 1 pitkä pulssi
        *blink_duration = FLASH_LONG_MS;
    }
}

void turn_off_all_leds() {
    gpio_put(RED_LED_PIN, 0);
    gpio_put(YELLOW_LED_PIN, 0);
    gpio_put(GREEN_LED_PIN, 0);
}

// --- THINGSPEAK LÄHETYS ---

#define THINGSPEAK_SERVER "api.thingspeak.com"
#define THINGSPEAK_PORT 80

static char ts_request_buffer[256]; // Muistipaikka HTTP-viestille

// Palvelin vastaa ja yhteys suljetaan
static err_t ts_recv_cb(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    if (p == NULL) {
        tcp_close(tpcb); // ThingSpeak sulki yhteyden, valmista tuli!
        printf("ThingSpeak-lahetys onnistui!\n");
        network_led_trigger = 2; // 2 = OK, 3 pitkää vihreää
    } else {
        pbuf_free(p); // Vapautetaan vastaanotettu data
    }
    return ERR_OK;
}

// Yhteys auki, lähetetään viesti
static err_t ts_connected_cb(void *arg, struct tcp_pcb *tpcb, err_t err) {
    if (err != ERR_OK) {
        printf("Virhe: ThingSpeak yhteys epaonnisui!\n");
        network_led_trigger = 3; // 3 = Virhe, 1 pitkä punainen
        return err;
    }
    
    // Ammutaan puskuriin rakennettu GET-pyyntö matkaan
    tcp_write(tpcb, ts_request_buffer, strlen(ts_request_buffer), TCP_WRITE_FLAG_COPY);
    tcp_output(tpcb);
    tcp_recv(tpcb, ts_recv_cb); // Jäädään odottamaan vastausta
    return ERR_OK;
}

// DNS Löysi IP-osoitteen
static void ts_dns_found_cb(const char *name, const ip_addr_t *ipaddr, void *callback_arg) {
    if (ipaddr == NULL) {
        printf("Virhe: ThingSpeakin IP-osoitetta ei loytynyt!\n");
        network_led_trigger = 3; // 3 = Virhe, 1 pitkä punainen
        return;
    }
    struct tcp_pcb *pcb = tcp_new();
    tcp_connect(pcb, ipaddr, THINGSPEAK_PORT, ts_connected_cb);
}

// Funktio, jota kutsutaan pääsilmukasta

void send_to_thingspeak(float temp, float hum, int maintenance_status) {
    // Rakennetaan lähetettävä tietopaketti
    snprintf(ts_request_buffer, sizeof(ts_request_buffer),
        "GET /update?api_key=%s&field1=%.1f&field2=%.1f&field3=%d HTTP/1.1\r\n"
        "Host: %s\r\n"
        "Connection: close\r\n\r\n",
        THINGSPEAK_API_KEY, temp, hum, maintenance_status, THINGSPEAK_SERVER);
    ip_addr_t server_ip;

    //Pico W sääntö: Verkkokutsut lukittava (threadsafe)
    cyw43_arch_lwip_begin();
    err_t err = dns_gethostbyname(THINGSPEAK_SERVER, &server_ip, ts_dns_found_cb, NULL);
    if (err == ERR_OK) {
        ts_dns_found_cb(THINGSPEAK_SERVER, &server_ip, NULL); // IP oli jo välimuistissa
    }
    cyw43_arch_lwip_end();
}


int main() {
    stdio_init_all();
    
    // 1. Painikkeen alustus ja sisäinen pull-upin aktivointi
    gpio_init(BUTTON_PIN);
    gpio_set_dir(BUTTON_PIN, GPIO_IN);
    gpio_pull_up(BUTTON_PIN);

    uint leds[] = {RED_LED_PIN, YELLOW_LED_PIN, GREEN_LED_PIN};
    for (int i = 0; i < 3; i++) {
        gpio_init(leds[i]);
        gpio_set_dir(leds[i], GPIO_OUT);
        gpio_put(leds[i], 0);
    }
    
    // Odotus PuTTyn tai Serial Monitorin avaamiselle
    sleep_ms(4000);
    printf("TempHumidGuard kaynnistetty!\n");
    printf("DHT11 pinnissa GP%d | Painike pinnissa GP%d | Punainen LED pinnissa %d | Keltainen LED pinnissa %d | Vihrea LED pinnissa %d\n\n", DHT_PIN, BUTTON_PIN, RED_LED_PIN, YELLOW_LED_PIN, GREEN_LED_PIN);

    // Alustetaan Wi-Fi-piiri
    if (cyw43_arch_init()) {
        printf("Virhe: Wi-Fi-piirin alustus epaonnistui!\n");
        return 1;
    }

    // Asetetaan laite Station (STA)-tilaan, eli se yhdistää olemassa olevaan verkkoon
    cyw43_arch_enable_sta_mode();

    // Yritetään yhdistää (10 sekunnin aikakatkaisu)
    if (cyw43_arch_wifi_connect_timeout_ms(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_MIXED_PSK, 30000)) {
        printf("Virhe: Verkkoon yhdistaminen epaonnistui.\n");
    } else {
        printf("YHDISTETTY verkkoon %s\n", WIFI_SSID);
        //Haetaan ja tulostetaan laitteen saama IP-osoite
        extern cyw43_t cyw43_state;
        uint32_t ip_addr = cyw43_state.netif[0].ip_addr.addr;
        printf("IP-osoite: %lu.%lu.%lu.%lu\n\n",
        ip_addr & 0xFF, (ip_addr >> 8) & 0xFF,
        (ip_addr >> 16) & 0xFF, ip_addr >> 24);
    }

    // Huoltotilan muuttujat
    bool maintenance_mode = false;
    uint32_t maintenance_start_time = 0;


    // Tila-automaatin muuttujat
    led_sequence_state_t current_state = STATE_EVAL_TEMP;
    led_sequence_state_t next_eval_state = STATE_EVAL_HUMID; // Minne mennään vilkkusarjan jälkeen

    uint32_t state_start_time = to_ms_since_boot(get_absolute_time());
    uint32_t current_wait_time = 0; // Aloitetaan heti
    uint32_t pause_after_flashes = PAUSE_SHORT_MS;

    uint current_led_pin = GREEN_LED_PIN;
    int flashes_remaining = 0;
    uint32_t current_blink_duration = FLASH_LONG_MS; 

    // Anturin ja napin muuttujat
    uint32_t last_dht_read_time = 0;
    bool last_button_state = true; // true, ei painettu (pull-up pitää 1:ssä)
    float current_temp = 20.0f;
    float current_hum = 50.0f;

    //verkkoprotokollan muuttujat
    uint32_t last_thingspeak_send_time = 0;


    while (true) {
        // --- VERKKOLIIKENTEEN LED-VILKUTUTKSET ---
        if (network_led_trigger != 0) {
            int trigger = network_led_trigger;
            network_led_trigger = 0; // Kuitataan heti käsitellyksi

            turn_off_all_leds(); // Sammutetaan tila-automaatin valot tieltä

            if (trigger == 1) {
                // LÄHETYS: 10 super nopeaa vihreää pursketta
                for (int i=0; i<10; i++) {
                    gpio_put(GREEN_LED_PIN, 1); sleep_ms(FLASH_SUPER_SHORT_MS);
                    gpio_put(GREEN_LED_PIN, 0); sleep_ms(FLASH_SUPER_SHORT_MS);
                }
            } else if (trigger == 2) {
                // LÄHETYS OK: 2 puolikasta vihreää
                for (int i=0; i<2; i++) {
                    gpio_put(GREEN_LED_PIN, 1); sleep_ms(FLASH_HALF_MS);
                    gpio_put(GREEN_LED_PIN, 0); sleep_ms(FLASH_HALF_MS);
                }
            } else if (trigger == 3) {
                // LÄHETYS VIRHE: 10 supernopeaa puniasta
                for (int i=0; i<10; i++) {
                    gpio_put(RED_LED_PIN, 1); sleep_ms(FLASH_SUPER_SHORT_MS);
                    gpio_put(RED_LED_PIN, 0); sleep_ms(FLASH_SUPER_SHORT_MS);
                }
            }
            state_start_time = to_ms_since_boot(get_absolute_time());
            current_state = STATE_EVAL_TEMP;
            current_wait_time = 0;
        }


        uint32_t now = to_ms_since_boot(get_absolute_time());

        // --- 1. PAINIKKEEN TARKISTUS (ajetaan usein, jotta reagoi heti) ---
        bool button_state = gpio_get(BUTTON_PIN);
        //havaitaan hetki, jolloin nappi painetaan alas (tilasiirtymä 1 -> 0)
        if (last_button_state && !button_state) {
            maintenance_mode = true;
            maintenance_start_time = now;
            printf("\n*** HUOLTOTILA AKTIVOITU (%d sekuntia) ***\n", MAINTENANCE_DURATION_MS / 1000);
            sleep_ms(50); // Lyhyt debouncing-viive estää tuplapainallukset

        }
        last_button_state = button_state;

        // Tarkistetaan, onko huoltotilan aika kulunut umpeen: nyt - huollon aloitus on suurempi tai sama kuin huollon pituus --> Huolto päättyy
        if (maintenance_mode && (now-maintenance_start_time >= MAINTENANCE_DURATION_MS)) {
            maintenance_mode = false;
            printf("\n*** HUOLTOTILA PÄÄTTYNYT - Palataan normaaliin seurantaan ***\n");
        }


        // --- 2. ANTURIN LUKU AJASTETUSTI (5 sekunnin välein) ---
        
        if (now - last_dht_read_time >= 5000) {
            last_dht_read_time = now;
            dht11_reading_t reading = dht11_read(DHT_PIN);
            if (reading.is_valid) {
                current_temp = reading.temp_celsius;
                current_hum = reading.humidity;
                printf("Lampotila: %.1f C | Kosteus: %.1f %%\n",
                        current_temp, current_hum);
            }
        }

        // --- 3. VILKKUTILA-AUTOMAATTI ---
        if (now - state_start_time >= current_wait_time) {
            state_start_time = now;

            switch (current_state) {

                // Arvioidaan lämpötila ja valmistellaan vilkut
                case STATE_EVAL_TEMP:
                    evaluate_condition(current_temp, TEMP_ALARM_LOW, TEMP_WARN_LOW,
                                        TEMP_WARN_HIGH, TEMP_ALARM_HIGH,
                                        &current_led_pin, &flashes_remaining, &current_blink_duration);

                    // HuOLTOTILAN YLIAJO (Override)
                    if (maintenance_mode) {
                        current_led_pin = GREEN_LED_PIN;
                        flashes_remaining = 3; // 3 nopeaa vilkahdusta
                        current_blink_duration = FLASH_SHORT_MS;
                    }
                    
                    next_eval_state = STATE_EVAL_HUMID; // Lämpötilan jälkeen kosteuteen
                    pause_after_flashes = PAUSE_SHORT_MS; // Lämpötilan jälkeen lyhyt tauko
                    current_state = STATE_FLASH_ON;
                    current_wait_time = 0; // Siirrytään vilkkumiseen välittömästi
                    break;

                case STATE_EVAL_HUMID:
                    evaluate_condition(current_hum, HUM_ALARM_LOW, HUM_WARN_LOW, 
                                        HUM_WARN_HIGH, HUM_ALARM_HIGH,
                                        &current_led_pin, &flashes_remaining, &current_blink_duration);
                    
                    // HuOLTOTILAN YLIAJO (Override)
                    if (maintenance_mode) {
                        current_led_pin = GREEN_LED_PIN;
                        flashes_remaining = 3; // 3 nopeaa vilkahdusta
                        current_blink_duration = FLASH_SHORT_MS;
                    }

                    next_eval_state = STATE_EVAL_TEMP; // Kosteuden jälkeen takaisin lämpötilaan
                    pause_after_flashes = PAUSE_LONG_MS; // Syklin loppuun pitkä tauko
                    current_state = STATE_FLASH_ON;
                    current_wait_time = 0; // Siirrytään vilkkumiseen välittömästi
                    break;
                    
                // Sytytetään LED
                case STATE_FLASH_ON:
                    gpio_put(current_led_pin, 1);
                    current_wait_time = current_blink_duration;
                    current_state = STATE_FLASH_OFF; // Seuraavaksi sammutetaan
                    break;
                
                // Sammutetaan LED ja tarkistetaan onko vilkkuja jäljellä
                case STATE_FLASH_OFF:
                    gpio_put(current_led_pin, 0);
                    flashes_remaining--; // Vähennetään vilkkulaskuria

                    if (flashes_remaining > 0) {
                        //vilkkuja jäljellä --> odotetaan hetki ja sytytetään uudestaan
                        current_wait_time = current_blink_duration;
                        current_state = STATE_FLASH_ON;
                    } else {
                        // Vilkut vilkutettu --> siirrytään taukoon ja sen jälkeen seuraavaan mittuakseen
                        current_wait_time = pause_after_flashes;
                        current_state = next_eval_state;                        
                    }
                    break;       
            }
        }
        // --- 4. THINGSPEAK LÄHETYS (30 sekunnin välein) ---
        if (now - last_thingspeak_send_time >= 30000) {
            last_thingspeak_send_time = now;

            // Muutetaan bool-arvo numeroksi (0 tai 1) ThingSPeakia varten
            int maint_status_int = maintenance_mode ? 1: 0;

            printf("\nLahetetaan dataa ThingSpeakiin...\n");

            network_led_trigger = 1; // Lähetetään = 1, kolme todella nopeaa vihreää vilkahdusta
            send_to_thingspeak(current_temp, current_hum, maint_status_int);
        }
        // Pieni lepotila, jotta silmukka ei kuormita prosessoria turhaan
        sleep_ms(1);
    }
    return 0;
}
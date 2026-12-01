#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dht11.h"
#include "wifi_config.h"
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include <string.h>
#include <stdlib.h>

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

// Huoltotilan kesto: 60 sekuntia
#define MAINTENANCE_DURATION_MS 60 * 1000

// Wi-Fi-valvonnan ajoitukset (millisekunneissa)
#define WIFI_CHECK_INTERVAL_MS   2000   // Yhteyden tilan tarkistus 2 s välein
#define WIFI_RETRY_INTERVAL_MS   15000  // Odotus ennen uutta yhdistysyritystä
#define WIFI_CONNECT_TIMEOUT_MS  20000  // Yhden yrityksen aikakatkaisu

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
float TEMP_ALARM_LOW = 15.0f, TEMP_WARN_LOW = 17.0f;
float TEMP_WARN_HIGH = 24.0f, TEMP_ALARM_HIGH = 27.0f;

float HUM_ALARM_LOW = 35.0f, HUM_WARN_LOW = 40.0f;
float HUM_WARN_HIGH = 60.0f, HUM_ALARM_HIGH = 65.0f;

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

// Yhteysvirhe, resetointi tai aikakatkaisu.
// TÄRKEÄÄ: lwIP on jo vapauttanut pcb:n muistista, joten älä kutsu tcp_close() täällä!
static void ts_err_cb(void *arg, err_t err) {
    printf("Virhe: ThingSpeak TCP-yhteys katkesi tai aikakatkaistiin (err=%d)\n", err);
    network_led_trigger = 3; // 3 = NOK (3 lyhyttä sisäisellä LEDillä)
}

// Palvelin vastaa ja yhteys suljetaan
static err_t ts_recv_cb(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) {
    if (p == NULL) {
        // Irrotetaan callbackit ennen siistiä sulkemista
        tcp_err(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_close(tpcb); // ThingSpeak sulki yhteyden, valmista tuli!
        printf("ThingSpeak-lahetys onnistui!\n");
        network_led_trigger = 2; // 2 = OK (3 pitkää sisäisellä LEDillä)
    } else {
        tcp_recved(tpcb, p->tot_len); // Kuitataan lwIP:lle vastaanotettu data
        pbuf_free(p);                 // Vapautetaan vastaanotettu puskuri
    }
    return ERR_OK;
}

// Yhteys auki, lähetetään viesti
static err_t ts_connected_cb(void *arg, struct tcp_pcb *tpcb, err_t err) {
    if (err != ERR_OK) {
        printf("Virhe: ThingSpeak yhteys epaonnistui (err=%d)!\n", err);
        network_led_trigger = 3; // 3 = NOK
        return err;
    }

    // Ammutaan puskuriin rakennettu GET-pyyntö matkaan
    err_t write_err = tcp_write(tpcb, ts_request_buffer, strlen(ts_request_buffer), TCP_WRITE_FLAG_COPY);
    if (write_err != ERR_OK) {
        printf("Virhe: HTTP-pyynnon kirjoitus epaonnistui (err=%d)!\n", write_err);
        tcp_err(tpcb, NULL);
        tcp_abort(tpcb);
        network_led_trigger = 3; // 3 = NOK
        return ERR_ABRT;         // lwIP vaatii ERR_ABRT paluuarvoksi tcp_abortin jälkeen
    }

    tcp_output(tpcb);
    tcp_recv(tpcb, ts_recv_cb); // Jäädään odottamaan vastausta
    return ERR_OK;
}

// DNS löysi IP-osoitteen
static void ts_dns_found_cb(const char *name, const ip_addr_t *ipaddr, void *callback_arg) {
    if (ipaddr == NULL) {
        printf("Virhe: ThingSpeakin IP-osoitetta ei loytynyt!\n");
        network_led_trigger = 3; // 3 = NOK
        return;
    }

    struct tcp_pcb *pcb = tcp_new();
    if (pcb == NULL) {
        printf("Virhe: TCP-yhteyden luonti (tcp_new) epaonnistui!\n");
        network_led_trigger = 3; // 3 = NOK
        return;
    }

    // Rekisteröidään virheenkäsittelijä ENNEN yhteyden avaamista
    tcp_err(pcb, ts_err_cb);

    err_t err = tcp_connect(pcb, ipaddr, THINGSPEAK_PORT, ts_connected_cb);
    if (err != ERR_OK) {
        printf("Virhe: tcp_connect epaonnistui heti (err=%d)!\n", err);
        tcp_err(pcb, NULL);
        tcp_close(pcb);
        network_led_trigger = 3; // 3 = NOK
    }
}

// Funktio, jota kutsutaan pääsilmukasta
void send_to_thingspeak(float temp, float hum, int maintenance_status) 
{
    // Rakennetaan lähetettävä tietopaketti
    snprintf(ts_request_buffer, sizeof(ts_request_buffer),
        "GET /update?api_key=%s&field1=%.1f&field2=%.1f&field3=%d HTTP/1.1\r\n"
        "Host: %s\r\n"
        "Connection: close\r\n\r\n",
        THINGSPEAK_API_KEY, temp, hum, maintenance_status, THINGSPEAK_SERVER);
    ip_addr_t server_ip;

    // Pico W sääntö: Verkkokutsut lukittava (threadsafe)
    cyw43_arch_lwip_begin();
    err_t err = dns_gethostbyname(THINGSPEAK_SERVER, &server_ip, ts_dns_found_cb, NULL);
    if (err == ERR_OK) {
        ts_dns_found_cb(THINGSPEAK_SERVER, &server_ip, NULL); // IP oli jo välimuistissa
    } else if (err != ERR_INPROGRESS) {
        // Wi-Fi on esim. poikki eikä DNS-hakua voida edes käynnistää
        printf("Virhe: DNS-haku epaonnistui heti (err=%d)!\n", err);
        network_led_trigger = 3; // 3 = NOK
    }
    cyw43_arch_lwip_end();
}

// --- THINGSPEAK RAJA-ARVOJEN HAKU JA JSON-PARSERI ---

static char cfg_request_buffer[256];
static char cfg_response_buffer[1536];
static size_t cfg_response_len = 0;
static volatile bool cfg_request_in_progress = false;

// Välipuskuri uusille raja-arvoille (lwIP -> pääsilmukka)
static float pending_limits[8];
static volatile bool new_limits_ready = false;

// Etsii JSON-merkkijonosta avaimen (esim. "field1") ja lukee sen liukulukuarvon
static bool extract_json_float(const char *json, const char *field_name, float *out_val) 
{
    char pattern[24];
    snprintf(pattern, sizeof(pattern), "\"%s\":", field_name);

    const char *p = strstr(json, pattern);
    if (p == NULL) return false;

    p += strlen(pattern);

    // Ohitetaan mahdolliset välilyönnit ja arvoa ympäröivä lainausmerkki
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') p++;

    // Jos kenttä on tyhjä tai null, strtof ei etene (endptr == p)
    char *endptr = NULL;
    float val = strtof(p, &endptr);
    if (endptr == p) return false;

    *out_val = val;
    return true;
}

// Parsii HTTP-vastauksesta 8 raja-arvoa ja tarkistaa niiden loogisen järjestyksen
static void parse_and_stage_limits(const char *http_response) 
{
    // Varmistetaan HTTP 200 OK -vastaus
    if (strstr(http_response, "200 OK") == NULL) {
        printf("Virhe: Asetuskanava ei palauttanut 200 OK -vastausta.\n");
        return;
    }

    // Etsitään JSON-rungon alku (ensimmäinen '{'-merkki otsikoiden jälkeen)
    const char *json = strchr(http_response, '{');
    if (json == NULL) {
        printf("Virhe: Asetuskanavan vastauksesta ei loytynyt JSON-dataa.\n");
        return;
    }

    const char *fields[8] = {
        "field1", "field2", "field3", "field4",
        "field5", "field6", "field7", "field8"
    };
    float vals[8];

    for (int i = 0; i < 8; i++) {
        if (!extract_json_float(json, fields[i], &vals[i])) {
            printf("Virhe: Raja-arvoa %s ei voitu lukea (onko asetuskanavalla viela dataa?).\n", fields[i]);
            return;
        }
    }

    // Tarkistetaan looginen järjestys ennen käyttöönottoa
    bool temp_ok = (vals[0] < vals[1]) && (vals[1] < vals[2]) && (vals[2] < vals[3]);
    bool hum_ok  = (vals[4] < vals[5]) && (vals[5] < vals[6]) && (vals[6] < vals[7]);
    if (!temp_ok || !hum_ok) {
        printf("Virhe: Asetuskanavan raja-arvot eivat ole suuruusjarjestyksessa, hylataan.\n");
        return;
    }

    for (int i = 0; i < 8; i++) {
        pending_limits[i] = vals[i];
    }
    new_limits_ready = true;
}

// lwIP-callback: yhteysvirhe tai aikakatkaisu
static void cfg_err_cb(void *arg, err_t err) 
{
    printf("Virhe: Asetusten haun TCP-yhteys katkesi (err=%d)\n", err);
    cfg_request_in_progress = false;
}

// lwIP-callback: kootaan saapuva vastaus ja parsitaan yhteyden sulkeutuessa
static err_t cfg_recv_cb(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err) 
{
    if (p == NULL) {
        tcp_err(tpcb, NULL);
        tcp_recv(tpcb, NULL);
        tcp_close(tpcb);
        cfg_request_in_progress = false;

        parse_and_stage_limits(cfg_response_buffer);
    } else {
        size_t space_left = sizeof(cfg_response_buffer) - 1 - cfg_response_len;
        if (space_left > 0) {
            u16_t copy_len = (p->tot_len < space_left) ? p->tot_len : (u16_t)space_left;
            pbuf_copy_partial(p, cfg_response_buffer + cfg_response_len, copy_len, 0);
            cfg_response_len += copy_len;
            cfg_response_buffer[cfg_response_len] = '\0';
        }
        tcp_recved(tpcb, p->tot_len);
        pbuf_free(p);
    }
    return ERR_OK;
}

// lwIP-callback: yhteys auki, lähetetään GET-pyyntö
static err_t cfg_connected_cb(void *arg, struct tcp_pcb *tpcb, err_t err) 
{
    if (err != ERR_OK) {
        printf("Virhe: Asetuskanavaan yhdistaminen epaonnistui (err=%d)\n", err);
        cfg_request_in_progress = false;
        return err;
    }

    err_t write_err = tcp_write(tpcb, cfg_request_buffer, strlen(cfg_request_buffer), TCP_WRITE_FLAG_COPY);
    if (write_err != ERR_OK) {
        printf("Virhe: Asetuspyynnon kirjoitus epaonnistui (err=%d)\n", write_err);
        tcp_err(tpcb, NULL);
        tcp_abort(tpcb);
        cfg_request_in_progress = false;
        return ERR_ABRT;
    }

    tcp_output(tpcb);
    tcp_recv(tpcb, cfg_recv_cb);
    return ERR_OK;
}

// lwIP-callback: DNS-osoite löytyi
static void cfg_dns_found_cb(const char *name, const ip_addr_t *ipaddr, void *callback_arg) 
{
    if (ipaddr == NULL) {
        printf("Virhe: DNS-haku epaonnistui asetuksia haettaessa.\n");
        cfg_request_in_progress = false;
        return;
    }

    struct tcp_pcb *pcb = tcp_new();
    if (pcb == NULL) {
        printf("Virhe: tcp_new epaonnistui asetuksia haettaessa.\n");
        cfg_request_in_progress = false;
        return;
    }

    tcp_err(pcb, cfg_err_cb);

    err_t err = tcp_connect(pcb, ipaddr, THINGSPEAK_PORT, cfg_connected_cb);
    if (err != ERR_OK) {
        printf("Virhe: tcp_connect epaonnistui asetuksia haettaessa (err=%d)\n", err);
        tcp_err(pcb, NULL);
        tcp_close(pcb);
        cfg_request_in_progress = false;
    }
}

// Funktio, jota kutsutaan pääsilmukasta
void fetch_limits_from_thingspeak(void) 
{
    if (cfg_request_in_progress) {
        return; // Edellinen haku on vielä kesken
    }

    if (strlen(THINGSPEAK_CONFIG_READ_KEY) > 0) {
        snprintf(cfg_request_buffer, sizeof(cfg_request_buffer),
            "GET /channels/%s/feeds/last.json?api_key=%s HTTP/1.0\r\n"
            "Host: %s\r\n"
            "Connection: close\r\n\r\n",
            THINGSPEAK_CONFIG_CHANNEL_ID, THINGSPEAK_CONFIG_READ_KEY, THINGSPEAK_SERVER);
    } else {
        snprintf(cfg_request_buffer, sizeof(cfg_request_buffer),
            "GET /channels/%s/feeds/last.json HTTP/1.0\r\n"
            "Host: %s\r\n"
            "Connection: close\r\n\r\n",
            THINGSPEAK_CONFIG_CHANNEL_ID, THINGSPEAK_SERVER);
    }

    ip_addr_t server_ip;

    cyw43_arch_lwip_begin();
    cfg_request_in_progress = true;
    cfg_response_len = 0;
    cfg_response_buffer[0] = '\0';

    err_t err = dns_gethostbyname(THINGSPEAK_SERVER, &server_ip, cfg_dns_found_cb, NULL);
    if (err == ERR_OK) {
        cfg_dns_found_cb(THINGSPEAK_SERVER, &server_ip, NULL);
    } else if (err != ERR_INPROGRESS) {
        printf("Virhe: Asetusten DNS-haku epaonnistui heti (err=%d)\n", err);
        cfg_request_in_progress = false;
    }
    cyw43_arch_lwip_end();
}

static void print_wifi_ip(void) 
{
    uint32_t ip_addr = cyw43_state.netif[0].ip_addr.addr;
    printf("IP-osoite: %lu.%lu.%lu.%lu\n\n",
           ip_addr & 0xFF, (ip_addr >> 8) & 0xFF,
           (ip_addr >> 16) & 0xFF, ip_addr >> 24);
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

    // Wi-Fi-valvonnan tilamuuttujat
    bool wifi_connected = false;
    bool wifi_connecting = false;
    uint32_t last_wifi_check_time = 0;
    uint32_t last_wifi_attempt_time = to_ms_since_boot(get_absolute_time());

    // Asetetaan laite Station (STA) -tilaan ja aloitetaan yhdistys heti taustalla
    cyw43_arch_enable_sta_mode();
    printf("Yhdistetaan verkkoon %s taustalla (offline-kaytto heti valmis)...\n", WIFI_SSID);
    if (cyw43_arch_wifi_connect_async(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_MIXED_PSK) == 0) {
        wifi_connecting = true;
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
    uint32_t last_config_fetch_time = to_ms_since_boot(get_absolute_time());


    // Sisäinen LED (verkkostatus) muuttujat
    int net_flashes_remaining = 0;
    uint32_t net_blink_duration = 0;
    uint32_t net_led_timer = 0;
    bool net_led_on = false;

    while (true) 
    {
        uint32_t now = to_ms_since_boot(get_absolute_time());

        // --- 0. WI-FI-YHTEYDEN VALVONTA JA EI-BLOKKAAVA UUDELLEENYHDISTYS ---
        if (now - last_wifi_check_time >= WIFI_CHECK_INTERVAL_MS) {
            last_wifi_check_time = now;
            int link_status = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);

            if (link_status == CYW43_LINK_UP) {
                if (!wifi_connected) {
                    wifi_connected = true;
                    wifi_connecting = false;
                    printf("\n*** WI-FI YHDISTETTY UUDELLEEN ***\n");
                    print_wifi_ip();
                    fetch_limits_from_thingspeak(); // Haetaan ajantasaiset raja-arvot heti
                }
            } else {
                // Yhteys on poikki tai kesken (DOWN, FAIL, NONET, BADAUTH, JOIN, NOIP)
                if (wifi_connected) {
                    wifi_connected = false;
                    wifi_connecting = false;
                    printf("\n*** VAROITUS: Wi-Fi-yhteys katkesi (tila=%d)! ***\n", link_status);
                    network_led_trigger = 3; // 3 lyhyttä NOK-vilkahdusta sisäisellä LEDillä
                }

                if (!wifi_connecting) {
                    // Aloitetaan uusi taustayhdistys odotusajan täytyttyä
                    if (now - last_wifi_attempt_time >= WIFI_RETRY_INTERVAL_MS) {
                        printf("Yritetaan yhdistaa Wi-Fi-verkkoon %s taustalla...\n", WIFI_SSID);
                        int err = cyw43_arch_wifi_connect_async(WIFI_SSID, WIFI_PASSWORD, CYW43_AUTH_WPA2_MIXED_PSK);
                        last_wifi_attempt_time = now;
                        if (err == 0) {
                            wifi_connecting = true;
                        } else {
                            printf("Virhe: wifi_connect_async epaonnistui (err=%d)\n", err);
                        }
                    }
                } else {
                    // Yhdistys käynnissä: tarkistetaan epäonnistuminen (väh. 3 s yrityksestä) tai aikakatkaisu
                    bool failed = (link_status < 0) && (now - last_wifi_attempt_time >= 3000);
                    bool timed_out = (now - last_wifi_attempt_time >= WIFI_CONNECT_TIMEOUT_MS);

                    if (failed || timed_out) {
                        printf("Wi-Fi-uudelleenyhdistys epaonnistui (tila=%d). Seuraava yritys %d s kuluttua.\n",
                               link_status, WIFI_RETRY_INTERVAL_MS / 1000);
                        if (timed_out) {
                            cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA); // Nollataan jumiutunut yritys
                        }
                        wifi_connecting = false;
                        last_wifi_attempt_time = now;
                    }
                }
            }
        }

        // --- VERKKOLIIKENTEEN LED-VILKUTUTKSET ---
        if (network_led_trigger != 0) {
            int trigger = network_led_trigger;
            network_led_trigger = 0; // Kuitataan heti käsitellyksi

            if (trigger == 1) 
            {
                // LÄHETYS: 10 super nopeaa  pursketta
                net_flashes_remaining = 10;
                net_blink_duration = FLASH_SUPER_SHORT_MS;
               
            }
            else if (trigger == 2) 
            {
                // LÄHETYS OK: 3 pitkää 
                net_flashes_remaining = 3;
                net_blink_duration = FLASH_LONG_MS;
            }
            else if (trigger == 3) 
            {
                // LÄHETYS VIRHE: 3 lyhyttä
                net_flashes_remaining = 3;
                net_blink_duration = FLASH_SHORT_MS;
            }
            net_led_on = true;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, 1);
            net_led_timer = now;
        }
        if (net_flashes_remaining > 0 && (now - net_led_timer >= net_blink_duration)) 
        {
            net_led_timer = now;
            net_led_on = !net_led_on;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, net_led_on ? 1 : 0);
            if (!net_led_on) 
            {
                net_flashes_remaining--;
            }
        }

        

        // --- 1. PAINIKKEEN TARKISTUS (ajetaan usein, jotta reagoi heti) ---
        bool button_state = gpio_get(BUTTON_PIN);
        //havaitaan hetki, jolloin nappi painetaan alas (tilasiirtymä 1 -> 0)
        if (last_button_state && !button_state) 
        {
            if (!maintenance_mode) 
            {
                maintenance_mode = true;
                maintenance_start_time = now;
                printf("\n*** HUOLTOTILA AKTIVOITU (%d sekuntia) ***\n", MAINTENANCE_DURATION_MS / 1000);
            }
            else 
            {
                maintenance_mode = false;
                printf("\n*** HUOLTOTILA PÄÄTETTY PAINIKKEELLA - Palataan normaaliin seurantaan ***\n");
            }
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
        if (now - last_thingspeak_send_time >= 30000) 
        {
            last_thingspeak_send_time = now;

            if (wifi_connected) {
                int maint_status_int = maintenance_mode ? 1 : 0;
                printf("\nLahetetaan dataa ThingSpeakiin...\n");
                network_led_trigger = 1; // 10 nopeaa pursketta
                send_to_thingspeak(current_temp, current_hum, maint_status_int);
            } else {
                printf("\nThingSpeak-lahetys ohitettu: ei Wi-Fi-yhteytta.\n");
                network_led_trigger = 3; // 3 lyhyttä NOK-vilkahdusta
            }
        }

        // --- 5. RAJA-ARVOJEN HAKU ASETUSKANAVALTA (60 sekunnin välein) ---
        if (now - last_config_fetch_time >= 60000) 
        {
            last_config_fetch_time = now;
            if (wifi_connected) 
            {
                printf("\nHaetaan raja-arvot ThingSpeakin asetuskanavalta...\n");
                fetch_limits_from_thingspeak();
            }
        }

        // Otetaan uudet raja-arvot turvallisesti käyttöön, jos haku onnistui
        if (new_limits_ready) 
        {
            cyw43_arch_lwip_begin();
            TEMP_ALARM_LOW  = pending_limits[0];
            TEMP_WARN_LOW   = pending_limits[1];
            TEMP_WARN_HIGH  = pending_limits[2];
            TEMP_ALARM_HIGH = pending_limits[3];
            HUM_ALARM_LOW   = pending_limits[4];
            HUM_WARN_LOW    = pending_limits[5];
            HUM_WARN_HIGH   = pending_limits[6];
            HUM_ALARM_HIGH  = pending_limits[7];
            new_limits_ready = false;
            cyw43_arch_lwip_end();

            printf("Raja-arvot paivitetty! Temp: [%.1f / %.1f / %.1f / %.1f] | Hum: [%.1f / %.1f / %.1f / %.1f]\n",
                   TEMP_ALARM_LOW, TEMP_WARN_LOW, TEMP_WARN_HIGH, TEMP_ALARM_HIGH,
                   HUM_ALARM_LOW, HUM_WARN_LOW, HUM_WARN_HIGH, HUM_ALARM_HIGH);
        }
        // Pieni lepotila, jotta silmukka ei kuormita prosessoria turhaan
        sleep_ms(1);
    }
    return 0;
}
# TempHumidGuard

**TempHumidGuard** on Raspberry Pi Pico W / Pico 2 W -mikrokontrolleriin ja ThingSpeak-pilvipalveluun perustuva olosuhdevalvontajärjestelmä soittimien (tai muiden herkkien kohteiden) lämpötilan ja ilmankosteuden seurantaan.

Järjestelmä toimii täysin itsenäisesti myös **offline-tilassa** paikallisten status-LEDien ja huoltopainikkeen avulla. Verkkoyhteyden ollessa saatavilla laite lähettää mittausdataa ThingSpeakiin ja hakee automaattisesti selaimen käyttöliittymästä (`frontend/`) päivitetyt hälytys- ja varoitusrajat.

---

## Järjestelmän rakenne

```text
TempHumidGuard/
├── main.c                  # Pääohjelma, LED-tila-automaatti, lwIP-verkkokoodi ja JSON-parseri
├── wifi_config.example.h   # Mallitiedosto Wi-Fi- ja ThingSpeak-tunnuksille
├── CMakeLists.txt          # Pico SDK -käännöskonfiguraatio (.uf2-tiedoston luonti)
├── sensors/
│   ├── dht11.c             # DHT11-anturin ajuri
│   └── dht11.h             # DHT11-anturin otsikkotiedosto
└── frontend/               # GitHub Pages -yhteensopiva selainkäyttöliittymä (Chart.js)
    ├── index.html
    ├── css/                # Tyylitiedostot
    └── script/             # ThingSpeak-haut ja kuvaajien piirto
```

---

## Laitteisto ja kytkennät

Firmware on toteutettu Raspberry Pi Pico W / Pico 2 W -alustalle (`pico_cyw43_arch_lwip_threadsafe_background`).

| Komponentti | GPIO-pinni | Fyysinen nasta | Huomio |
| :--- | :---: | :---: | :--- |
| **DHT11-anturi** | `GP15` | 20 | Datanasta |
| **Huoltopainike** | `GP14` | 19 | Sisäinen *pull-up* käytössä (kytketään maahan / GND) |
| **Punainen LED** | `GP16` | 21 | Hälytystila (etuvastuksen kautta) |
| **Keltainen LED** | `GP17` | 22 | Varoitustila (etuvastuksen kautta) |
| **Vihreä LED** | `GP18` | 24 | Normaali tila ja huoltotila (etuvastuksen kautta) |
| **Sisäinen LED** | `CYW43` | — | Verkkoliikenteen ja Wi-Fi-yhteyden status |

---

## Firmwaren toiminta

Firmware on toteutettu **ei-blokkaavalla pääsilmukalla**, jotta painike, anturin luku, ulkoiset status-LEDit, sisäinen verkko-LED ja taustalla tapahtuva Wi-Fi-hallinta toimivat rinnakkain toisiaan häiritsemättä.

### Ajoitukset
* **Painikkeen luku:** Jatkuva (reagoi välittömästi, 50 ms debouncing).
* **Wi-Fi-yhteyden valvonta:** Tilan tarkistus 2 s välein. Katkoksen tai offline-käynnistyksen yhteydessä laite yrittää yhdistää taustalla uudelleen 15 s välein (20 s aikakatkaisu).
* **DHT11-mittaus:** 5 sekunnin välein.
* **ThingSpeak-lähetys:** 30 sekunnin välein.
* **Raja-arvojen haku asetuskanavalta:** Heti Wi-Fi-yhteyden muodostuessa sekä 60 sekunnin välein.
* **Huoltotilan kesto:** 60 sekuntia (voidaan myös kytkeä pois päältä painamalla painiketta uudelleen).

### Ulkoisten LEDien vilkkukoodit
Tila-automaatti esittää ensin **lämpötilan** tilan, pitää lyhyen tauon (600 ms), esittää **kosteuden** tilan ja pitää syklien välissä pitkän tauon (2400 ms).

| Tila | LED | Vilkkukuvio | Pulssin kesto |
| :--- | :--- | :--- | :---: |
| **Ihanteellinen (OK)** | Vihreä | 1 pitkä pulssi | 600 ms |
| **Varoitus – liian matala** | Keltainen | 3 lyhyttä vilkahdusta | 200 ms |
| **Varoitus – liian korkea** | Keltainen | 5 erittäin lyhyttä vilkahdusta | 100 ms |
| **Hälytys – liian matala** | Punainen | 3 lyhyttä vilkahdusta | 200 ms |
| **Hälytys – liian korkea** | Punainen | 5 erittäin lyhyttä vilkahdusta | 100 ms |
| **Huoltotila (yliajo)** | Vihreä | 3 lyhyttä vilkahdusta (molemmissa sykleissä) | 200 ms |

### Sisäisen LEDin verkkostatus
| Tapahtuma | Vilkkukuvio | Pulssin kesto |
| :--- | :--- | :---: |
| **Lähetetään dataa ThingSpeakiin** | 10 supernopeaa pursketta | 60 ms |
| **Lähetys onnistui (OK)** | 3 pitkää vilkahdusta | 600 ms |
| **Virhe / Yhteys poikki (NOK)** | 3 lyhyttä vilkahdusta | 200 ms |

---

## ThingSpeak-integraatio

Järjestelmä hyödyntää kahta erillistä ThingSpeak-kanavaa:

1. **Kanava 1 – Mittausdata** *(Pico kirjoittaa -> Frontend lukee)*
   * `field1`: Lämpötila (°C)
   * `field2`: Suhteellinen ilmankosteus (%)
   * `field3`: Huoltotila (`0` = normaali valvonta, `1` = huoltotila aktiivinen)

2. **Kanava 2 – Raja-arvoasetukset** *(Frontend kirjoittaa -> Pico ja Frontend lukevat)*
   Pico hakee uusimman tietueen osoitteesta `/channels/<ID>/feeds/last.json`, parsii 8 liukulukua ja tarkistaa niiden loogisen suuruusjärjestyksen ennen käyttöönottoa. Offline-käynnistyksessä käytetään alla olevia oletusarvoja:

| Kenttä | Muuttuja | Oletusarvo |
| :--- | :--- | :---: |
| `field1` | `TEMP_ALARM_LOW` | 15.0 °C |
| `field2` | `TEMP_WARN_LOW` | 17.0 °C |
| `field3` | `TEMP_WARN_HIGH` | 24.0 °C |
| `field4` | `TEMP_ALARM_HIGH` | 27.0 °C |
| `field5` | `HUM_ALARM_LOW` | 35.0 % |
| `field6` | `HUM_WARN_LOW` | 40.0 % |
| `field7` | `HUM_WARN_HIGH` | 60.0 % |
| `field8` | `HUM_ALARM_HIGH` | 65.0 % |

---

## Käyttöönotto ja kääntäminen (Firmware)

### 1. Luo tunnustiedosto
Kopioi `wifi_config.example.h` nimellä `wifi_config.h` projektin juureen ja täytä omat tietosi:

```c
#define WIFI_SSID                    "OMAN_WIFIN_NIMI"
#define WIFI_PASSWORD                "OMAN_WIFIN_SALASANA"
#define THINGSPEAK_API_KEY           "MITTAUSKANAVAN_WRITE_API_KEY"
#define THINGSPEAK_CONFIG_CHANNEL_ID "ASETUSKANAVAN_CHANNEL_ID"
#define THINGSPEAK_CONFIG_READ_KEY   "ASETUSKANAVAN_READ_API_KEY" // Jätä "" jos Public
```

> **Tietoturva:** Pidä `wifi_config.h` pois versionhallinnasta lisäämällä se `.gitignore`-tiedostoon.

### 2. Käännä ja asenna Picolle
Varmista, että **Raspberry Pi Pico SDK** on asennettu (esim. VS Coden virallinen *Raspberry Pi Pico* -laajennus):

```bash
mkdir build && cd build
cmake ..
make -j4
```

1. Pidä Picon **BOOTSEL**-painiketta pohjassa ja kytke USB-kaapeli tietokoneeseen.
2. Kopioi `build/TempHumidGuard.uf2` Picon massamuistiasemalle.
3. Avaa USB-sarjamonitori (esim. PuTTY tai VS Code Serial Monitor) nähdäksesi käynnistys-, mittaus- ja verkkolokit.

---

## Selainkäyttöliittymä (`frontend/`)

Kansiossa `frontend/` sijaitsee puhdas HTML/CSS/JavaScript-sovellus, joka:
* hakee mittausdatan ThingSpeakista ja piirtää lämpötila- ja kosteuskäyrät **Chart.js**-kirjastolla,
* näyttää hälytys- ja varoitusrajat katkoviivoina kuvaajien päällä sekä ajantasaisen huoltotilan,
* mahdollistaa kaikkien 8 raja-arvon päivittämisen ThingSpeakin asetuskanavalle (Write API Key tallennetaan vain käyttäjän oman selaimen `localStorage`-muistiin).

Sovellus voidaan ajaa paikallisesti VS Coden **Live Server** -laajennuksella tai julkaista suoraan **GitHub Pagesissa**.

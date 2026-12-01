# Soittimen olosuhdemonitori (ThingSpeak + Chart.js)

Kevyt verkkosovellus (frontend) soittimen säilytysolosuhteiden seurantaan ja hälytysrajojen etähallintaan. Sovellus visualisoi Raspberry Pi Pico W -mikrokontrollerin ja DHT11-anturin mittaamat lämpötila- ja kosteustiedot ThingSpeak-pilvipalvelusta sekä mahdollistaa varoitus- ja hälytysrajojen muokkaamisen suoraan selaimesta.

Sovellus on toteutettu puhtaalla HTML:llä, CSS:llä ja JavaScriptillä ilman erillistä taustapalvelinta, joten se voidaan julkaista suoraan **GitHub Pagesissa**.

---

## Ominaisuudet

* **Reaaliaikaiset tilakortit:** Näyttää viimeisimmän lämpötilan, ilmankosteuden sekä laitteen huoltotilan (`0` = normaali valvonta, `1` = huoltotila). Värikoodaus reagoi automaattisesti asetettuihin rajoihin (Ihanteellinen / Varoitus / Hälytys).
* **Interaktiiviset kuvaajat (Chart.js):** Piirtää lämpötila- ja kosteushistorian viivakaavioina sekä näyttää ylä- ja alarajat katkoviivoina suoraan kuvaajien päällä.
* **Etähallittavat raja-arvot:** Käyttäjä voi muokata kaikkia 8 raja-arvoa selainlomakkeella. Lomake tarkistaa arvojen loogisen suuruusjärjestyksen ennen lähetystä.
* **Automaattinen päivitys:** Hakee uudet mittaukset ja raja-arvot taustalla 20 sekunnin välein.

---

## Arkkitehtuuri ja ThingSpeakin toiminta

ThingSpeak toimii järjestelmässä kevyenä pilvitietokantana ja viestinvälittäjänä Raspberry Pi Picon ja selainsovelluksen välillä. Koska ThingSpeak tukee suoraan **CORS**-otsikoita (Cross-Origin Resource Sharing), selaimen JavaScript voi kutsua ThingSpeakin REST-rajapintaa suoraan `fetch()`-funktioilla ilman omaa backend-palvelinta.

### Kaksikanavainen toteutus
ThingSpeakin ilmaisversio (**Free**) tarjoaa enintään **4 kanavaa**, joissa kussakin on **8 kenttää** (`field1`–`field8`). Kaksisuuntainen tiedonsiirto on jaettu kahdelle erilliselle kanavalle, jotta mittausdata ja asetukset pysyvät selkeästi erillään:

1. **Kanava 1 — Mittausdata** *(Pico kirjoittaa -> Frontend lukee)*
   * `field1`: Lämpötila (°C, DHT11)
   * `field2`: Suhteellinen ilmankosteus (%, DHT11)
   * `field3`: Huoltotila (`0` = pois, `1` = päällä)

2. **Kanava 2 — Raja-arvoasetukset** *(Frontend kirjoittaa -> Frontend ja Pico lukevat)*

| Kenttä | Muuttuja | Oletusarvo | Kuvaus |
| :--- | :--- | :---: | :--- |
| `field1` | `TEMP_ALARM_LOW` | 15.0 °C | Lämpötilan alahälytys |
| `field2` | `TEMP_WARN_LOW` | 17.0 °C | Lämpötilan alavaroitus |
| `field3` | `TEMP_WARN_HIGH` | 24.0 °C | Lämpötilan ylävaroitus |
| `field4` | `TEMP_ALARM_HIGH` | 27.0 °C | Lämpötilan ylähälytys |
| `field5` | `HUM_ALARM_LOW` | 35.0 % | Kosteuden alahälytys |
| `field6` | `HUM_WARN_LOW` | 40.0 % | Kosteuden alavaroitus |
| `field7` | `HUM_WARN_HIGH` | 60.0 % | Kosteuden ylävaroitus |
| `field8` | `HUM_ALARM_HIGH` | 65.0 % | Kosteuden ylähälytys |

### ThingSpeak Free -palvelun huomioitavat rajoitukset
* **15 sekunnin kirjoitusväli:** Ilmaisversiossa samaan kanavaan voi lähettää uuden päivityksen enintään kerran 15 sekunnissa. Jos asetuksia yritetään tallentaa liian nopeasti peräkkäin, ThingSpeak hylkää pyynnön ja palauttaa arvon `0`.
* **Lukemisen aikaväli ja viestikiintiö:** Ilmaistili on tarkoitettu ei-kaupalliseen pienkäyttöön (enintään ~3 miljoonaa viestiä vuodessa). Frontendin 20 sekunnin päivitysväli pysyy hyvin rajojen sisällä, ja selain hakee kerralla viimeisimmät 40 mittauspistettä (`feeds.json?results=40`) sekä uusimmat asetukset (`feeds/last.json`).
* **Ei push-ilmoituksia:** ThingSpeak ei lähetä muutoksia automaattisesti Picolle tai selaimelle (ei WebSocket-yhteyttä), vaan sekä Pico että frontend pollaavat (kysyvät) uusimmat tiedot säännöllisin väliajoin HTTP GET -pyynnöillä.

---

## Tiedostorakenne

```text
.
├── index.html   # Sivun rakenne, statuskortit, canvas-kuvaajat ja asetuslomake
├── style.css    # Responsiivinen ulkoasu (CSS Grid) ja tilojen värikoodaus
├── app.js       # ThingSpeak-haut, Chart.js-piirto, validointi ja asetusten tallennus
└── README.md    # Projektin dokumentaatio
```

---

## Käyttöönotto ja paikallinen kehitys

1. **Kloonaa repositorio** omalle koneellesi:
   ```bash
   git clone [https://github.com/](https://github.com/)<OMA_KAYTTAJATUNNUS>/<REPON_NIMI>.git
   cd <REPON_NIMI>
   ```
2. **Määritä kanavatiedot** tiedoston `app.js` yläosaan:
   ```javascript
   const DATA_CHANNEL_ID = "OMAN_MITTAUSKANAVAN_ID";
   const DATA_READ_KEY = ""; // Jätä tyhjäksi jos kanava on Public

   const CONFIG_CHANNEL_ID = "OMAN_ASETUSKANAVAN_ID";
   const CONFIG_READ_KEY = ""; // Jätä tyhjäksi jos kanava on Public
   ```
3. **Avaa projekti VS Codessa** ja käynnistä se **Live Server** -laajennuksella (klikkaa oikealla `index.html` -> *Open with Live Server*).
4. Syötä sivun alaosan lomakkeeseen asetuskanavan **Write API Key** ja tallenna aloitusarvot ThingSpeakiin.

---

## Julkaisu GitHub Pagesiin

1. Vie tiedostot GitHub-repositorioon (`main`-haaraan).
2. Avaa GitHubissa **Settings -> Pages**.
3. Valitse **Source:** `Deploy from a branch`, haara `main` ja kansio `/ (root)`.
4. Tallenna asetukset — sivusto julkaistaan osoitteeseen `https://<OMA_KAYTTAJATUNNUS>.github.io/<REPON_NIMI>/`.

---

## Tietoturva

* **Write API Key:** Kirjoitusavainta **ei koskaan tallenneta** lähdekoodiin tai Git-historiaan. Avain syötetään käyttöliittymässä ja tallennetaan vain käyttäjän oman selaimen `localStorage`-muistiin.
* **Read API Key:** Jos kanavat ovat julkisia (*Public*), lukuavaimia ei tarvita lainkaan. Jos yksityisen kanavan Read API Key lisätään julkiseen `app.js`-tiedostoon, se antaa kenelle tahansa lukuoikeuden kanavan dataan, mutta ei oikeuta muuttamaan asetuksia tai lähettämään dataa.

---

## Käytetyt teknologiat

* **Frontend:** HTML5, CSS3, JavaScript (ES6+, Fetch API)
* **Visualisointi:** [Chart.js](https://www.chartjs.org/) (CDN)
* **Pilvipalvelu:** [ThingSpeak](https://thingspeak.com/) REST API
* **Laitteisto:** Raspberry Pi Pico W 2 + DHT11 lämpötila- ja kosteusanturi
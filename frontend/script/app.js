// === ASETUKSET:  THINGSPEAK ===
const DATA_CHANNEL_ID = "3539744";
const DATA_READ_KEY = "M21NP7AN30YS86X8"; 
const CONFIG_CHANNEL_ID = "3604731";
const CONFIG_READ_KEY = "BTZ5OXFU25GRFNT4"; 
const RESULTS_COUNT = 40;       // Montako mittauspistettä piirretään
const REFRESH_INTERVAL_MS = 20000; // Päivitysväli (20 sekuntia)

// Oletusraja-arvot (oletusarvot)
let limits = {
    tempAlarmLow: 15.0, tempWarnLow: 17.0, tempWarnHigh: 24.0, tempAlarmHigh: 27.0,
    humAlarmLow: 35.0, humWarnLow: 40.0, humWarnHigh: 60.0, humAlarmHigh: 65.0
};

let tempChart = null;
let humChart = null;

// --- 1. HAE RAJA-ARVOT ASETUSKANAVALTA ---
async function fetchLimits() {
    if (!CONFIG_CHANNEL_ID || CONFIG_CHANNEL_ID.includes("OMAN")) return;

    const keyParam = CONFIG_READ_KEY ? `?api_key=${CONFIG_READ_KEY}` : "";
    const url = `https://api.thingspeak.com/channels/${CONFIG_CHANNEL_ID}/feeds/last.json${keyParam}`;

    try {
        const res = await fetch(url);
        const data = await res.json();

        // Päivitetään vain, jos kanavalla on jo tallennettuja arvoja
        if (data && data.field1 !== undefined && data.field1 !== null) {
            limits = {
                tempAlarmLow: parseFloat(data.field1),
                tempWarnLow: parseFloat(data.field2),
                tempWarnHigh: parseFloat(data.field3),
                tempAlarmHigh: parseFloat(data.field4),
                humAlarmLow: parseFloat(data.field5),
                humWarnLow: parseFloat(data.field6),
                humWarnHigh: parseFloat(data.field7),
                humAlarmHigh: parseFloat(data.field8)
            };
        }
    } catch (err) {
        console.error("Virhe raja-arvojen haussa:", err);
    }
    populateForm();
}

function populateForm() {
    Object.keys(limits).forEach(key => {
        const el = document.getElementById(key);
        if (el) el.value = limits[key];
    });
}

// --- 2. HAE MITTAUSDATA JA PÄIVITÄ NÄKYMÄ ---
async function fetchSensorData() {
    const keyParam = DATA_READ_KEY ? `&api_key=${DATA_READ_KEY}` : "";
    const url = `https://api.thingspeak.com/channels/${DATA_CHANNEL_ID}/feeds.json?results=${RESULTS_COUNT}${keyParam}`;

    try {
        const res = await fetch(url);
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
        const json = await res.json();
        const feeds = json.feeds || [];

        if (feeds.length === 0) {
            document.getElementById("last-updated").textContent = "Kanavalla ei ole vielä dataa.";
            return;
        }

        const labels = feeds.map(f =>
            new Date(f.created_at).toLocaleTimeString("fi-FI", { hour: "2-digit", minute: "2-digit" })
        );
        const temps = feeds.map(f => (f.field1 !== null ? parseFloat(f.field1) : null));
        const hums = feeds.map(f => (f.field2 !== null ? parseFloat(f.field2) : null));

        // Uusin mittauspiste statuskortteihin
        const latest = feeds[feeds.length - 1];
        updateStatusCards(
            parseFloat(latest.field1),
            parseFloat(latest.field2),
            parseInt(latest.field3, 10)
        );

        const timeStr = new Date(latest.created_at).toLocaleString("fi-FI");
        document.getElementById("last-updated").textContent = `Viimeisin mittaus: ${timeStr}`;

        // Päivitetään kuvaajat
        renderChart("tempChart", tempChart, c => tempChart = c, labels, temps, "Lämpötila (°C)", "#ef4444",
            limits.tempAlarmLow, limits.tempWarnLow, limits.tempWarnHigh, limits.tempAlarmHigh);

        renderChart("humChart", humChart, c => humChart = c, labels, hums, "Kosteus (%)", "#3b82f6",
            limits.humAlarmLow, limits.humWarnLow, limits.humWarnHigh, limits.humAlarmHigh);

    } catch (err) {
        console.error("Virhe datan haussa:", err);
        document.getElementById("last-updated").textContent = "Virhe haettaessa dataa ThingSpeakista.";
    }
}

function getStatus(val, alarmLow, warnLow, warnHigh, alarmHigh) {
    if (isNaN(val)) return { text: "Ei arvoa", cls: "" };
    if (val <= alarmLow || val >= alarmHigh) return { text: "HÄLYTYS", cls: "status-alarm" };
    if (val <= warnLow || val >= warnHigh) return { text: "VAROITUS", cls: "status-warn" };
    return { text: "IHANTEELLINEN", cls: "status-ok" };
}

function updateStatusCards(temp, hum, maint) {
    document.getElementById("current-temp").textContent = isNaN(temp) ? "-- °C" : `${temp.toFixed(1)} °C`;
    document.getElementById("current-hum").textContent = isNaN(hum) ? "-- %" : `${hum.toFixed(1)} %`;

    const tStat = getStatus(temp, limits.tempAlarmLow, limits.tempWarnLow, limits.tempWarnHigh, limits.tempAlarmHigh);
    const tBadge = document.getElementById("temp-status");
    tBadge.textContent = tStat.text;
    tBadge.className = `badge ${tStat.cls}`;

    const hStat = getStatus(hum, limits.humAlarmLow, limits.humWarnLow, limits.humWarnHigh, limits.humAlarmHigh);
    const hBadge = document.getElementById("hum-status");
    hBadge.textContent = hStat.text;
    hBadge.className = `badge ${hStat.cls}`;

    const isMaint = maint === 1;
    document.getElementById("current-maint").textContent = isMaint ? "PÄÄLLÄ (1)" : "POIS (0)";
    const mBadge = document.getElementById("maint-status");
    mBadge.textContent = isMaint ? "Huoltotila aktiivinen" : "Normaali valvonta";
    mBadge.className = `badge ${isMaint ? "status-maint" : "status-ok"}`;
}

// --- 3. PIIRRÄ TAI PÄIVITÄ CHART.JS-KUVAAJA ---
function renderChart(canvasId, chartRef, setChartRef, labels, values, label, color, aLow, wLow, wHigh, aHigh) {
    const lineData = val => labels.map(() => val);
    const datasets = [
        {
            label: label,
            data: values,
            borderColor: color,
            backgroundColor: color + "22",
            tension: 0.25,
            fill: false,
            borderWidth: 2.5
        },
        { label: "Hälytys (ylä/ala)", data: lineData(aHigh), borderColor: "#dc2626", borderDash: [6, 4], pointRadius: 0, borderWidth: 1.5 },
        { label: "Hälytys ala", data: lineData(aLow), borderColor: "#dc2626", borderDash: [6, 4], pointRadius: 0, borderWidth: 1.5 },
        { label: "Varoitus (ylä/ala)", data: lineData(wHigh), borderColor: "#d97706", borderDash: [3, 3], pointRadius: 0, borderWidth: 1.2 },
        { label: "Varoitus ala", data: lineData(wLow), borderColor: "#d97706", borderDash: [3, 3], pointRadius: 0, borderWidth: 1.2 }
    ];

    if (chartRef) {
        chartRef.data.labels = labels;
        chartRef.data.datasets = datasets;
        chartRef.update();
    } else {
        const ctx = document.getElementById(canvasId).getContext("2d");
        const newChart = new Chart(ctx, {
            type: "line",
            data: { labels, datasets },
            options: {
                responsive: true,
                interaction: { mode: "index", intersect: false },
                plugins: {
                    legend: {
                        labels: {
                            // Piilotetaan duplikaattiselitteet legendoista siisteyden vuoksi
                            filter: item => !item.text.includes("ala")
                        }
                    }
                }
            }
        });
        setChartRef(newChart);
    }
}

// --- 4. LÄHETÄ UUDET RAJA-ARVOT THINGSPEAKIIN ---
document.getElementById("limits-form").addEventListener("submit", async (e) => {
    e.preventDefault();
    const feedback = document.getElementById("save-feedback");
    const writeKey = document.getElementById("config-write-key").value.trim();

    const newLimits = {
        tempAlarmLow: parseFloat(document.getElementById("tempAlarmLow").value),
        tempWarnLow: parseFloat(document.getElementById("tempWarnLow").value),
        tempWarnHigh: parseFloat(document.getElementById("tempWarnHigh").value),
        tempAlarmHigh: parseFloat(document.getElementById("tempAlarmHigh").value),
        humAlarmLow: parseFloat(document.getElementById("humAlarmLow").value),
        humWarnLow: parseFloat(document.getElementById("humWarnLow").value),
        humWarnHigh: parseFloat(document.getElementById("humWarnHigh").value),
        humAlarmHigh: parseFloat(document.getElementById("humAlarmHigh").value)
    };

    // Tarkistetaan looginen järjestys ennen lähetystä
    if (!(newLimits.tempAlarmLow < newLimits.tempWarnLow && newLimits.tempWarnLow < newLimits.tempWarnHigh && newLimits.tempWarnHigh < newLimits.tempAlarmHigh) ||
        !(newLimits.humAlarmLow < newLimits.humWarnLow && newLimits.humWarnLow < newLimits.humWarnHigh && newLimits.humWarnHigh < newLimits.humAlarmHigh)) {
        feedback.textContent = "Virhe: Raja-arvojen on oltava suuruusjärjestyksessä (Hälytys matala < Varoitus matala < Varoitus korkea < Hälytys korkea).";
        feedback.style.color = "#dc2626";
        return;
    }

    // Tallennetaan Write Key paikallisesti omaan selaimeen
    localStorage.setItem("ts_config_write_key", writeKey);

    const params = new URLSearchParams({
        api_key: writeKey,
        field1: newLimits.tempAlarmLow,
        field2: newLimits.tempWarnLow,
        field3: newLimits.tempWarnHigh,
        field4: newLimits.tempAlarmHigh,
        field5: newLimits.humAlarmLow,
        field6: newLimits.humWarnLow,
        field7: newLimits.humWarnHigh,
        field8: newLimits.humAlarmHigh
    });

    feedback.textContent = "Tallennetaan ThingSpeakiin...";
    feedback.style.color = "#1f2937";

    try {
        const res = await fetch(`https://api.thingspeak.com/update?${params.toString()}`);
        const entryId = await res.text();

        if (entryId === "0") {
            feedback.textContent = "ThingSpeak hylkäsi päivityksen (odota 15 sekuntia ja yritä uudelleen, tai tarkista Write API Key).";
            feedback.style.color = "#d97706";
        } else {
            limits = newLimits;
            feedback.textContent = `Raja-arvot tallennettu! (ThingSpeak päivitys #${entryId})`;
            feedback.style.color = "#166534";
            fetchSensorData(); // Päivitetään kuvaajien viivat heti
        }
    } catch (err) {
        feedback.textContent = "Verkkovirhe tallennuksessa.";
        feedback.style.color = "#dc2626";
    }
});

// --- KÄYNNISTYS ---
async function init() {
    const savedKey = localStorage.getItem("ts_config_write_key");
    if (savedKey) document.getElementById("config-write-key").value = savedKey;

    await fetchLimits();
    await fetchSensorData();

    setInterval(async () => {
        await fetchLimits();
        await fetchSensorData();
    }, REFRESH_INTERVAL_MS);
}

init();
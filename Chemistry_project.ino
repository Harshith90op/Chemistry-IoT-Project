// IoT-Based Automatic Plant Watering Management System  (with Blynk)
// ESP32 serves the dashboard page and the /api endpoints it uses,
// and also syncs with Blynk Cloud for remote monitoring/control.
// Modes: MANUAL (pump buttons on dashboard) and AUTOMATIC (soil-moisture controlled).
//
// Wiring:
//   Soil sensor (capacitive) signal -> GPIO35  (VCC -> 3.3V, GND -> GND)
//   Water level sensor signal       -> GPIO34
//   Relay module IN                 -> GPIO18  (relay VCC -> VIN/5V, GND -> GND)
//   Water level sensor VCC -> GPIO25, GND -> GPIO27
//   Pump: battery(+) -> relay COM, relay NO -> pump(+), pump(-) -> battery(-)
//   (Put a flyback diode across the pump terminals.)
//
// Blynk datastreams (all Integer):
//   V0 = Soil moisture (0-100)   V1 = Water level (0-100)
//   V2 = Pump (0/1)              V3 = Auto mode (0/1)
//
// API:
//   GET  /api/status            -> JSON status
//   GET  /api/pump              -> JSON status (browser-friendly)
//   POST /api/pump  {"on":true} -> pump on/off (manual mode only, else 409)
//   POST /api/mode  {"auto":true} -> switch mode

// ---- Blynk settings (these 3 lines must come BEFORE the Blynk include) ----
#define BLYNK_TEMPLATE_ID   "TMPL3oWFvaU2V"
#define BLYNK_TEMPLATE_NAME "Plant Watering"
#define BLYNK_AUTH_TOKEN    "PASTE_DEVICE_TOKEN_HERE"
#define BLYNK_PRINT Serial

#include <WiFi.h>
#include <WebServer.h>
#include <BlynkSimpleEsp32.h>

const char* ssid     = "WIFI_NAME";
const char* password = "WIFI_PASSWORD";

#define SOIL_PIN       35
#define LEVEL_PIN      34
#define RELAY_PIN      18   // must match the wiring comment above
#define LEVEL_VCC_PIN  25
#define LEVEL_GND_PIN  27

// RELAY_MODE - try the next number if the pump does not obey the dashboard:
//   1 = active-LOW, OFF = pin released (high-Z)       <- best for 5V relay + 3.3V ESP32
//   2 = active-LOW, normal (LOW = ON, HIGH = OFF)
//   3 = active-HIGH (HIGH = ON, LOW = OFF)
#define RELAY_MODE 1

// Set to true ONLY for a hardware test: it clicks the relay ON/OFF
// every 3 seconds and prints what it is doing, so you can pick the right RELAY_MODE.
#define RELAY_TEST false

// ---------- Calibration (check raw values in Serial Monitor) ----------
int SOIL_DRY    = 3270;  // raw value with sensor in dry air
int SOIL_WET    = 1300;  // raw value with sensor in water
int LEVEL_EMPTY = 0;     // raw value with no water
int LEVEL_FULL  = 2500;  // raw value with tank full
int LEVEL_MIN   = 10;    // pump is blocked below this tank level (%)

// ---------- Automatic mode settings ----------
const int SOIL_ON_BELOW  = 30;            // start watering below this soil %
const int SOIL_OFF_ABOVE = 60;            // stop watering above this soil %
const unsigned long SOAK_MS    = 60000UL; // wait after a cycle so water can soak in
const unsigned long MAX_RUN_MS = 30000UL; // max continuous pump time (both modes)

int soilPct = 0, levelPct = 0;
int soilRaw = 0, levelRaw = 0;
bool pumpOn = false;
bool autoMode = false;            // starts in MANUAL after every reboot (safer)
unsigned long pumpStart = 0;
unsigned long lastStop = 0;
bool hasStopped = false;

WebServer server(80);

// ====================================================================
//  DASHBOARD PAGE  (sent in 3 parts: PAGE_A + BANNER_SRC + PAGE_B)
// ====================================================================
const char PAGE_A[] PROGMEM = R"=====(<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <meta name="theme-color" content="#10251d">
  <title>Smart Plant Watering</title>
  <style>
    :root {
      --bg: #f3f7f4; --card: #ffffff; --ink: #17251e; --muted: #718078;
      --green: #16834b; --green-soft: #e7f5ec; --blue: #2585c7; --blue-soft: #e8f4fc;
      --red: #d84b4b; --line: #e6ece8; --shadow: 0 10px 30px rgba(25, 55, 39, .07);
    }
    * { box-sizing: border-box; }
    body { margin: 0; background: var(--bg); color: var(--ink);
      font-family: Inter, ui-sans-serif, system-ui, -apple-system, Segoe UI, sans-serif; }
    .wrap { width: min(100% - 28px, 760px); margin: 0 auto; padding: 24px 0 38px; }
    header { background: linear-gradient(135deg, #123b2a, #1b7650); color: white;
      padding: 24px; border-radius: 24px; box-shadow: var(--shadow); }
    .topline { display:flex; align-items:center; justify-content:space-between; gap:12px; }
    .brand { display:flex; align-items:center; gap:12px; }
    .logo { width:46px; height:46px; border-radius:15px; display:grid; place-items:center;
      background:rgba(255,255,255,.16); font-size:25px; }
    h1 { font-size: clamp(21px, 5vw, 28px); margin:0; letter-spacing:-.5px; }
    .subtitle { color:rgba(255,255,255,.76); margin:7px 0 0; font-size:14px; }
    .connection { display:flex; align-items:center; gap:7px; white-space:nowrap;
      font-size:12px; padding:8px 11px; border-radius:99px; background:rgba(255,255,255,.14); }
    .dot { width:8px; height:8px; border-radius:50%; background:#ffca67; }
    .dot.online { background:#6ee7a2; }
    .section-title { margin:25px 2px 12px; font-size:16px; font-weight:700; }
    .grid { display:grid; grid-template-columns:repeat(2,minmax(0,1fr)); gap:14px; }
    .card { background:var(--card); border:1px solid var(--line); border-radius:20px;
      padding:18px; box-shadow:var(--shadow); min-width:0; }
    .card-head { display:flex; align-items:center; justify-content:space-between; gap:8px; }
    .label { color:var(--muted); font-size:13px; font-weight:600; }
    .symbol { width:36px; height:36px; display:grid; place-items:center; border-radius:12px; font-size:19px; }
    .water .symbol { background:var(--blue-soft); }
    .soil .symbol { background:var(--green-soft); }
    .reading { display:flex; align-items:baseline; gap:4px; margin:17px 0 12px; }
    .number { font-size:38px; font-weight:800; letter-spacing:-1.5px; }
    .unit { color:var(--muted); font-size:16px; font-weight:650; }
    .track { height:10px; border-radius:99px; background:#edf1ee; overflow:hidden; }
    .fill { height:100%; width:0%; border-radius:99px; transition:width .35s ease; }
    .water .fill { background:var(--blue); }
    .soil .fill { background:var(--green); }
    .hint { color:var(--muted); font-size:12px; margin:10px 0 0; }
    .pump-card { margin-top:14px; }
    .pump-status { display:flex; align-items:center; justify-content:space-between; gap:12px; }
    .status-pill { border-radius:99px; padding:7px 11px; font-size:12px; font-weight:750;
      background:#f0f2f1; color:#69756e; }
    .status-pill.on { background:var(--green-soft); color:var(--green); }
    .buttons { display:grid; grid-template-columns:1fr 1fr; gap:10px; margin-top:18px; }
    button { border:0; border-radius:14px; padding:14px 12px; font-size:14px; font-weight:750;
      cursor:pointer; transition:transform .08s ease, opacity .2s ease; }
    button:active { transform:scale(.98); }
    button:disabled { opacity:.45; cursor:not-allowed; }
    .on-btn { background:var(--green); color:white; }
    .off-btn { background:#fff0f0; color:var(--red); border:1px solid #f7dada; }

    /* Mode switch */
    .mode-card { margin-top:14px; }
    .seg { display:grid; grid-template-columns:1fr 1fr; gap:6px; margin-top:14px;
      background:#edf1ee; padding:5px; border-radius:16px; }
    .seg button { background:transparent; color:var(--muted); padding:12px 10px; border-radius:12px; }
    .seg button.active { background:var(--green); color:white; box-shadow:0 4px 12px rgba(22,131,75,.3); }
    .mode-note { margin:12px 0 0; font-size:12px; color:var(--muted); line-height:1.5; }

    .note { margin-top:15px; padding:13px 15px; border-radius:14px;
      background:#fff8e8; color:#76591c; font-size:12px; line-height:1.5; }
    footer { text-align:center; color:var(--muted); font-size:11px; margin-top:22px; }
    @media (max-width:480px) {
      .wrap { width:min(100% - 20px, 760px); padding-top:12px; }
      header { padding:19px; border-radius:20px; }
      .connection { font-size:0; padding:10px; }
      .connection .dot { width:9px; height:9px; }
      .card { padding:15px; border-radius:17px; }
      .number { font-size:33px; }
    }

    /* ---------- Greeting splash ---------- */
    .splash { position: fixed; inset: 0; z-index: 100; display: flex; flex-direction: column;
      align-items: center; justify-content: center; padding: 20px; text-align: center; color: #eaf6ee;
      background: radial-gradient(circle at 50% 30%, #1b7650 0%, #123b2a 55%, #10251d 100%);
      transition: opacity .4s ease, visibility .4s ease; }
    .splash.hide { opacity: 0; visibility: hidden; }
    .sprout { width: 64px; height: 64px; overflow: visible; }
    .sprout .stem { fill: none; stroke: #8be3ae; stroke-width: 4; stroke-linecap: round;
      stroke-dasharray: 60; stroke-dashoffset: 60; animation: grow .7s ease-out .1s forwards; }
    .sprout .leaf { fill: #6ee7a2; transform-box: fill-box; transform: scale(0); opacity: 0;
      animation: unfurl .5s cubic-bezier(.2,1.4,.4,1) forwards; }
    .sprout .leaf.l { transform-origin: 100% 100%; animation-delay: .6s; }
    .sprout .leaf.r { transform-origin: 0% 100%; animation-delay: .75s; }
    .sprout .soil { fill: #0b1d15; }
    .sprout .drop { fill: #7cc4f0; opacity: 0; animation: fall .6s ease-in forwards; }
    .sprout .drop.d2 { animation-delay: .25s; }
    .splash h2 { margin: 12px 0 16px; font-size: clamp(17px, 4.6vw, 23px); line-height: 1.25;
      letter-spacing: -.3px; max-width: 520px; opacity: 0; animation: rise .5s ease-out .5s forwards; }
    .team { list-style: none; margin: 0; padding: 12px 16px; width: min(100%, 340px);
      border-radius: 16px; background: rgba(255,255,255,.08); border: 1px solid rgba(255,255,255,.14);
      opacity: 0; animation: rise .5s ease-out .8s forwards; }
    .team li { display: flex; justify-content: space-between; gap: 14px;
      padding: 5px 0; font-size: 13px; text-align: left; }
    .team li span:last-child { color: rgba(234,246,238,.7); font-variant-numeric: tabular-nums; }
    .splash .banner { width: min(100%, 360px); margin-bottom: 14px; padding: 10px 14px;
      background: #fff; border-radius: 16px; box-shadow: 0 8px 24px rgba(0,0,0,.25);
      opacity: 0; animation: rise .5s ease-out 0s forwards; }
    .splash .banner img { display: block; width: 100%; height: auto; }
    @keyframes grow   { to { stroke-dashoffset: 0; } }
    @keyframes unfurl { to { transform: scale(1); opacity: 1; } }
    @keyframes rise   { from { opacity: 0; transform: translateY(10px); } to { opacity: 1; transform: none; } }
    @keyframes fall   { 0% { opacity: 0; transform: translateY(-14px); } 30% { opacity: 1; } 100% { opacity: 0; transform: translateY(8px); } }
    @media (prefers-reduced-motion: reduce) {
      .splash *, .splash { animation-duration: .01s !important; animation-delay: 0s !important; }
    }
    /* Fallback: hide the splash with CSS even if JavaScript does not run */
    .splash { animation: splashOut .4s ease 2.9s forwards; }
    @keyframes splashOut { to { opacity: 0; visibility: hidden; pointer-events: none; } }
  </style>
</head>
<body>

  <div class="splash" id="splash" role="dialog" aria-label="Welcome">
    <div class="banner"><img alt="Department of Chemistry - Think Beyond Atoms" src=")=====";

// ---- Paste your ORIGINAL base64 banner image here (the long string that came after
// ---- "data:image/jpeg;base64," in your old code). Keep the quotes and semicolon.
// ---- If left as is, the banner image is simply blank.
const char BANNER_SRC[] PROGMEM = "data:image/jpeg;base64,";

const char PAGE_B[] PROGMEM = R"=====(">
    </div>
    <svg class="sprout" viewBox="0 0 96 96" aria-hidden="true">
      <circle class="drop" cx="36" cy="10" r="3.5"/>
      <circle class="drop d2" cx="60" cy="6" r="3"/>
      <path class="stem" d="M48 82 C48 66 48 54 48 40"/>
      <path class="leaf l" d="M48 52 C30 52 20 42 18 30 C34 30 46 38 48 52 Z"/>
      <path class="leaf r" d="M48 42 C66 42 76 32 78 20 C62 20 50 28 48 42 Z"/>
      <ellipse class="soil" cx="48" cy="86" rx="26" ry="7"/>
    </svg>
    <h2>IoT-Based Automatic Plant Watering Management System</h2>
    <ul class="team" aria-label="Team members">
      <li><span>Gowri Shankari B</span><span>732226CI011</span></li>
      <li><span>Guhan S</span><span>732226CI012</span></li>
      <li><span>Harini P</span><span>732226CI013</span></li>
      <li><span>Harshith J</span><span>732226CI014</span></li>
      <li><span>Ibashini G</span><span>732226CI015</span></li>
    </ul>
  </div>

  <main class="wrap">
    <header>
      <div class="topline">
        <div class="brand">
          <div class="logo">🌱</div>
          <div>
            <h1>Smart Plant Watering</h1>
            <p class="subtitle">Plant care, made simple</p>
          </div>
        </div>
        <div class="connection" aria-live="polite">
          <span class="dot" id="connectionDot"></span>
          <span id="connectionText">Connecting</span>
        </div>
      </div>
    </header>

    <h2 class="section-title">Live Sensor Readings</h2>
    <section class="grid" aria-label="Sensor readings">
      <article class="card water">
        <div class="card-head"><span class="label">Water tank level</span><span class="symbol">💧</span></div>
        <div class="reading"><span class="number" id="waterValue">--</span><span class="unit">%</span></div>
        <div class="track"><div class="fill" id="waterBar"></div></div>
        <p class="hint" id="waterHint">Waiting for ESP32 data</p>
      </article>
      <article class="card soil">
        <div class="card-head"><span class="label">Soil moisture</span><span class="symbol">🌿</span></div>
        <div class="reading"><span class="number" id="soilValue">--</span><span class="unit">%</span></div>
        <div class="track"><div class="fill" id="soilBar"></div></div>
        <p class="hint" id="soilHint">Waiting for ESP32 data</p>
      </article>
    </section>

    <h2 class="section-title">Control Mode</h2>
    <section class="card mode-card">
      <div class="label">Choose how the pump is controlled</div>
      <div class="seg">
        <button id="modeManual" disabled>✋ Manual</button>
        <button id="modeAuto" disabled>🤖 Automatic</button>
      </div>
      <p class="mode-note" id="modeNote">Waiting for ESP32 data</p>
    </section>

    <h2 class="section-title">Water Pump Control</h2>
    <section class="card pump-card">
      <div class="pump-status">
        <div>
          <div class="label">Pump status</div>
          <div style="font-size:19px;font-weight:800;margin-top:5px" id="pumpText">Unknown</div>
        </div>
        <span class="status-pill" id="pumpPill">NOT CONNECTED</span>
      </div>
      <div class="buttons">
        <button class="on-btn" id="pumpOn" disabled>▶ &nbsp; Pump ON</button>
        <button class="off-btn" id="pumpOff" disabled>■ &nbsp; Pump OFF</button>
      </div>
    </section>

    <div class="note">
      <strong>Note:</strong> In Manual mode you switch the pump yourself. In Automatic mode the pump
      starts when the soil is dry and stops when it is moist. The pump is always blocked when the tank
      is nearly empty and stops by itself after a maximum run time.
    </div>
    <p class="hint" id="rawInfo" style="text-align:center">Raw values: --</p>
    <footer>ESP32 Wi-Fi Plant Watering Controller</footer>
  </main>

  <script>
    const $ = (id) => document.getElementById(id);
    let connected = false;
    let autoMode = false;

    function applyButtons() {
      $("modeManual").disabled = !connected;
      $("modeAuto").disabled = !connected;
      $("pumpOn").disabled = !connected || autoMode;
      $("pumpOff").disabled = !connected || autoMode;
    }

    function setConnection(isOnline) {
      connected = isOnline;
      $("connectionDot").classList.toggle("online", isOnline);
      $("connectionText").textContent = isOnline ? "ESP32 connected" : "ESP32 offline";
      if (!isOnline) {
        $("pumpText").textContent = "Not connected";
        $("pumpPill").textContent = "OFFLINE";
        $("pumpPill").classList.remove("on");
      }
      applyButtons();
    }

    function setReading(value, valueId, barId, hintId, kind) {
      if (!Number.isFinite(Number(value))) return;
      const percent = Math.max(0, Math.min(100, Number(value)));
      $(valueId).textContent = Math.round(percent);
      $(barId).style.width = percent + "%";
      if (kind === "water") {
        $(hintId).textContent = percent <= 15 ? "Water tank is low" : "Tank level";
      } else {
        $(hintId).textContent = percent < 30 ? "Soil is dry" : percent < 65 ? "Moisture is moderate" : "Soil is moist";
      }
    }

    function setMode(isAuto) {
      autoMode = isAuto;
      $("modeAuto").classList.toggle("active", isAuto);
      $("modeManual").classList.toggle("active", !isAuto);
      $("modeNote").textContent = isAuto
        ? "Automatic: the ESP32 turns the pump on when soil is dry and off when it is moist. Manual buttons are locked."
        : "Manual: use the Pump ON / OFF buttons below.";
      applyButtons();
    }

    function updateDashboard(data) {
      setReading(data.waterLevel, "waterValue", "waterBar", "waterHint", "water");
      setReading(data.soilMoisture, "soilValue", "soilBar", "soilHint", "soil");
      if (typeof data.autoMode === "boolean") setMode(data.autoMode);
      $("rawInfo").textContent = "Raw values: soil " + data.soilRaw + ", level " + data.levelRaw;
      if (typeof data.pumpOn === "boolean") {
        $("pumpText").textContent = data.pumpOn ? "Running" : "Stopped";
        $("pumpPill").textContent = (data.pumpOn ? "ON" : "OFF") + (autoMode ? " · AUTO" : " · MANUAL")
          + (data.tankLow && !data.pumpOn ? " · TANK LOW" : "");
        $("pumpPill").classList.toggle("on", data.pumpOn);
      }
    }

    async function refreshStatus() {
      try {
        const response = await fetch("/api/status", { cache: "no-store" });
        if (!response.ok) throw new Error("Status request failed");
        updateDashboard(await response.json());
        setConnection(true);
      } catch (error) {
        setConnection(false);
      }
    }

    async function post(url, payload) {
      if (!connected) return;
      $("modeManual").disabled = $("modeAuto").disabled = true;
      $("pumpOn").disabled = $("pumpOff").disabled = true;
      try {
        const response = await fetch(url, {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify(payload)
        });
        if (!response.ok && response.status !== 409) throw new Error("Command failed");
        await refreshStatus();
      } catch (error) {
        setConnection(false);
      } finally {
        applyButtons();
      }
    }

    $("pumpOn").addEventListener("click", () => post("/api/pump", { on: true }));
    $("pumpOff").addEventListener("click", () => post("/api/pump", { on: false }));
    $("modeManual").addEventListener("click", () => post("/api/mode", { auto: false }));
    $("modeAuto").addEventListener("click", () => post("/api/mode", { auto: true }));

    // Greeting splash: visible for 2.5 seconds, then fades out (tap to skip)
    (function () {
      const splash = document.getElementById("splash");
      let done = false;
      function closeSplash() {
        if (done) return;
        done = true;
        splash.classList.add("hide");
        setTimeout(() => splash.remove(), 450);
      }
      setTimeout(closeSplash, 2500);
      splash.addEventListener("click", closeSplash);
    })();

    setMode(false);
    refreshStatus();
    setInterval(refreshStatus, 2000);
  </script>
</body>
</html>
)=====";

// ====================================================================
//  PUMP + SENSORS
// ====================================================================
// Drives the relay safely. A 3.3V ESP32 pin driving HIGH on a 5V-powered active-LOW
// relay board often does NOT switch it off (relay stays ON). So for active-LOW boards
// we switch OFF by releasing the pin (INPUT / high-impedance) and ON by pulling it LOW.
void relayWrite(bool on) {
#if RELAY_MODE == 1
  if (on) { pinMode(RELAY_PIN, OUTPUT); digitalWrite(RELAY_PIN, LOW); }
  else    { pinMode(RELAY_PIN, INPUT); }
#elif RELAY_MODE == 2
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, on ? LOW : HIGH);
#else
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, on ? HIGH : LOW);
#endif
}

void setPump(bool on) {
  if (on && levelPct < LEVEL_MIN) on = false;   // safety: never run dry
  if (on && !pumpOn) pumpStart = millis();      // start of a new run
  if (!on && pumpOn) { lastStop = millis(); hasStopped = true; }
  pumpOn = on;
  relayWrite(on);
}

int readAvg(int pin) {
  long sum = 0;
  for (int i = 0; i < 10; i++) { sum += analogRead(pin); delay(2); }
  return sum / 10;
}

void readSensors() {
  soilRaw = readAvg(SOIL_PIN);

  // Power the level sensor only while reading (prevents electrode corrosion)
  digitalWrite(LEVEL_VCC_PIN, HIGH);
  delay(20);
  levelRaw = readAvg(LEVEL_PIN);
  digitalWrite(LEVEL_VCC_PIN, LOW);

  soilPct  = constrain(map(soilRaw,  SOIL_DRY,    SOIL_WET,   0, 100), 0, 100);
  levelPct = constrain(map(levelRaw, LEVEL_EMPTY, LEVEL_FULL, 0, 100), 0, 100);
  Serial.printf("Soil raw=%d (%d%%)  Level raw=%d (%d%%)  Pump=%s  Mode=%s\n",
                soilRaw, soilPct, levelRaw, levelPct,
                pumpOn ? "ON" : "OFF", autoMode ? "AUTO" : "MANUAL");
}

void controlLogic() {
  // Safety rules (both modes)
  if (pumpOn && levelPct < LEVEL_MIN)              { setPump(false); Serial.println("Stopped: tank low");     return; }
  if (pumpOn && millis() - pumpStart > MAX_RUN_MS) { setPump(false); Serial.println("Stopped: max run time"); return; }

  if (!autoMode) return;

  if (pumpOn) {
    if (soilPct >= SOIL_OFF_ABOVE) setPump(false);                // soil is moist enough
  } else {
    bool soaked = !hasStopped || (millis() - lastStop > SOAK_MS); // wait between cycles
    if (soilPct < SOIL_ON_BELOW && levelPct >= LEVEL_MIN && soaked) setPump(true);
  }
}

// ====================================================================
//  BLYNK  (V0 soil, V1 water level, V2 pump, V3 auto mode)
// ====================================================================
const char* BLYNK_SERVER = "blr1.blynk.cloud";
const unsigned long BLYNK_SEND_MS = 10000UL;   // how often soil/level are sent
unsigned long lastBlynkSend = 0, lastBlynkTry = 0;
int lastSentPump = -1, lastSentAuto = -1;

// Pump button from Blynk (works in MANUAL mode only, same rule as the webpage)
BLYNK_WRITE(V2) {
  if (autoMode) { Blynk.virtualWrite(V2, pumpOn ? 1 : 0); return; }
  setPump(param.asInt() == 1);
  Blynk.virtualWrite(V2, pumpOn ? 1 : 0);   // shows OFF again if tank was low
}

// Auto/Manual switch from Blynk
BLYNK_WRITE(V3) {
  autoMode = (param.asInt() == 1);
  setPump(false);                            // same as the /api/mode handler
  Serial.println(autoMode ? "Blynk mode: AUTOMATIC" : "Blynk mode: MANUAL");
}

// On every (re)connect, tell Blynk the real state (the ESP32 boots in MANUAL)
BLYNK_CONNECTED() {
  lastSentPump = -1; lastSentAuto = -1;
}

void blynkLoop() {
  if (Blynk.connected()) {
    Blynk.run();
    if (millis() - lastBlynkSend > BLYNK_SEND_MS) {
      lastBlynkSend = millis();
      Blynk.virtualWrite(V0, soilPct);
      Blynk.virtualWrite(V1, levelPct);
    }
    // pump and mode are sent only when they change (also catches changes made on the local webpage)
    if (lastSentPump != (int)pumpOn)   { lastSentPump = pumpOn;   Blynk.virtualWrite(V2, pumpOn ? 1 : 0); }
    if (lastSentAuto != (int)autoMode) { lastSentAuto = autoMode; Blynk.virtualWrite(V3, autoMode ? 1 : 0); }
  } else if (WiFi.status() == WL_CONNECTED && millis() - lastBlynkTry > 15000UL) {
    lastBlynkTry = millis();
    Serial.println("Connecting to Blynk...");
    Blynk.connect(3000);                     // short timeout so the webpage stays responsive
  }
}

// ====================================================================
//  WEB HANDLERS
// ====================================================================
// Reads a boolean field such as "on" from a small JSON body like {"on":true}.
// Returns defaultValue if the field is missing.
bool jsonBool(const String& body, const char* key, bool defaultValue) {
  int k = body.indexOf(String("\"") + key + "\"");
  if (k < 0) return defaultValue;
  int c = body.indexOf(':', k);
  if (c < 0) return defaultValue;
  String rest = body.substring(c + 1);
  rest.trim();
  if (rest.startsWith("true"))  return true;
  if (rest.startsWith("false")) return false;
  return defaultValue;
}

void sendPart(const char* data, size_t len) {
  while (len > 0) {
    size_t n = len > 1024 ? 1024 : len;
    server.sendContent_P(data, n);
    data += n; len -= n;
    delay(1);
  }
}

void handleRoot() {
  Serial.println("GET /");
  size_t lenA = sizeof(PAGE_A) - 1;
  size_t lenS = strlen_P(BANNER_SRC);
  size_t lenB = sizeof(PAGE_B) - 1;
  server.sendHeader("Connection", "close");
  server.setContentLength(lenA + lenS + lenB);
  server.send(200, "text/html", "");
  sendPart(PAGE_A, lenA);
  sendPart(BANNER_SRC, lenS);
  sendPart(PAGE_B, lenB);
}

String statusJson() {
  return "{\"waterLevel\":" + String(levelPct) +
         ",\"soilMoisture\":" + String(soilPct) +
         ",\"pumpOn\":" + (pumpOn ? "true" : "false") +
         ",\"autoMode\":" + (autoMode ? "true" : "false") +
         ",\"tankLow\":" + (levelPct < LEVEL_MIN ? "true" : "false") +
         ",\"soilRaw\":" + String(soilRaw) +
         ",\"levelRaw\":" + String(levelRaw) + "}";
}

void sendStatus(int code = 200) {
  server.sendHeader("Connection", "close");
  server.sendHeader("Cache-Control", "no-store");
  server.send(code, "application/json", statusJson());
}

void handleStatus() {
  sendStatus();
}

void handlePump() {
  Serial.println("POST /api/pump");
  if (autoMode) {                       // manual control is locked in automatic mode
    server.sendHeader("Connection", "close");
    server.send(409, "application/json", "{\"error\":\"auto mode\"}");
    return;
  }
  bool wantOn = jsonBool(server.arg("plain"), "on", false);   // missing/invalid -> OFF (safe)
  setPump(wantOn);
  sendStatus();
}

void handleMode() {
  Serial.println("POST /api/mode");
  autoMode = jsonBool(server.arg("plain"), "auto", false);    // missing/invalid -> MANUAL (safe)
  setPump(false);                       // always start a mode from a stopped pump
  Serial.println(autoMode ? "Mode: AUTOMATIC" : "Mode: MANUAL");
  sendStatus();
}

void handleNotFound() {
  Serial.print("404: ");
  Serial.println(server.uri());
  server.send(404, "text/plain", "not found");
}

// ====================================================================
//  SETUP / LOOP
// ====================================================================
void setup() {
  Serial.begin(115200);

  relayWrite(false);                    // pump OFF at boot

#if RELAY_TEST
  // Relay test: watch the relay LED / listen for the click. Note which phase the pump is ON.
  while (true) {
    relayWrite(true);  Serial.println("TEST: relay command = ON");  delay(3000);
    relayWrite(false); Serial.println("TEST: relay command = OFF"); delay(3000);
  }
#endif

  pinMode(LEVEL_VCC_PIN, OUTPUT);
  digitalWrite(LEVEL_VCC_PIN, LOW);     // only powered while reading
  pinMode(LEVEL_GND_PIN, OUTPUT);
  digitalWrite(LEVEL_GND_PIN, LOW);

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                 // no Wi-Fi power-save: fewer missed requests / "offline" flicker
  WiFi.setAutoReconnect(true);
  WiFi.begin(ssid, password);
  Serial.print("Connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Open this in your browser: http://");
  Serial.println(WiFi.localIP());

  readSensors();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/pump", HTTP_GET, handleStatus);     // browser-friendly: shows status
  server.on("/api/pump", HTTP_POST, handlePump);
  server.on("/api/mode", HTTP_GET, handleStatus);     // browser-friendly: shows status
  server.on("/api/mode", HTTP_POST, handleMode);
  server.onNotFound(handleNotFound);
  server.begin();

  Blynk.config(BLYNK_AUTH_TOKEN, BLYNK_SERVER, 80);   // connects in the background (see blynkLoop)
}

unsigned long lastRead = 0;
unsigned long lastWifiCheck = 0;

void loop() {
  server.handleClient();
  blynkLoop();

  if (millis() - lastRead > 1000) {
    lastRead = millis();
    readSensors();
    controlLogic();
  }

  // Reconnect if the hotspot dropped
  if (millis() - lastWifiCheck > 10000) {
    lastWifiCheck = millis();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("Wi-Fi lost, reconnecting...");
      WiFi.disconnect();
      WiFi.reconnect();
    }
  }
}
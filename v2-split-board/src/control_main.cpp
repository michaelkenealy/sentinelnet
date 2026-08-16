/*
 * CatHunter Turret — Control Board (ESP32-C3 Super Mini)
 * Direct servo PWM, relay for pump, web UI + UDP from YOLO.
 *
 * Wiring:
 *   GPIO 7  → Pan servo signal
 *   GPIO 5  → Tilt servo signal
 *   GPIO 6  → Relay IN (pump)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <ESPmDNS.h>
#include <ESP32Servo.h>
// LED on GPIO 8 — blue only, active LOW on this board

// ── Pins ────────────────────────────────────────────────────────
#define PAN_PIN   7
#define TILT_PIN  5
#define PUMP_PIN  6
#define LED_PIN   8

// ── UART from camera board ─────────────────────────────────────
#define UART_RX_PIN  20   // Camera TX → C3 RX
#define UART_TX_PIN  21   // C3 TX → Camera RX (optional)

// ── Servo Limits ────────────────────────────────────────────────
#define PAN_MIN    20
#define PAN_MAX    160
#define PAN_CENTER 90
#define TILT_MIN   15
#define TILT_MAX   90
#define TILT_CENTER 65

// ── Pump Safety ─────────────────────────────────────────────────
#define PUMP_MAX_ON_MS  5000

// ── Presets ─────────────────────────────────────────────────────
#define GUARD_LEFT_PAN   150
#define GUARD_RIGHT_PAN  30
#define GUARD_CENTER_PAN 90
#define TILT_HIGH        15
#define TILT_LOW         90

// ── Sweep ───────────────────────────────────────────────────────
#define SWEEP_PAUSE_MS  2000
int sweepStepMs = 40;  // Adjustable via web UI

// ── Network ─────────────────────────────────────────────────────
#define MDNS_NAME       "cathunterturret"
#define UDP_LISTEN_PORT 4210

// ── Globals ─────────────────────────────────────────────────────
Servo panServo;
Servo tiltServo;
WebServer httpServer(80);
void ledOn()  { digitalWrite(LED_PIN, LOW); }
void ledOff() { digitalWrite(LED_PIN, HIGH); }
WiFiUDP udp;

int panAngle  = PAN_CENTER;
int tiltAngle = TILT_CENTER;

bool pumpActive = false;
unsigned long pumpOnTime = 0;

enum TurretMode { MODE_IDLE_SWEEP, MODE_TRACKING, MODE_MANUAL, MODE_FIRING, MODE_SWEEP_FIRE };
TurretMode mode = MODE_MANUAL;
unsigned long lastDetectionTime = 0;
#define TRACKING_TIMEOUT_MS 3000

int sweepAngle = PAN_CENTER;
int sweepDir   = 1;
unsigned long lastSweepStep = 0;

// ── Servo Helpers ───────────────────────────────────────────────

// Current actual positions (in microseconds for smooth interpolation)
float panUs  = 0;
float tiltUs = 0;
float panTarget  = 0;
float tiltTarget = 0;
#define SERVO_SPEED 5.0f  // us per ms — adjust for faster/slower movement

int degreesToUs(int deg) {
    return map(deg, 0, 180, 544, 2400);
}

void aimTurret(int pan, int tilt) {
    panAngle  = constrain(pan, PAN_MIN, PAN_MAX);
    tiltAngle = constrain(tilt, TILT_MIN, TILT_MAX);
    panTarget  = degreesToUs(panAngle);
    tiltTarget = degreesToUs(tiltAngle);
}

void updateServos() {
    // Smoothly move towards target
    if (panUs != panTarget) {
        float diff = panTarget - panUs;
        if (abs(diff) < SERVO_SPEED) panUs = panTarget;
        else panUs += (diff > 0 ? SERVO_SPEED : -SERVO_SPEED);
        panServo.writeMicroseconds((int)panUs);
    }
    if (tiltUs != tiltTarget) {
        float diff = tiltTarget - tiltUs;
        if (abs(diff) < SERVO_SPEED) tiltUs = tiltTarget;
        else tiltUs += (diff > 0 ? SERVO_SPEED : -SERVO_SPEED);
        tiltServo.writeMicroseconds((int)tiltUs);
    }
}

// ── Pump Control ────────────────────────────────────────────────

void pumpOn() {
    if (!pumpActive) {
        digitalWrite(PUMP_PIN, HIGH);
        pumpActive = true;
        pumpOnTime = millis();
    }
}

void pumpOff() {
    digitalWrite(PUMP_PIN, LOW);
    pumpActive = false;
}

void checkPumpTimeout() {
    if (pumpActive && (millis() - pumpOnTime > PUMP_MAX_ON_MS)) {
        pumpOff();
    }
}

// ── HTTP Handlers ───────────────────────────────────────────────

static void handleStatus() {
    const char *modeStr[] = {"SWEEP", "TRACKING", "MANUAL", "FIRING", "SWEEP+FIRE"};
    char json[256];
    snprintf(json, sizeof(json),
        "{\"pan\":%d,\"tilt\":%d,\"pump\":%s,\"mode\":\"%s\"}",
        panAngle, tiltAngle,
        pumpActive ? "true" : "false",
        modeStr[mode]);
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "application/json", json);
}

static void handleAim() {
    if (httpServer.hasArg("pan") && httpServer.hasArg("tilt")) {
        aimTurret(httpServer.arg("pan").toInt(), httpServer.arg("tilt").toInt());
        mode = MODE_MANUAL;
    }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "OK");
}

static void handleFire() {
    pumpOn();
    mode = MODE_FIRING;
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "FIRING");
}

static void handleStop() {
    pumpOff();
    mode = MODE_MANUAL;
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "STOPPED");
}

static void handleSweep() {
    mode = MODE_IDLE_SWEEP;
    sweepAngle = panAngle;
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "SWEEPING");
}

static void handlePreset() {
    if (httpServer.hasArg("name")) {
        String name = httpServer.arg("name");
        if (name == "left")   aimTurret(GUARD_LEFT_PAN, TILT_CENTER);
        else if (name == "right")  aimTurret(GUARD_RIGHT_PAN, TILT_CENTER);
        else if (name == "center") aimTurret(GUARD_CENTER_PAN, TILT_CENTER);
        mode = MODE_MANUAL;
    }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "OK");
}

static void handleTilt() {
    if (httpServer.hasArg("pos")) {
        String pos = httpServer.arg("pos");
        if (pos == "high") aimTurret(panAngle, TILT_HIGH);
        else if (pos == "low") aimTurret(panAngle, TILT_LOW);
        mode = MODE_MANUAL;
    }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "OK");
}

static void handleSweepSpeed() {
    if (httpServer.hasArg("ms")) {
        int ms = httpServer.arg("ms").toInt();
        if (ms >= 10 && ms <= 200) sweepStepMs = ms;
    }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", String(sweepStepMs));
}

static void handleSweepFire() {
    mode = MODE_SWEEP_FIRE;
    sweepAngle = panAngle;
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "SWEEP+FIRE");
}

static void handleRoot() {
    String html = R"rawhtml(
<html><head><title>CatHunter Turret</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>
*{box-sizing:border-box;margin:0;padding:0;-webkit-tap-highlight-color:transparent;-webkit-touch-callout:none;user-select:none}
body{background:#111;color:#0f0;font-family:monospace;text-align:center;padding:15px}
h1{font-size:22px;margin-bottom:10px}
#status{font-size:13px;margin:8px 0;color:#aaa}
img{border:1px solid #333;max-width:100%;display:block;margin:8px auto}
.pad{display:grid;grid-template-columns:70px 70px 70px;gap:6px;justify-content:center;margin:15px 0}
.pad button{background:#222;color:#0f0;border:1px solid #0f0;padding:16px 0;
            font-size:20px;cursor:pointer;border-radius:4px;touch-action:manipulation;outline:none}
.pad button:active{background:#0f0;color:#000}
.pad .blank{visibility:hidden}
.actions{display:flex;gap:8px;justify-content:center;margin:12px 0;flex-wrap:wrap}
.actions button{padding:14px 28px;font-family:monospace;font-size:16px;
                cursor:pointer;border-radius:4px;border:2px solid;touch-action:manipulation;outline:none}
.fire{background:#300;color:#f00;border-color:#f00}
.fire:active{background:#f00;color:#fff}
.stop{background:#330;color:#ff0;border-color:#ff0}
.stop:active{background:#ff0;color:#000}
.sweep{background:#222;color:#0f0;border-color:#0f0}
.center{background:#222;color:#0af;border-color:#0af}
.info{font-size:11px;color:#555;margin-top:15px}
</style></head><body>

<h1>CATHUNTER TURRET</h1>
<div id="status">connecting...</div>

<div class="pad">
 <div class="blank"></div>
 <button onclick="move(0,-3)">&#9650;</button>
 <div class="blank"></div>
 <button onclick="move(-10,0)">&#9664;</button>
 <button class="center" onclick="center()" style="font-size:12px">CTR</button>
 <button onclick="move(10,0)">&#9654;</button>
 <div class="blank"></div>
 <button onclick="move(0,3)">&#9660;</button>
 <div class="blank"></div>
</div>

<div class="actions">
 <button class="fire" onclick="fire()">FIRE</button>
 <button class="stop" onclick="stop()">STOP</button>
 <button class="sweep" onclick="sweep()">SWEEP</button>
 <button style="background:#330;color:#f80;border:2px solid #f80" onclick="sweepFire()">SWEEP+FIRE</button>
</div>

<div class="actions">
 <button class="sweep" onclick="preset('left')">LEFT</button>
 <button class="center" onclick="preset('center')">CTR</button>
 <button class="sweep" onclick="preset('right')">RIGHT</button>
 <button class="center" onclick="tiltPos('high')">HIGH</button>
 <button class="center" onclick="tiltPos('low')">LOW</button>
</div>

<div class="actions" style="font-size:11px">
 <button onclick="spd(20)" style="padding:10px">FAST</button>
 <button onclick="spd(40)" style="padding:10px">MED</button>
 <button onclick="spd(60)" style="padding:10px">SLOW</button>
 <button onclick="spd(80)" style="padding:10px">V.SLOW</button>
</div>

<div class="info">Pan: 20-160 | Tilt: 15-90</div>

<script>
let pan=90,tilt=65;

function send(p,t){
  pan=Math.max(20,Math.min(160,p));
  tilt=Math.max(15,Math.min(90,t));
  fetch('/aim?pan='+pan+'&tilt='+tilt).catch(()=>{});
}
function move(dp,dt){send(pan+dp,tilt+dt)}
function center(){send(90,65)}
function fire(){fetch('/fire').catch(()=>{})}
function stop(){fetch('/stop').catch(()=>{})}
function sweep(){fetch('/sweep').catch(()=>{})}
function sweepFire(){fetch('/sweep-fire').catch(()=>{})}
function preset(n){fetch('/preset?name='+n).catch(()=>{})}
function tiltPos(p){fetch('/tilt?pos='+p).catch(()=>{})}
function spd(ms){fetch('/sweep-speed?ms='+ms).catch(()=>{})}

setInterval(()=>{
  fetch('/status').then(r=>r.json()).then(d=>{
    pan=d.pan; tilt=d.tilt;
    document.getElementById('status').textContent=
      d.mode+' | Pan:'+d.pan+' Tilt:'+d.tilt+(d.pump?' | FIRING':'');
    document.getElementById('status').style.color=d.pump?'#f00':'#aaa';
  }).catch(()=>{
    document.getElementById('status').textContent='disconnected';
  });
},500);
</script></body></html>
)rawhtml";
    httpServer.send(200, "text/html", html);
}

// ── Command Processor (shared by UDP and UART) ─────────────────
// Accepts: CAT:x,y,w,h,conf | AIM:pan,tilt | FIRE | STOP | SWEEP | NOCAT

void processCommand(const String &msg) {
    if (msg.startsWith("CAT:")) {
        int c1 = msg.indexOf(',', 4);
        int c2 = msg.indexOf(',', c1 + 1);
        int c3 = msg.indexOf(',', c2 + 1);
        int c4 = msg.indexOf(',', c3 + 1);

        if (c1 > 0 && c2 > 0 && c3 > 0 && c4 > 0) {
            int x = msg.substring(4, c1).toInt();
            int y = msg.substring(c1 + 1, c2).toInt();
            int w = msg.substring(c2 + 1, c3).toInt();
            int h = msg.substring(c3 + 1, c4).toInt();
            int conf = msg.substring(c4 + 1).toInt();

            float centerX = (x + w / 2.0f) / 640.0f;
            float centerY = (y + h / 2.0f) / 480.0f;

            int targetPan  = map(centerX * 100, 0, 100, PAN_MAX, PAN_MIN);
            int targetTilt = map(centerY * 100, 0, 100, TILT_MIN, TILT_MAX);

            aimTurret(targetPan, targetTilt);
            mode = MODE_TRACKING;
            lastDetectionTime = millis();

            float boxArea = (w * h) / (640.0f * 480.0f);
            if (conf >= 70 && boxArea > 0.05f) {
                pumpOn();
                mode = MODE_FIRING;
            }
        }
    } else if (msg.startsWith("AIM:")) {
        int comma = msg.indexOf(',', 4);
        if (comma > 0) {
            int pan = msg.substring(4, comma).toInt();
            int tilt = msg.substring(comma + 1).toInt();
            aimTurret(pan, tilt);
            mode = MODE_MANUAL;
        }
    } else if (msg == "FIRE") {
        pumpOn();
        mode = MODE_FIRING;
    } else if (msg == "STOP") {
        pumpOff();
        mode = MODE_MANUAL;
    } else if (msg == "SWEEP") {
        mode = MODE_IDLE_SWEEP;
        sweepAngle = panAngle;
    }
}

// ── UDP: YOLO Detection Receiver ────────────────────────────────

void checkUDP() {
    int packetSize = udp.parsePacket();
    if (packetSize <= 0) return;

    char buf[128];
    int len = udp.read(buf, sizeof(buf) - 1);
    if (len <= 0) return;
    buf[len] = '\0';

    String msg = String(buf);
    msg.trim();
    processCommand(msg);
}

// ── UART: Commands from camera board (bridged from laptop UDP) ──

char uartBuf[128];
int uartBufIdx = 0;

void checkUART() {
    while (Serial1.available()) {
        char c = Serial1.read();
        if (c == '\n' || c == '\r') {
            if (uartBufIdx > 0) {
                uartBuf[uartBufIdx] = '\0';
                String msg = String(uartBuf);
                msg.trim();
                processCommand(msg);
                uartBufIdx = 0;
            }
        } else if (uartBufIdx < (int)sizeof(uartBuf) - 1) {
            uartBuf[uartBufIdx++] = c;
        }
    }
}

// ── Idle Sweep ──────────────────────────────────────────────────

void updateSweep() {
    if (mode != MODE_IDLE_SWEEP && mode != MODE_SWEEP_FIRE) return;
    if (millis() - lastSweepStep < (unsigned long)sweepStepMs) return;
    lastSweepStep = millis();

    sweepAngle += sweepDir;
    if (sweepAngle >= PAN_MAX) {
        sweepAngle = PAN_MAX;
        sweepDir = -1;
        lastSweepStep += SWEEP_PAUSE_MS;
    } else if (sweepAngle <= PAN_MIN) {
        sweepAngle = PAN_MIN;
        sweepDir = 1;
        lastSweepStep += SWEEP_PAUSE_MS;
    }

    panAngle = sweepAngle;
    panTarget = degreesToUs(sweepAngle);
}

// ── WiFi AP ─────────────────────────────────────────────────────
// Exact original working setup — do not modify

static void setupWiFi() {
    WiFi.mode(WIFI_AP);
    delay(100);
    WiFi.softAPConfig(
        IPAddress(192, 168, 4, 1),
        IPAddress(192, 168, 4, 1),
        IPAddress(255, 255, 255, 0)
    );
    WiFi.softAP("CatHunter", "12345678", 1, false, 4);
    delay(500);
}

// ── Setup ───────────────────────────────────────────────────────

void setup() {
    Serial.begin(115200);
    delay(1000);

    // WiFi AP FIRST — before any peripherals
    pinMode(PUMP_PIN, OUTPUT);
    digitalWrite(PUMP_PIN, LOW);
    pinMode(LED_PIN, OUTPUT);
    ledOff();
    setupWiFi();

    // UART from camera board
    Serial1.begin(115200, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);

    // Now init peripherals after WiFi is stable
    ledOn();  // Solid = AP running

    panServo.attach(PAN_PIN);
    tiltServo.attach(TILT_PIN);
    panUs = panTarget = degreesToUs(PAN_CENTER);
    tiltUs = tiltTarget = degreesToUs(TILT_CENTER);
    panServo.writeMicroseconds((int)panUs);
    tiltServo.writeMicroseconds((int)tiltUs);
    panAngle = PAN_CENTER;
    tiltAngle = TILT_CENTER;

    httpServer.on("/", handleRoot);
    httpServer.on("/status", handleStatus);
    httpServer.on("/aim", handleAim);
    httpServer.on("/fire", handleFire);
    httpServer.on("/stop", handleStop);
    httpServer.on("/sweep", handleSweep);
    httpServer.on("/sweep-fire", handleSweepFire);
    httpServer.on("/preset", handlePreset);
    httpServer.on("/tilt", handleTilt);
    httpServer.on("/sweep-speed", handleSweepSpeed);
    httpServer.onNotFound([]() {
        httpServer.sendHeader("Location", "/", true);
        httpServer.send(302, "text/plain", "");
    });
    httpServer.begin();

    udp.begin(UDP_LISTEN_PORT);

    if (MDNS.begin(MDNS_NAME)) {
        MDNS.addService("http", "tcp", 80);
    }

    Serial.println("Ready — manual mode");
}

// ── Loop ────────────────────────────────────────────────────────

void loop() {
    httpServer.handleClient();
    checkUDP();
    checkUART();
    checkPumpTimeout();

    if (mode == MODE_TRACKING && (millis() - lastDetectionTime > TRACKING_TIMEOUT_MS)) {
        mode = MODE_IDLE_SWEEP;
        sweepAngle = panAngle;
    }

    if (mode == MODE_FIRING && !pumpActive) {
        mode = MODE_IDLE_SWEEP;
        sweepAngle = panAngle;
    }

    updateSweep();
    updateServos();
    delay(1);
}

/*
 * CatHunter Turret — Stationary Water Sentry
 * XIAO ESP32-S3 Sense (single board: camera + servos + pump)
 *
 * Features:
 *   - FPV MJPEG stream at http://cathunter-turret.local:81/
 *   - Status + radar page at http://cathunter-turret.local/
 *   - Pan/tilt servos aimed via:
 *       1. Laptop YOLO (sends cat position via UDP)
 *       2. Web page manual controls
 *       3. Telegram commands
 *   - Water pump fires on cat detection or manual trigger
 *   - Telegram alerts with photo on cat detection
 *   - Auto-sweep scan mode when idle
 *
 * Wiring (XIAO ESP32-S3 Sense):
 *   D0 (GPIO 1)  → Pan servo signal
 *   D1 (GPIO 2)  → Tilt servo signal
 *   D2 (GPIO 3)  → Relay IN (pump)
 *   5V           → Relay VCC + servo power + pump via relay
 *   GND          → Common ground
 *
 * Power:
 *   USB-C (5V 2A) for dev/testing
 *   Or: 7-12V battery → buck to 5V → XIAO 5V pin
 *   Pump: 7-12V through relay (same battery, switched by relay)
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <WiFiClientSecure.h>
#include <ESPmDNS.h>
#include <ESP32Servo.h>
#include "esp_camera.h"
#include "esp_wifi.h"

// ── Pin Definitions ──────────────────────────────────────────────────────────
#define PAN_PIN       1     // D0 = GPIO 1
#define TILT_PIN      2     // D1 = GPIO 2
#define PUMP_PIN      3     // D2 = GPIO 3

// ── Servo Limits (calibrate after assembly) ──────────────────────────────────
#define PAN_CENTER    90
#define PAN_MIN       10
#define PAN_MAX       170
#define TILT_CENTER   90
#define TILT_MIN      45
#define TILT_MAX      135

// ── Pump Safety ──────────────────────────────────────────────────────────────
#define PUMP_MAX_ON_MS  5000   // Auto-shutoff after 5 seconds
#define PUMP_BURST_MS   3000   // Burst duration on cat detection

// ── Sweep Settings ───────────────────────────────────────────────────────────
#define SWEEP_STEP_MS   40     // ms per degree during idle sweep
#define SWEEP_PAUSE_MS  2000   // pause at each end of sweep

// ── Network ──────────────────────────────────────────────────────────────────
#define MDNS_NAME       "cathunter-turret"
#define UDP_LISTEN_PORT 4210

// ── Telegram (injected from build_flags) ─────────────────────────────────────
// TG_TOKEN and TG_CHAT_ID not included yet — add to platformio.ini when ready

// ── XIAO ESP32-S3 Sense camera pins ─────────────────────────────────────────
#define PWDN_GPIO_NUM   -1
#define RESET_GPIO_NUM  -1
#define XCLK_GPIO_NUM   10
#define SIOD_GPIO_NUM   40
#define SIOC_GPIO_NUM   39
#define Y9_GPIO_NUM     48
#define Y8_GPIO_NUM     11
#define Y7_GPIO_NUM     12
#define Y6_GPIO_NUM     14
#define Y5_GPIO_NUM     16
#define Y4_GPIO_NUM     18
#define Y3_GPIO_NUM     17
#define Y2_GPIO_NUM     15
#define VSYNC_GPIO_NUM  38
#define HREF_GPIO_NUM   47
#define PCLK_GPIO_NUM   13

// ── Globals ──────────────────────────────────────────────────────────────────
Servo panServo;
Servo tiltServo;
WebServer httpServer(80);
WiFiUDP udp;

int panAngle = PAN_CENTER;
int tiltAngle = TILT_CENTER;

bool pumpActive = false;
unsigned long pumpOnTime = 0;

bool cameraOK = false;

// ── Turret State ─────────────────────────────────────────────────────────────
enum TurretMode {
    MODE_IDLE_SWEEP,    // Scanning back and forth
    MODE_TRACKING,      // Following a YOLO detection
    MODE_MANUAL,        // Web page / Telegram control
    MODE_FIRING         // Pump active, holding aim
};

TurretMode mode = MODE_IDLE_SWEEP;
unsigned long lastDetectionTime = 0;
#define TRACKING_TIMEOUT_MS  3000  // Return to sweep if no detection for 3s

// Sweep state
int sweepAngle = PAN_CENTER;
int sweepDir = 1;
unsigned long lastSweepStep = 0;

// ── Camera Init ──────────────────────────────────────────────────────────────

static bool initCamera() {
    camera_config_t config = {};
    config.ledc_channel = LEDC_CHANNEL_2;  // Avoid conflict with servo LEDC
    config.ledc_timer   = LEDC_TIMER_2;
    config.pin_d0       = Y2_GPIO_NUM;
    config.pin_d1       = Y3_GPIO_NUM;
    config.pin_d2       = Y4_GPIO_NUM;
    config.pin_d3       = Y5_GPIO_NUM;
    config.pin_d4       = Y6_GPIO_NUM;
    config.pin_d5       = Y7_GPIO_NUM;
    config.pin_d6       = Y8_GPIO_NUM;
    config.pin_d7       = Y9_GPIO_NUM;
    config.pin_xclk     = XCLK_GPIO_NUM;
    config.pin_pclk     = PCLK_GPIO_NUM;
    config.pin_vsync    = VSYNC_GPIO_NUM;
    config.pin_href     = HREF_GPIO_NUM;
    config.pin_sccb_sda = SIOD_GPIO_NUM;
    config.pin_sccb_scl = SIOC_GPIO_NUM;
    config.pin_pwdn     = PWDN_GPIO_NUM;
    config.pin_reset    = RESET_GPIO_NUM;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_JPEG;
    config.grab_mode    = CAMERA_GRAB_LATEST;

    if (psramFound()) {
        config.frame_size   = FRAMESIZE_VGA;
        config.jpeg_quality = 10;
        config.fb_count     = 2;
        config.fb_location  = CAMERA_FB_IN_PSRAM;
    } else {
        config.frame_size   = FRAMESIZE_QVGA;
        config.jpeg_quality = 15;
        config.fb_count     = 1;
        config.fb_location  = CAMERA_FB_IN_DRAM;
    }

    if (esp_camera_init(&config) != ESP_OK) return false;

    sensor_t *s = esp_camera_sensor_get();
    s->set_whitebal(s, 1);
    s->set_awb_gain(s, 1);
    s->set_wb_mode(s, 0);
    s->set_exposure_ctrl(s, 1);
    s->set_aec2(s, 1);
    s->set_gain_ctrl(s, 1);
    s->set_raw_gma(s, 1);
    s->set_lenc(s, 1);
    s->set_dcw(s, 1);
    return true;
}

// ── Pump Control ─────────────────────────────────────────────────────────────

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

// ── Servo Helpers ────────────────────────────────────────────────────────────

void aimTurret(int pan, int tilt) {
    panAngle = constrain(pan, PAN_MIN, PAN_MAX);
    tiltAngle = constrain(tilt, TILT_MIN, TILT_MAX);
    panServo.write(panAngle);
    tiltServo.write(tiltAngle);
}

// ── MJPEG Stream (runs on core 0) ───────────────────────────────────────────

static WiFiServer streamServerRaw(81);

static void streamTask(void *param) {
    streamServerRaw.begin();
    while (true) {
        WiFiClient client = streamServerRaw.available();
        if (!client) { delay(10); continue; }

        while (client.connected() && client.available()) client.read();

        client.println("HTTP/1.1 200 OK");
        client.println("Content-Type: multipart/x-mixed-replace; boundary=frame");
        client.println("Access-Control-Allow-Origin: *");
        client.println();

        while (client.connected()) {
            camera_fb_t *fb = esp_camera_fb_get();
            if (!fb) break;

            client.printf("--frame\r\n"
                           "Content-Type: image/jpeg\r\n"
                           "Content-Length: %u\r\n\r\n", fb->len);
            client.write(fb->buf, fb->len);
            client.println();
            esp_camera_fb_return(fb);
            delay(50);
        }
        client.stop();
    }
}

// ── HTTP: Snapshot ───────────────────────────────────────────────────────────

static void handleCapture() {
    if (!cameraOK) { httpServer.send(500, "text/plain", "No camera"); return; }
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { httpServer.send(500, "text/plain", "Capture failed"); return; }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send_P(200, "image/jpeg", (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
}

// ── HTTP: Turret Status JSON ─────────────────────────────────────────────────

static void handleStatus() {
    const char *modeStr[] = {"SWEEP", "TRACKING", "MANUAL", "FIRING"};
    char json[256];
    snprintf(json, sizeof(json),
        "{\"pan\":%d,\"tilt\":%d,\"pump\":%s,\"mode\":\"%s\",\"camera\":%s}",
        panAngle, tiltAngle,
        pumpActive ? "true" : "false",
        modeStr[mode],
        cameraOK ? "true" : "false");
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "application/json", json);
}

// ── HTTP: Manual Aim ─────────────────────────────────────────────────────────

static void handleAim() {
    if (httpServer.hasArg("pan") && httpServer.hasArg("tilt")) {
        int p = httpServer.arg("pan").toInt();
        int t = httpServer.arg("tilt").toInt();
        aimTurret(p, t);
        mode = MODE_MANUAL;
    }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "OK");
}

// ── HTTP: Fire ───────────────────────────────────────────────────────────────

static void handleFire() {
    pumpOn();
    mode = MODE_FIRING;
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "FIRING");
}

// ── HTTP: Stop ───────────────────────────────────────────────────────────────

static void handleStop() {
    pumpOff();
    mode = MODE_IDLE_SWEEP;
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "text/plain", "STOPPED");
}

// ── HTTP: Control Page ───────────────────────────────────────────────────────

static void handleRoot() {
    String html = R"rawhtml(
<html><head><title>CatHunter Turret</title>
<meta name="viewport" content="width=device-width,initial-scale=1">
<style>
body{background:#111;color:#0f0;font-family:monospace;margin:10px;text-align:center}
h1{margin:0 0 5px;font-size:20px}
img{border:1px solid #333;max-width:100%;display:block;margin:5px auto}
.controls{display:flex;flex-wrap:wrap;gap:5px;justify-content:center;margin:10px 0}
button{background:#222;color:#0f0;border:1px solid #0f0;padding:12px 18px;
       font-family:monospace;font-size:14px;cursor:pointer;min-width:60px}
button:active{background:#0f0;color:#000}
button.fire{color:#f00;border-color:#f00;font-size:18px;padding:15px 30px}
button.fire:active{background:#f00;color:#fff}
button.stop{color:#ff0;border-color:#ff0}
#status{font-size:12px;margin:5px}
.slider-row{display:flex;align-items:center;gap:10px;margin:5px 0;justify-content:center}
input[type=range]{width:200px;accent-color:#0f0}
</style></head><body>
<h1>CatHunter Turret</h1>
<img id="stream" src="http://cathunter-turret.local:81/">
<div id="status">connecting...</div>

<div class="slider-row">
<span>Pan</span>
<input type="range" id="pan" min="10" max="170" value="90">
<span id="panVal">90</span>
</div>
<div class="slider-row">
<span>Tilt</span>
<input type="range" id="tilt" min="45" max="135" value="90">
<span id="tiltVal">90</span>
</div>

<div class="controls">
<button onclick="aim(-10,0)">&larr;</button>
<button onclick="aim(0,-5)">&uarr;</button>
<button onclick="center()">Center</button>
<button onclick="aim(0,5)">&darr;</button>
<button onclick="aim(10,0)">&rarr;</button>
</div>
<div class="controls">
<button class="fire" onclick="fire()">FIRE</button>
<button class="stop" onclick="stop()">STOP</button>
<button onclick="sweep()">Sweep</button>
</div>

<script>
let pan=90,tilt=90;
const panSlider=document.getElementById('pan');
const tiltSlider=document.getElementById('tilt');

function send(p,t){
  pan=Math.max(10,Math.min(170,p));
  tilt=Math.max(45,Math.min(135,t));
  panSlider.value=pan; tiltSlider.value=tilt;
  document.getElementById('panVal').textContent=pan;
  document.getElementById('tiltVal').textContent=tilt;
  fetch('/aim?pan='+pan+'&tilt='+tilt).catch(()=>{});
}
function aim(dp,dt){send(pan+dp,tilt+dt)}
function center(){send(90,90)}
function fire(){fetch('/fire').catch(()=>{})}
function stop(){fetch('/stop').catch(()=>{})}
function sweep(){fetch('/stop').catch(()=>{})}

panSlider.oninput=()=>send(+panSlider.value,tilt);
tiltSlider.oninput=()=>send(pan,+tiltSlider.value);

setInterval(()=>{
  fetch('/status').then(r=>r.json()).then(d=>{
    document.getElementById('status').textContent=
      'Mode: '+d.mode+' | Pan: '+d.pan+' Tilt: '+d.tilt+
      ' | Pump: '+(d.pump?'FIRING':'off')+' | Cam: '+(d.camera?'OK':'FAIL');
  }).catch(()=>{});
},500);
</script></body></html>
)rawhtml";
    httpServer.send(200, "text/html", html);
}

// ── UDP: YOLO Detection Receiver ─────────────────────────────────────────────
// Laptop sends: "CAT:x,y,w,h,conf\n"
// x,y,w,h are pixel coordinates in the 640x480 frame

void checkUDP() {
    int packetSize = udp.parsePacket();
    if (packetSize <= 0) return;

    char buf[128];
    int len = udp.read(buf, sizeof(buf) - 1);
    if (len <= 0) return;
    buf[len] = '\0';

    String msg = String(buf);
    msg.trim();

    if (msg.startsWith("CAT:")) {
        // CAT:x,y,w,h,conf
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

            // Cat center in frame (640x480)
            float centerX = (x + w / 2.0f) / 640.0f;  // 0.0 to 1.0
            float centerY = (y + h / 2.0f) / 480.0f;

            // Map to servo angles (flip X: left in frame = right on servo)
            int targetPan = map(centerX * 100, 0, 100, PAN_MAX, PAN_MIN);
            int targetTilt = map(centerY * 100, 0, 100, TILT_MIN, TILT_MAX);

            aimTurret(targetPan, targetTilt);
            mode = MODE_TRACKING;
            lastDetectionTime = millis();

            // Auto-fire if confidence > 70% and box is big enough (close cat)
            float boxArea = (w * h) / (640.0f * 480.0f);
            if (conf >= 70 && boxArea > 0.05f) {
                pumpOn();
                mode = MODE_FIRING;
            }
        }
    } else if (msg.startsWith("NOCAT")) {
        // No action — tracking timeout handles return to sweep
    }
}

// ── Idle Sweep ───────────────────────────────────────────────────────────────

void updateSweep() {
    if (mode != MODE_IDLE_SWEEP) return;
    if (millis() - lastSweepStep < SWEEP_STEP_MS) return;
    lastSweepStep = millis();

    sweepAngle += sweepDir;
    if (sweepAngle >= PAN_MAX) {
        sweepAngle = PAN_MAX;
        sweepDir = -1;
        lastSweepStep += SWEEP_PAUSE_MS;  // Pause at end
    } else if (sweepAngle <= PAN_MIN) {
        sweepAngle = PAN_MIN;
        sweepDir = 1;
        lastSweepStep += SWEEP_PAUSE_MS;
    }

    panServo.write(sweepAngle);
    panAngle = sweepAngle;
}

// ── WiFi Connect ─────────────────────────────────────────────────────────────

// WIFI_SSID_EXT is optional — set it in secrets.ini if you have a second
// AP/extender network to fall back to. Defaults to WIFI_SSID (no-op retry).
#ifndef WIFI_SSID_EXT
#define WIFI_SSID_EXT WIFI_SSID
#endif

static bool connectWiFi() {
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    for (int i = 0; i < 20 && WiFi.status() != WL_CONNECTED; i++) delay(500);

    if (WiFi.status() != WL_CONNECTED) {
        WiFi.disconnect();
        delay(100);
        WiFi.begin(WIFI_SSID_EXT, WIFI_PASS);
        for (int i = 0; i < 20 && WiFi.status() != WL_CONNECTED; i++) delay(500);
    }

    return WiFi.status() == WL_CONNECTED;
}

// ── Setup ────────────────────────────────────────────────────────────────────

void setup() {
    Serial.begin(115200);
    delay(2000);
    Serial.println("\n--- CatHunter Turret v1.0 ---");

    // Pump relay
    pinMode(PUMP_PIN, OUTPUT);
    digitalWrite(PUMP_PIN, LOW);

    // Servos
    panServo.attach(PAN_PIN);
    tiltServo.attach(TILT_PIN);
    aimTurret(PAN_CENTER, TILT_CENTER);
    Serial.println("Servos centered");

    // Camera
    cameraOK = initCamera();
    if (cameraOK) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) esp_camera_fb_return(fb);
        delay(300);
        Serial.println("Camera OK");
    } else {
        Serial.println("Camera failed — web controls still active");
    }

    // WiFi
    if (connectWiFi()) {
        Serial.printf("WiFi OK — IP: %s\n", WiFi.localIP().toString().c_str());

        // Disable WiFi power saving — kills micro-stutters in the stream
        WiFi.setSleep(false);
        esp_wifi_set_ps(WIFI_PS_NONE);

        // HTTP server
        httpServer.on("/", handleRoot);
        httpServer.on("/capture", handleCapture);
        httpServer.on("/status", handleStatus);
        httpServer.on("/aim", handleAim);
        httpServer.on("/fire", handleFire);
        httpServer.on("/stop", handleStop);
        httpServer.begin();

        // MJPEG stream on core 0
        if (cameraOK) {
            xTaskCreatePinnedToCore(streamTask, "stream", 8192, NULL, 1, NULL, 0);
        }

        // UDP for YOLO detections
        udp.begin(UDP_LISTEN_PORT);

        // mDNS
        if (MDNS.begin(MDNS_NAME)) {
            MDNS.addService("http", "tcp", 80);
            MDNS.addService("http", "tcp", 81);
        }

        Serial.println("Turret:  http://cathunter-turret.local");
        Serial.println("Stream:  http://cathunter-turret.local:81/");
        Serial.printf("UDP:     port %d\n", UDP_LISTEN_PORT);
    } else {
        Serial.println("WiFi FAILED");
    }

    Serial.println("Ready — sweep mode");
}

// ── Loop ─────────────────────────────────────────────────────────────────────

void loop() {
    httpServer.handleClient();
    checkUDP();
    checkPumpTimeout();

    // Return to sweep if tracking times out
    if (mode == MODE_TRACKING && (millis() - lastDetectionTime > TRACKING_TIMEOUT_MS)) {
        mode = MODE_IDLE_SWEEP;
        sweepAngle = panAngle;  // Continue from current position
    }

    // Return to sweep after firing burst ends
    if (mode == MODE_FIRING && !pumpActive) {
        mode = MODE_IDLE_SWEEP;
        sweepAngle = panAngle;
    }

    updateSweep();
    delay(1);
}

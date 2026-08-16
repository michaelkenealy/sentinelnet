/*
 * CatHunter Turret — Camera Board (XIAO ESP32-S3 Sense)
 * MJPEG stream + UDP→UART bridge for laptop YOLO detections.
 *
 * Receives UDP from laptop (CAT:, AIM:, FIRE, STOP, SWEEP)
 * and forwards over UART to the ESP32-C3 control board.
 *
 * UART wiring:
 *   XIAO D6 (GPIO 43 TX) → C3 GPIO 20 (RX)
 *   XIAO D7 (GPIO 44 RX) ← C3 GPIO 21 (TX)  [optional, for status back]
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <ESPmDNS.h>
#include "esp_camera.h"
#include "esp_wifi.h"
#include <WiFiClientSecure.h>
#include "esp_task_wdt.h"

// ── UART to ESP32-C3 ────────────────────────────────────────────
#define UART_TX_PIN  43   // XIAO D6
#define UART_RX_PIN  44   // XIAO D7

// ── UDP listener for laptop YOLO detections ─────────────────────
#define UDP_LISTEN_PORT  4210

// ── XIAO ESP32-S3 Sense camera pins ─────────────────────────────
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

#define MDNS_NAME "cathunter-cam"

// ── LED diagnostic ──────────────────────────────────────────────
#define LED_PIN 21  // XIAO ESP32-S3 built-in LED

void blinkLED(int count) {
    for (int i = 0; i < count; i++) {
        digitalWrite(LED_PIN, LOW);   // Active LOW
        delay(200);
        digitalWrite(LED_PIN, HIGH);
        delay(200);
    }
    delay(500);
}

WebServer httpServer(80);
WiFiUDP udp;
static WiFiServer streamServer(81);
bool cameraOK = false;

// ── Camera Init ─────────────────────────────────────────────────

static bool initCamera() {
    camera_config_t config = {};
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer   = LEDC_TIMER_0;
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

// ── MJPEG Stream (core 0) ───────────────────────────────────────

static void streamTask(void *param) {
    streamServer.begin();
    while (true) {
        WiFiClient client = streamServer.available();
        if (!client) { delay(10); continue; }

        while (client.connected() && client.available()) client.read();

        // Reapply the important sensor settings and flush stale frames on every
        // new connection. Keep this conservative: raw sensor reset or manual
        // exposure pulses can leave the sensor output looking solid green.
        {
            sensor_t *s = esp_camera_sensor_get();
            if (s) {
                s->set_pixformat(s, PIXFORMAT_JPEG);
                s->set_framesize(s, psramFound() ? FRAMESIZE_VGA : FRAMESIZE_QVGA);
                s->set_quality(s, psramFound() ? 10 : 15);
                s->set_colorbar(s, 0);
                s->set_whitebal(s, 1);
                s->set_awb_gain(s, 1);
                s->set_wb_mode(s, 0);
                s->set_exposure_ctrl(s, 1);
                s->set_aec2(s, 1);
                s->set_gain_ctrl(s, 1);
                s->set_agc_gain(s, 0);
                s->set_aec_value(s, 300);
                s->set_raw_gma(s, 1);
                s->set_lenc(s, 1);
                s->set_dcw(s, 1);
            }
            for (int i = 0; i < 20; i++) {
                camera_fb_t *fb = esp_camera_fb_get();
                if (fb) esp_camera_fb_return(fb);
                delay(60);
            }
        }

        client.println("HTTP/1.1 200 OK");
        client.println("Content-Type: multipart/x-mixed-replace; boundary=frame");
        client.println("Access-Control-Allow-Origin: *");
        client.println();

        while (client.connected()) {
            camera_fb_t *fb = esp_camera_fb_get();
            if (!fb) { delay(100); continue; }

            client.printf("--frame\r\n"
                           "Content-Type: image/jpeg\r\n"
                           "Content-Length: %u\r\n\r\n", fb->len);
            client.write(fb->buf, fb->len);
            client.println();
            esp_camera_fb_return(fb);
            delay(80);
        }
        client.stop();
    }
}

// ── HTTP: Snapshot ──────────────────────────────────────────────

static void handleCapture() {
    if (!cameraOK) { httpServer.send(500, "text/plain", "No camera"); return; }
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { httpServer.send(500, "text/plain", "Capture failed"); return; }
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send_P(200, "image/jpeg", (const char *)fb->buf, fb->len);
    esp_camera_fb_return(fb);
}

static void handleStatus() {
    char json[64];
    snprintf(json, sizeof(json), "{\"camera\":%s}", cameraOK ? "true" : "false");
    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "application/json", json);
}

static void handleCameraDiag() {
    if (!cameraOK) { httpServer.send(500, "application/json", "{\"camera\":false}"); return; }

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) { httpServer.send(500, "application/json", "{\"camera\":true,\"capture\":false}"); return; }

    char json[160];
    snprintf(json, sizeof(json),
             "{\"camera\":true,\"capture\":true,\"len\":%u,\"width\":%u,\"height\":%u,\"format\":%u}",
             fb->len, fb->width, fb->height, fb->format);
    esp_camera_fb_return(fb);

    httpServer.sendHeader("Access-Control-Allow-Origin", "*");
    httpServer.send(200, "application/json", json);
}

static void handleCameraTune() {
    if (!cameraOK) { httpServer.send(500, "text/plain", "No camera"); return; }

    sensor_t *s = esp_camera_sensor_get();
    String mode = httpServer.hasArg("mode") ? httpServer.arg("mode") : "bright";

    if (mode == "colorbar") {
        s->set_colorbar(s, 1);
        httpServer.send(200, "text/plain", "colorbar on");
        return;
    }

    s->set_colorbar(s, 0);
    if (mode == "default") {
        s->set_brightness(s, 0);
        s->set_contrast(s, 0);
        s->set_saturation(s, 0);
        s->set_exposure_ctrl(s, 1);
        s->set_gain_ctrl(s, 1);
        s->set_aec2(s, 1);
        s->set_agc_gain(s, 0);
        s->set_aec_value(s, 300);
        httpServer.send(200, "text/plain", "default");
        return;
    }

    s->set_brightness(s, 2);
    s->set_contrast(s, 1);
    s->set_saturation(s, 0);
    s->set_exposure_ctrl(s, 1);
    s->set_gain_ctrl(s, 1);
    s->set_aec2(s, 1);
    s->set_gainceiling(s, GAINCEILING_32X);
    s->set_agc_gain(s, 30);
    s->set_aec_value(s, 1200);
    httpServer.send(200, "text/plain", "bright");
}

// ── UDP → UART bridge ──────────────────────────────────────────
// Laptop sends commands via UDP; we forward them to C3 over UART.

static void checkUDP() {
    int packetSize = udp.parsePacket();
    if (packetSize <= 0) return;

    char buf[128];
    int len = udp.read(buf, sizeof(buf) - 1);
    if (len <= 0) return;
    buf[len] = '\0';

    // Forward to C3 over UART
    Serial1.print(buf);
    Serial.printf("UDP→UART: %s", buf);
}

// ── Telegram notify ─────────────────────────────────────────────

static bool sendTelegram(const char *msg) {
    WiFiClientSecure client;
    client.setInsecure();
    if (!client.connect("api.telegram.org", 443)) {
        Serial.println("Telegram text: connect failed");
        return false;
    }

    String body = "{\"chat_id\":\"" + String(TG_CHAT_ID) + "\",\"text\":\"" + String(msg) + "\"}";

    client.println("POST /bot" + String(TG_TOKEN) + "/sendMessage HTTP/1.1");
    client.println("Host: api.telegram.org");
    client.println("Content-Type: application/json");
    client.print("Content-Length: ");
    client.println(body.length());
    client.println("Connection: close");
    client.println();
    client.print(body);

    bool ok = false;
    unsigned long t = millis();
    while (client.connected() && millis() - t < 8000) {
        String line = client.readStringUntil('\n');
        if (line.startsWith("HTTP/1.1 200")) ok = true;
        if (line == "\r") break;
    }
    client.stop();
    Serial.printf("Telegram text: %s\n", ok ? "sent" : "failed");
    return ok;
}

static bool sendTelegramPhoto(const char *caption) {
    if (!cameraOK) return false;
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) {
        Serial.println("Telegram photo: capture failed");
        return false;
    }

    WiFiClientSecure client;
    client.setInsecure();
    if (!client.connect("api.telegram.org", 443)) {
        esp_camera_fb_return(fb);
        Serial.println("Telegram photo: connect failed");
        return false;
    }

    String boundary = "----ESP32Boundary";
    String partHead =
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n" +
        String(TG_CHAT_ID) + "\r\n"
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"caption\"\r\n\r\n" +
        String(caption) + "\r\n"
        "--" + boundary + "\r\n"
        "Content-Disposition: form-data; name=\"photo\"; filename=\"cam.jpg\"\r\n"
        "Content-Type: image/jpeg\r\n\r\n";
    String partTail = "\r\n--" + boundary + "--\r\n";

    int contentLen = partHead.length() + fb->len + partTail.length();

    client.println("POST /bot" + String(TG_TOKEN) + "/sendPhoto HTTP/1.1");
    client.println("Host: api.telegram.org");
    client.print("Content-Type: multipart/form-data; boundary=");
    client.println(boundary);
    client.print("Content-Length: ");
    client.println(contentLen);
    client.println("Connection: close");
    client.println();
    client.print(partHead);
    client.write(fb->buf, fb->len);
    client.print(partTail);

    esp_camera_fb_return(fb);

    bool ok = false;
    unsigned long t = millis();
    while (client.connected() && millis() - t < 8000) {
        String line = client.readStringUntil('\n');
        if (line.startsWith("HTTP/1.1 200")) ok = true;
        if (line == "\r") break;
        delay(10);
    }
    client.stop();
    Serial.printf("Telegram photo: %s\n", ok ? "sent" : "failed");
    return ok;
}

// ── WiFi ────────────────────────────────────────────────────────

static String connectedSSID;

// WIFI_SSID_EXT is optional — set it in secrets.ini if you have a second
// AP/extender network to fall back to. Defaults to WIFI_SSID (no-op retry).
#ifndef WIFI_SSID_EXT
#define WIFI_SSID_EXT WIFI_SSID
#endif

static bool connectWiFi() {
    // Scan for strongest signal between the two networks
    Serial.println("Scanning WiFi...");
    int n = WiFi.scanNetworks();
    int bestRSSI_main = -999;
    int bestRSSI_ext  = -999;

    for (int i = 0; i < n; i++) {
        String ssid = WiFi.SSID(i);
        int rssi = WiFi.RSSI(i);
        Serial.printf("  %s: %d dBm\n", ssid.c_str(), rssi);
        if (ssid == WIFI_SSID && rssi > bestRSSI_main) bestRSSI_main = rssi;
        if (ssid == WIFI_SSID_EXT && rssi > bestRSSI_ext) bestRSSI_ext = rssi;
    }
    WiFi.scanDelete();

    // Pick the stronger signal
    const char *chosen = (bestRSSI_ext >= bestRSSI_main && bestRSSI_ext > -999)
                         ? WIFI_SSID_EXT : WIFI_SSID;
    Serial.printf("Chose: %s (%d dBm vs %d dBm)\n",
                  chosen, chosen == WIFI_SSID ? bestRSSI_main : bestRSSI_ext,
                  chosen == WIFI_SSID ? bestRSSI_ext : bestRSSI_main);

    WiFi.begin(chosen, WIFI_PASS);
    for (int i = 0; i < 20 && WiFi.status() != WL_CONNECTED; i++) delay(500);

    if (WiFi.status() == WL_CONNECTED) {
        connectedSSID = chosen;
        return true;
    }

    // Fallback: try the other one
    const char *fallback = (strcmp(chosen, WIFI_SSID) == 0) ? WIFI_SSID_EXT : WIFI_SSID;
    WiFi.disconnect();
    delay(100);
    WiFi.begin(fallback, WIFI_PASS);
    for (int i = 0; i < 20 && WiFi.status() != WL_CONNECTED; i++) delay(500);

    if (WiFi.status() == WL_CONNECTED) {
        connectedSSID = fallback;
        return true;
    }

    return false;
}

// ── Setup ───────────────────────────────────────────────────────

void setup() {
    Serial.begin(115200);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, HIGH);  // OFF
    delay(2000);
    Serial.println("\n--- CatHunter Turret Camera v2.0 ---");

    blinkLED(1);  // 1 blink = boot started
    Serial.println("Stage 1: Boot");

    // UART to C3 control board
    Serial1.begin(115200, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);

    Serial.println("Stage 2: Camera init...");
    cameraOK = initCamera();
    if (cameraOK) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) esp_camera_fb_return(fb);
        delay(300);
        Serial.println("Camera OK");
        blinkLED(2);  // 2 blinks = camera OK
    } else {
        Serial.println("Camera FAILED");
        blinkLED(10);  // Rapid blink = camera failed
    }

    Serial.println("Stage 3: WiFi...");
    if (connectWiFi()) {
        Serial.printf("WiFi OK — IP: %s\n", WiFi.localIP().toString().c_str());
        blinkLED(3);  // 3 blinks = WiFi connected

        // Tell Telegram which network and IP we got, then optionally attach a photo.
        char tgMsg[160];
        snprintf(tgMsg, sizeof(tgMsg), "CatHunter Camera online\nWiFi: %s\nIP: %s\nStream: http://%s:81/\nCamera: %s",
                 connectedSSID.c_str(),
                 WiFi.localIP().toString().c_str(),
                 WiFi.localIP().toString().c_str(),
                 cameraOK ? "OK" : "FAILED");
        bool tgTextOk = sendTelegram(tgMsg);
        bool tgPhotoOk = cameraOK ? sendTelegramPhoto("CatHunter camera boot photo") : false;
        if (!tgTextOk && !tgPhotoOk) {
            Serial.println("Telegram boot notify failed");
        }

        // Disable WiFi power saving for smooth streaming
        WiFi.setSleep(false);
        esp_wifi_set_ps(WIFI_PS_NONE);

        httpServer.on("/capture", handleCapture);
        httpServer.on("/status", handleStatus);
        httpServer.on("/camera-diag", handleCameraDiag);
        httpServer.on("/camera-tune", handleCameraTune);
        httpServer.begin();

        if (cameraOK) {
            xTaskCreatePinnedToCore(streamTask, "stream", 8192, NULL, 1, NULL, 0);
        }

        // UDP listener for laptop YOLO detections + commands
        udp.begin(UDP_LISTEN_PORT);

        if (MDNS.begin(MDNS_NAME)) {
            MDNS.addService("http", "tcp", 80);
            MDNS.addService("http", "tcp", 81);
        }

        Serial.printf("Stream: http://%s.local:81/\n", MDNS_NAME);
        Serial.printf("Snap:   http://%s.local/capture\n", MDNS_NAME);
        Serial.printf("UDP:    port %d → UART bridge\n", UDP_LISTEN_PORT);
    } else {
        Serial.println("WiFi FAILED");
        blinkLED(5);  // 5 blinks = WiFi failed
    }

    // Solid LED = setup complete
    digitalWrite(LED_PIN, LOW);
    esp_task_wdt_init(20, true);
    esp_task_wdt_add(NULL);
    Serial.println("Setup complete");
}

void loop() {
    esp_task_wdt_reset();
    httpServer.handleClient();
    checkUDP();

    // Auto-reconnect WiFi if dropped
    static unsigned long lastWifiCheck = 0;
    if (millis() - lastWifiCheck > 10000) {
        lastWifiCheck = millis();
        if (WiFi.status() != WL_CONNECTED) {
            Serial.println("WiFi lost — reconnecting...");
            WiFi.reconnect();
        }
    }

    delay(1);
}

/*
 * Camera hardware test — XIAO ESP32-S3 Sense
 * Creates WiFi AP "CamTest" / "12345678"
 * MJPEG stream at http://192.168.4.1:81/
 * Serial: 115200 — prints Camera OK or FAILED
 */

#include <Arduino.h>
#include <WiFi.h>
#include "esp_camera.h"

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

#define LED_PIN 21

static WiFiServer streamServer(81);

static bool initCamera() {
    camera_config_t config = {};
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer   = LEDC_TIMER_0;
    config.pin_d0 = Y2_GPIO_NUM; config.pin_d1 = Y3_GPIO_NUM;
    config.pin_d2 = Y4_GPIO_NUM; config.pin_d3 = Y5_GPIO_NUM;
    config.pin_d4 = Y6_GPIO_NUM; config.pin_d5 = Y7_GPIO_NUM;
    config.pin_d6 = Y8_GPIO_NUM; config.pin_d7 = Y9_GPIO_NUM;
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
        config.jpeg_quality = 12;
        config.fb_count     = 2;
        config.fb_location  = CAMERA_FB_IN_PSRAM;
    } else {
        config.frame_size   = FRAMESIZE_QVGA;
        config.jpeg_quality = 15;
        config.fb_count     = 1;
        config.fb_location  = CAMERA_FB_IN_DRAM;
    }

    return esp_camera_init(&config) == ESP_OK;
}

static void streamTask(void *param) {
    streamServer.begin();
    while (true) {
        WiFiClient client = streamServer.available();
        if (!client) { delay(10); continue; }
        while (client.connected() && client.available()) client.read();
        client.println("HTTP/1.1 200 OK");
        client.println("Content-Type: multipart/x-mixed-replace; boundary=frame");
        client.println("Access-Control-Allow-Origin: *");
        client.println();
        while (client.connected()) {
            camera_fb_t *fb = esp_camera_fb_get();
            if (!fb) break;
            client.printf("--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n", fb->len);
            client.write(fb->buf, fb->len);
            client.println();
            esp_camera_fb_return(fb);
            delay(33);
        }
        client.stop();
    }
}

void setup() {
    Serial.begin(115200);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, HIGH);
    delay(2000);
    Serial.println("--- Camera Test ---");

    bool ok = initCamera();
    Serial.printf("Camera: %s\n", ok ? "OK" : "FAILED");

    // Blink result: 3 slow = OK, 10 fast = FAILED
    if (ok) {
        for (int i = 0; i < 3; i++) {
            digitalWrite(LED_PIN, LOW); delay(400);
            digitalWrite(LED_PIN, HIGH); delay(400);
        }
    } else {
        for (int i = 0; i < 10; i++) {
            digitalWrite(LED_PIN, LOW); delay(100);
            digitalWrite(LED_PIN, HIGH); delay(100);
        }
    }

    WiFi.mode(WIFI_AP);
    WiFi.softAP("CamTest", "12345678");
    delay(500);
    Serial.printf("AP: CamTest / 12345678\n");
    Serial.printf("Stream: http://192.168.4.1:81/\n");

    if (ok) {
        xTaskCreatePinnedToCore(streamTask, "stream", 8192, NULL, 1, NULL, 0);
        digitalWrite(LED_PIN, LOW);  // Solid = streaming
        Serial.println("Streaming on :81");
    } else {
        Serial.println("No stream — camera failed");
    }
}

void loop() {
    delay(1000);
}

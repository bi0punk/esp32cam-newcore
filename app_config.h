#pragma once
#include <Arduino.h>

// ---------------------------------------------------------------------------
// Identidad del firmware
// ---------------------------------------------------------------------------
#define FW_NAME     "ESP32-CAM"
#define FW_VERSION  "2.1.2"
#define FW_BOARD    "AI Thinker ESP32-CAM"

// ---------------------------------------------------------------------------
// Valores por defecto (solo primer arranque o tras reset de fábrica)
// ---------------------------------------------------------------------------
// Sin red por defecto: el primer arranque abre el portal cautivo
// (ESP32CAM-XXXX) para configurar el WiFi.
#define DEF_WIFI_SSID   ""
#define DEF_WIFI_PASS   ""
#define DEF_HOSTNAME    "esp32cam"
#define DEF_AP_PASS     "esp32cam"      // red de rescate ESP32CAM-XXXX
#define DEF_AUTH_USER   "admin"
#define DEF_AUTH_PASS   "esp32cam"

// ---------------------------------------------------------------------------
// Puertos
// ---------------------------------------------------------------------------
#define HTTP_PORT    80
#define STREAM_PORT  81

// ---------------------------------------------------------------------------
// Pines cámara AI Thinker
// ---------------------------------------------------------------------------
#define PWDN_GPIO_NUM   32
#define RESET_GPIO_NUM  -1
#define XCLK_GPIO_NUM   0
#define SIOD_GPIO_NUM   26
#define SIOC_GPIO_NUM   27
#define Y9_GPIO_NUM     35
#define Y8_GPIO_NUM     34
#define Y7_GPIO_NUM     39
#define Y6_GPIO_NUM     36
#define Y5_GPIO_NUM     21
#define Y4_GPIO_NUM     19
#define Y3_GPIO_NUM     18
#define Y2_GPIO_NUM     5
#define VSYNC_GPIO_NUM  25
#define HREF_GPIO_NUM   23
#define PCLK_GPIO_NUM   22
#define LED_GPIO_NUM    4

// ---------------------------------------------------------------------------
// Límites operativos
// ---------------------------------------------------------------------------
#define WIFI_CONNECT_TIMEOUT_MS  15000
#define WIFI_RECONNECT_MS         5000
#define PORTAL_TIMEOUT_MS         (10UL * 60UL * 1000UL)
#define MAX_STREAM_CLIENTS           3
#define MAX_BODY_LEN              2048
#define LOG_LINES                   60

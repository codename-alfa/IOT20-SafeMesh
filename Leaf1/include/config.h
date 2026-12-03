#pragma once

// ==================================================================================
// Konfigurasi ID Node Zona
// ==================================================================================
#define ZONE_ID "ZONE_A"
#define NODE_ID_STR "ZONE_A"

// ==================================================================================
// Konfigurasi pin dan sensor
// ==================================================================================
#define PIN_MQ2_AO 34
#define PIN_FLAME_DO 27
#define PIN_DHT 16
#define PIN_BTN_PANIC 26
#define PIN_BUZZER 25
#define PIN_LED_GREEN 18
#define PIN_LED_RED 19

// ==================================================================================
// Konfigurasi IR flame sensor
// ==================================================================================
#define FLAME_ACTIVE_LOW true

// ==================================================================================
// Konfigurasi Buzzer
// ==================================================================================
#ifndef USE_PASSIVE_BUZZER
#define USE_PASSIVE_BUZZER false
#endif
#define BUZZER_TONE_HZ 2200

// ==================================================================================
// Konfigurasi DHT sensor
// ==================================================================================
#ifndef DHTTYPE
#define DHTTYPE DHT11
#endif

// ==================================================================================
// Konfigurasi threshold sensor
// ==================================================================================
#define W_GAS 300
#define C_GAS 700
#define W_TEMP 38.0f
#define C_TEMP 45.0f

// ==================================================================================
// Konfigurasi interval dan timeout
// ==================================================================================
#define ECO_INTERVAL_MS 3000
#define EMERG_INTERVAL_MS 500
#define CALIB_MS 5000
#define ECO_COOLDOWN_MS 5000
#define INT_TIMEOUT_MS 6000
#pragma once

#define ZONE_ID "ZONE_A"
#define NODE_ID_STR "ZONE_A"

#define PIN_MQ2_AO 34
#define PIN_FLAME_DO 27
#define PIN_DHT 16
#define DHTTYPE DHT11
#define PIN_BTN_PANIC 26
#define PIN_BUZZER 25
#define PIN_LED_GREEN 18
#define PIN_LED_RED 19

#define FLAME_ACTIVE_LOW true
#define USE_PASSIVE_BUZZER true
#define BUZZER_TONE_HZ 2200

#define W_GAS 300
#define C_GAS 700
#define W_TEMP 38.0f
#define C_TEMP 50.0f

#define ECO_INTERVAL_MS 3000
#define EMERG_INTERVAL_MS 500
#define CALIB_MS 5000
#define ECO_COOLDOWN_MS 5000
#define INT_TIMEOUT_MS 6000

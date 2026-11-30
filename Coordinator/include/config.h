#pragma once

#define NODE_ID_STR "ROOT"

#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define OLED_ADDR 0x3C
#define OLED_WIDTH 128
#define OLED_HEIGHT 64

#define PIN_BTN_ACK 26
#define PIN_BTN_RESET 27
#define PIN_BUZZER 25
#define PIN_LED_STATUS 18
#define PIN_LED_ALERT 19

#define W_GAS 300
#define C_GAS 700
#define W_TEMP 38.0f
#define C_TEMP 45.0f

#define SENSOR_TIMEOUT_MS 10000
#define ESCALATE_MS 10000
#define INT_TIMEOUT_MS 6000

#define MQTT_PORT 1883
#define MQTT_PROBE_BACKOFF_MS 3000
#define MQTT_CONNECT_TIMEOUT_MS 250

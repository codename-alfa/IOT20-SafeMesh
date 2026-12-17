#pragma once

#include <Arduino.h>
#include "config.h"
#include "shared_protocol.h"

class EvacActuators {
public:
    EvacActuators() : lastServoDuty_(-1), lastBuzz_(false) {}

    void begin() {
        digitalWrite(PIN_RELAY_FAN, RELAY_ACTIVE_LOW ? HIGH : LOW);
        pinMode(PIN_RELAY_FAN, OUTPUT);

        pinMode(PIN_LED_A_GREEN, OUTPUT);
        pinMode(PIN_LED_A_RED, OUTPUT);
        pinMode(PIN_LED_B_GREEN, OUTPUT);
        pinMode(PIN_LED_B_RED, OUTPUT);
        pinMode(PIN_LED_WARN, OUTPUT);
        ledcSetup(2, 2200, 8);
        ledcAttachPin(PIN_BUZZER, 2);
        ledcWriteTone(2, 0);

        digitalWrite(PIN_LED_A_GREEN, HIGH);
        digitalWrite(PIN_LED_A_RED, LOW);
        digitalWrite(PIN_LED_B_GREEN, HIGH);
        digitalWrite(PIN_LED_B_RED, LOW);
        digitalWrite(PIN_LED_WARN, LOW);

        ledcSetup(SERVO_LEDC_CH, SERVO_LEDC_FREQ, SERVO_LEDC_BITS);
        ledcAttachPin(PIN_SERVO, SERVO_LEDC_CH);
        ledcWrite(SERVO_LEDC_CH, SERVO_DUTY_0);
        lastServoDuty_ = SERVO_DUTY_0;
    }

    void apply(const FusionStateMsg& st, bool escalated, bool rootOffline, uint32_t nowMs) {
        (void)rootOffline;

        bool fanOn = st.fan;
        digitalWrite(PIN_RELAY_FAN, fanOn ? (RELAY_ACTIVE_LOW ? LOW : HIGH) : (RELAY_ACTIVE_LOW ? HIGH : LOW));

        int duty = (st.servo >= 45) ? SERVO_DUTY_150 : SERVO_DUTY_0;
        if (duty != lastServoDuty_) {
            ledcWrite(SERVO_LEDC_CH, duty);
            lastServoDuty_ = duty;
        }

        digitalWrite(PIN_LED_WARN, (st.sysState == STATE_WARNING) ? HIGH : LOW);

        if (st.evacDir == EVAC_TO_B) {
            digitalWrite(PIN_LED_A_GREEN, LOW);
            digitalWrite(PIN_LED_A_RED, HIGH);
            digitalWrite(PIN_LED_B_GREEN, HIGH);
            digitalWrite(PIN_LED_B_RED, LOW);
        } else if (st.evacDir == EVAC_TO_A) {
            digitalWrite(PIN_LED_A_GREEN, HIGH);
            digitalWrite(PIN_LED_A_RED, LOW);
            digitalWrite(PIN_LED_B_GREEN, LOW);
            digitalWrite(PIN_LED_B_RED, HIGH);
        } else if (st.evacDir == EVAC_BOTH_BLOCKED) {
            bool blink = ((nowMs / 300) % 2) == 0;
            digitalWrite(PIN_LED_A_GREEN, LOW);
            digitalWrite(PIN_LED_B_GREEN, LOW);
            digitalWrite(PIN_LED_A_RED, blink ? HIGH : LOW);
            digitalWrite(PIN_LED_B_RED, blink ? HIGH : LOW);
        } else {
            digitalWrite(PIN_LED_A_GREEN, HIGH);
            digitalWrite(PIN_LED_A_RED, LOW);
            digitalWrite(PIN_LED_B_GREEN, HIGH);
            digitalWrite(PIN_LED_B_RED, LOW);
        }

        bool buzz = false;
        if (st.sysState == STATE_CRITICAL && !st.ack) {
            buzz = escalated ? (((nowMs / 150) % 2) == 0) : (((nowMs / 400) % 2) == 0);
        } else if (st.sysState == STATE_WARNING && !st.ack) {
            buzz = ((nowMs % 2000) < 120);
        }
        if (buzz != lastBuzz_) {
            ledcWriteTone(2, buzz ? 2200 : 0);
            lastBuzz_ = buzz;
        }
    }

private:
    int lastServoDuty_;
    bool lastBuzz_;
};

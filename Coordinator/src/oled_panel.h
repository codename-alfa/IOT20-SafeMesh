#pragma once

#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include "config.h"
#include "shared_protocol.h"
#include "fusion_engine.h"

struct PanelHealth {
    bool zoneAOnline;
    bool zoneBOnline;
    bool intOnline;
    bool mqttConnected;
    uint16_t meshNodes;
};

class OledPanel {
public:
    OledPanel() : display_(OLED_WIDTH, OLED_HEIGHT, &Wire, -1), ready_(false) {}

    bool begin() {
        Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
        ready_ = display_.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
        if (ready_) {
            display_.clearDisplay();
            display_.setTextSize(1);
            display_.setTextColor(SSD1306_WHITE);
            display_.setCursor(0, 0);
            display_.println("SafeMesh-20 ROOT");
            display_.println("Booting...");
            display_.display();
        }
        return ready_;
    }

    void render(const FusionStateMsg& st, const ZoneRuntime& zA, const ZoneRuntime& zB,
                const PanelHealth& health, bool degradedFallback) {
        if (!ready_) return;
        display_.clearDisplay();
        display_.setTextSize(1);
        display_.setTextColor(SSD1306_WHITE);

        display_.setCursor(0, 0);
        display_.printf("%s %s%s MQ:%s",
                        sysStateToStr(st.sysState),
                        st.ack ? "ACK " : "",
                        st.manualOverride ? "OVR" : "",
                        health.mqttConnected ? "OK" : "NO");

        display_.setCursor(0, 12);
        display_.printf("ZA:%s d%d %.0fC",
                        health.zoneAOnline ? "ON" : "OFF",
                        zA.gasDelta,
                        zA.temp);

        display_.setCursor(0, 24);
        display_.printf("ZB:%s d%d %.0fC",
                        health.zoneBOnline ? "ON" : "OFF",
                        zB.gasDelta,
                        zB.temp);

        display_.setCursor(0, 36);
        if (!health.intOnline) {
            display_.printf("INT:OFFLINE %s", degradedFallback ? "[FB]" : "");
        } else {
            display_.printf("EVAC:%s", evacDirToStr(st.evacDir));
        }

        display_.setCursor(0, 50);
        display_.printf("FAN:%d SRV:%d N:%u",
                        st.fan ? 1 : 0,
                        st.servo,
                        health.meshNodes);

        display_.display();
    }

private:
    Adafruit_SSD1306 display_;
    bool ready_;
};

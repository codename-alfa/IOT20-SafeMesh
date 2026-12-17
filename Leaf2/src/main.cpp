#include <Arduino.h>
#include <WiFi.h>
#include <painlessMesh.h>
#include <DHT.h>
#include "config.h"
#include "shared_protocol.h"
#include "sensor_logic.h"

// ==================================================================================
// Definisi format packet
// ==================================================================================
struct TxPacket {
    char json[256];
};

static Scheduler userScheduler;
static painlessMesh mesh;
static DHT dht(PIN_DHT, DHTTYPE);

// ==================================================================================
// Definisi konfigurasi dan logic sensor
// ==================================================================================
static SensorConfig sensorCfg{
    ZONE_ID, W_GAS, C_GAS, W_TEMP, C_TEMP,
    ECO_INTERVAL_MS, EMERG_INTERVAL_MS, CALIB_MS, ECO_COOLDOWN_MS, INT_TIMEOUT_MS
};
static SensorLogic sensorLogic(sensorCfg);

static SemaphoreHandle_t xStateMutex = nullptr;
static QueueHandle_t txQueue = nullptr;
static QueueHandle_t cmdQueue = nullptr;
static TaskHandle_t emergencyTaskHandle = nullptr;
static TimerHandle_t xCalibTimer = nullptr;
static TimerHandle_t xHeartbeatTimer = nullptr;

// ==================================================================================
// Default value system
// ==================================================================================
static volatile TickType_t lastPanicTick = 0;
static volatile TickType_t lastFlameTick = 0;
static float lastValidTemp = 28.0f;
static float lastValidHum = 55.0f;
static uint16_t appliedCpuMhz = 240;
static bool appliedWifiSleep = false;
static volatile bool calibTimerDue = false;
static volatile bool hbTimerDue = false;

/*
  ==================================================================================
  Mendaftarkan packet yang akan dikirim ke node lain ke dalam queue
  ==================================================================================
  Note: ini dilakukan untuk mencegah hilangnya packet jika jaringan mesh 
  sedang sibuk dan berpotensi membuat packet hilang begitu saja.

  Namun, jika packet yang didaftarkan terlalu banyak dan sudah melebihi kapasitas 
  queue, packet yang paling sudah didafakan paling lama akan di drop
*/ 
static void enqueueJson(const char* json, size_t len) {
    if (len == 0 || txQueue == nullptr) return;
    TxPacket pkt{};
    std::memcpy(pkt.json, json, len < sizeof(pkt.json) ? len : sizeof(pkt.json) - 1);
    if (xQueueSend(txQueue, &pkt, 0) != pdTRUE) {
        TxPacket dropped{};
        xQueueReceive(txQueue, &dropped, 0);
        xQueueSend(txQueue, &pkt, 0);
    }
}

// ==================================================================================
// Konfigurasi Output Buzzer
// ==================================================================================
static void setBuzzerOutput(bool on) {
    static bool lastOn = false;
    if (on == lastOn) return;
    lastOn = on;
#if USE_PASSIVE_BUZZER
    if (on) {
        tone(PIN_BUZZER, BUZZER_TONE_HZ);
    } else {
        noTone(PIN_BUZZER);
    }
#else
    digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
#endif
}

// ==================================================================================
// Getter untuk mengecek pembacaan flame sensor
// ==================================================================================
static bool isFlamePinActive() {
    int pin = digitalRead(PIN_FLAME_DO);
    return FLAME_ACTIVE_LOW ? (pin == LOW) : (pin == HIGH);
}

static void applyLocalPins(const SensorOutputs& out, uint32_t nowMs) {
    if (out.calibrating && out.state == STATE_SAFE) {
        bool blink = ((nowMs / 250) % 2) == 0;
        digitalWrite(PIN_LED_GREEN, blink ? HIGH : LOW);
        digitalWrite(PIN_LED_RED, LOW);
        setBuzzerOutput(false);
        return;
    }
    if (out.state == STATE_WARNING) {
        bool redBlink = ((nowMs / 500) % 2) == 0;
        digitalWrite(PIN_LED_GREEN, LOW);
        digitalWrite(PIN_LED_RED, redBlink ? HIGH : LOW);
        setBuzzerOutput(out.buzzerOn);
        return;
    }
    digitalWrite(PIN_LED_GREEN, out.ledGreen ? HIGH : LOW);
    digitalWrite(PIN_LED_RED, out.ledRed ? HIGH : LOW);
    setBuzzerOutput(out.buzzerOn);
}
static void applyPowerProfile(const SensorOutputs& out) {
    if (out.targetCpuMhz != appliedCpuMhz) {
        setCpuFrequencyMhz(out.targetCpuMhz);
        appliedCpuMhz = out.targetCpuMhz;
        Serial.printf("[%s] cpu=%uMHz\n", ZONE_ID, appliedCpuMhz);
    }
    if (out.wifiSleep != appliedWifiSleep) {
        WiFi.setSleep(out.wifiSleep);
        appliedWifiSleep = out.wifiSleep;
        Serial.printf("[%s] modemSleep=%d\n", ZONE_ID, appliedWifiSleep ? 1 : 0);
    }
}

// ==================================================================================
// Event handler
// ==================================================================================
void IRAM_ATTR isrPanicButton() {
    TickType_t now = xTaskGetTickCountFromISR();
    if (now - lastPanicTick < pdMS_TO_TICKS(200)) return;
    lastPanicTick = now;
    BaseType_t hpw = pdFALSE;
    if (emergencyTaskHandle != nullptr) {
        xTaskNotifyFromISR(emergencyTaskHandle, 0x01, eSetBits, &hpw);
        if (hpw) portYIELD_FROM_ISR();
    }
}

void IRAM_ATTR isrFlameDetected() {
    TickType_t now = xTaskGetTickCountFromISR();
    if (now - lastFlameTick < pdMS_TO_TICKS(200)) return;
    lastFlameTick = now;
    BaseType_t hpw = pdFALSE;
    if (emergencyTaskHandle != nullptr) {
        xTaskNotifyFromISR(emergencyTaskHandle, 0x02, eSetBits, &hpw);
        if (hpw) portYIELD_FROM_ISR();
    }
}

static void onCalibTimer(TimerHandle_t) {
    calibTimerDue = true;
}

static void onHeartbeatTimer(TimerHandle_t) {
    hbTimerDue = true;
}

static void onMeshReceive(uint32_t from, String& msg) {
    (void)from;
    const char* raw = msg.c_str();
    MsgType t = peekMsgType(raw);
    if (t == MSG_COMMAND) {
        CommandMsg cmd{};
        if (decodeCommand(raw, cmd)) {
            xQueueSend(cmdQueue, &cmd, 0);
        }
    } else if (t == MSG_HEARTBEAT) {
        HeartbeatMsg hb{};
        if (decodeHeartbeat(raw, hb) && std::strcmp(hb.nodeId, "INT") == 0) {
            if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                sensorLogic.onIntHeartbeat(millis());
                xSemaphoreGive(xStateMutex);
            }
        }
    } else if (t == MSG_SYNC_REQ) {
        TelemetryMsg tel{};
        if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            tel = sensorLogic.buildTelemetry();
            xSemaphoreGive(xStateMutex);
            char buf[256];
            size_t n = encodeTelemetry(tel, buf, sizeof(buf));
            enqueueJson(buf, n);
        }
    } else if (t == MSG_SYNC_SNAPSHOT) {
        SyncSnapshotMsg snap{};
        if (decodeSyncSnapshot(raw, snap)) {
            bool stopCalib = false;
            int base = 0;
            if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                stopCalib = sensorLogic.applySyncSnapshot(snap, millis());
                applyLocalPins(sensorLogic.getOutputs(), millis());
                base = sensorLogic.getGasBaseline();
                xSemaphoreGive(xStateMutex);
            }
            if (stopCalib && xCalibTimer != nullptr) {
                xTimerStop(xCalibTimer, 0);
            }
            Serial.printf("[%s] applied SYNC_SNAPSHOT, gasBase=%d\n", ZONE_ID, base);
        }
    }
}

// ==================================================================================
// Task-Task
// ==================================================================================
static void vTaskEmergencyTrigger(void* param) {
    (void)param;
    uint32_t bits = 0;
    while(1){
        if (xTaskNotifyWait(0, 0xFF, &bits, portMAX_DELAY) == pdTRUE) {
            AlertMsg al{};
            bool hasAlert = false;
            SensorOutputs out{};
            if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                uint32_t now = millis();
                if (bits & 0x01) sensorLogic.onPanicTrigger(now);
                if ((bits & 0x02) && isFlamePinActive()) {
                    sensorLogic.onFlameTrigger(now);
                }
                out = sensorLogic.getOutputs();
                applyLocalPins(out, now);
                hasAlert = sensorLogic.hasPendingAlert(al);
                xSemaphoreGive(xStateMutex);
            }
            if (hasAlert) {
                char buf[256];
                size_t n = encodeAlert(al, buf, sizeof(buf));
                enqueueJson(buf, n);
                Serial.printf("[%s] emergency alert reason=%s\n", ZONE_ID, alertReasonToStr(al.reason));
            }
        }
    }
}

static void vTaskSensorRead(void* param) {
    (void)param;
    TickType_t lastWake = xTaskGetTickCount();
    uint32_t lastDhtMs = 0;
    uint32_t lastTelTxMs = 0;

    while(1){
        long sum = 0;
        for (int i = 0; i < 10; ++i) {
            sum += analogRead(PIN_MQ2_AO);
        }
        int mq2Avg = static_cast<int>(sum / 10);
        bool flameActive = isFlamePinActive();

        uint32_t now = millis();
        if (now - lastDhtMs >= 2000) {
            float t = dht.readTemperature();
            float h = dht.readHumidity();
            if (!isnan(t)) lastValidTemp = t;
            if (!isnan(h)) lastValidHum = h;
            lastDhtMs = now;
        }

        AlertMsg al{};
        bool hasAlert = false;
        TelemetryMsg tel{};
        bool sendTel = false;
        SensorOutputs out{};

        if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            sensorLogic.feedReading(mq2Avg, flameActive, lastValidTemp, lastValidHum, now);
            sensorLogic.tick(now);
            out = sensorLogic.getOutputs();
            applyLocalPins(out, now);
            hasAlert = sensorLogic.hasPendingAlert(al);
            if (now - lastTelTxMs >= out.txIntervalMs) {
                tel = sensorLogic.buildTelemetry();
                sendTel = true;
                lastTelTxMs = now;
            }
            xSemaphoreGive(xStateMutex);
        }

        if (hasAlert) {
            char buf[256];
            size_t n = encodeAlert(al, buf, sizeof(buf));
            enqueueJson(buf, n);
        }
        if (sendTel) {
            char buf[256];
            size_t n = encodeTelemetry(tel, buf, sizeof(buf));
            enqueueJson(buf, n);
        }

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(250));
    }
}

static void vTaskMeshNetwork(void* param) {
    (void)param;
    mesh.setDebugMsgTypes(ERROR | STARTUP | CONNECTION);
    mesh.init(MESH_PREFIX, MESH_PASSWORD, &userScheduler, MESH_PORT, WIFI_STA, MESH_CHANNEL);
    mesh.setContainsRoot(true);
    mesh.onReceive(&onMeshReceive);

    SensorOutputs initOut{};
    if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        initOut = sensorLogic.getOutputs();
        xSemaphoreGive(xStateMutex);
    }
    initOut.targetCpuMhz = 240;
    initOut.wifiSleep = false;
    applyPowerProfile(initOut);

    TxPacket pkt{};
    CommandMsg cmd{};
    uint32_t lastSyncReqMs = 0;
    uint8_t syncTries = 0;
    while(1){
        mesh.update();
        bool netReady = (mesh.getNodeList().size() > 0);

        if (calibTimerDue) {
            calibTimerDue = false;
            if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                sensorLogic.tick(millis());
                Serial.printf("[%s] calibration done, gasBase=%d\n", ZONE_ID, sensorLogic.getGasBaseline());
                xSemaphoreGive(xStateMutex);
            }
        }

        if (hbTimerDue) {
            hbTimerDue = false;
            HeartbeatMsg hb{};
            copyFixedStr(hb.nodeId, sizeof(hb.nodeId), NODE_ID_STR);
            copyFixedStr(hb.role, sizeof(hb.role), "SENSOR");
            hb.upMs = millis();
            hb.cpuMhz = appliedCpuMhz;
            char buf[256];
            size_t n = encodeHeartbeat(hb, buf, sizeof(buf));
            enqueueJson(buf, n);
        }

        while (xQueueReceive(txQueue, &pkt, 0) == pdTRUE) {
            String payload(pkt.json);
            mesh.sendBroadcast(payload);
        }

        if (netReady && syncTries < 5) {
            uint32_t now = millis();
            bool synced = false;
            if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
                synced = sensorLogic.isSynced();
                xSemaphoreGive(xStateMutex);
            }
            if (!synced && (lastSyncReqMs == 0 || (now - lastSyncReqMs >= 3000))) {
                lastSyncReqMs = now;
                syncTries++;
                SyncReqMsg req{};
                copyFixedStr(req.nodeId, sizeof(req.nodeId), NODE_ID_STR);
                copyFixedStr(req.reason, sizeof(req.reason), "BOOT");
                char buf[128];
                size_t n = encodeSyncReq(req, buf, sizeof(buf));
                if (n > 0) {
                    String payload(buf);
                    mesh.sendBroadcast(payload);
                    Serial.printf("[%s] sent SYNC_REQ\n", ZONE_ID);
                }
            }
        }

        while (xQueueReceive(cmdQueue, &cmd, 0) == pdTRUE) {
            if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                sensorLogic.applyCommand(cmd.cmd, millis());
                if (cmd.cmd == CMD_CALIBRATE_MQ && xCalibTimer != nullptr) {
                    xTimerReset(xCalibTimer, 0);
                }
                applyLocalPins(sensorLogic.getOutputs(), millis());
                xSemaphoreGive(xStateMutex);
            }
        }

        SensorOutputs curOut{};
        if (xSemaphoreTake(xStateMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            curOut = sensorLogic.getOutputs();
            xSemaphoreGive(xStateMutex);
        }
        if (!netReady) {
            curOut.targetCpuMhz = 240;
            curOut.wifiSleep = false;
        }
        applyPowerProfile(curOut);

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// ==================================================================================
// Setup
// ==================================================================================
void setup() {
    Serial.begin(115200);
    pinMode(PIN_MQ2_AO, INPUT);
    pinMode(PIN_FLAME_DO, INPUT);
    pinMode(PIN_BTN_PANIC, INPUT_PULLUP);
    pinMode(PIN_BUZZER, OUTPUT);
    pinMode(PIN_LED_GREEN, OUTPUT);
    pinMode(PIN_LED_RED, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);
    digitalWrite(PIN_LED_GREEN, HIGH);
    digitalWrite(PIN_LED_RED, LOW);

    dht.begin();

    xStateMutex = xSemaphoreCreateMutex();
    txQueue = xQueueCreate(16, sizeof(TxPacket));
    cmdQueue = xQueueCreate(8, sizeof(CommandMsg));

    sensorLogic.startCalibration(millis());
    xCalibTimer = xTimerCreate("calibTimer", pdMS_TO_TICKS(CALIB_MS), pdFALSE, nullptr, onCalibTimer);
    xHeartbeatTimer = xTimerCreate("hbTimer", pdMS_TO_TICKS(2000), pdTRUE, nullptr, onHeartbeatTimer);
    if (xCalibTimer != nullptr) xTimerStart(xCalibTimer, 0);
    if (xHeartbeatTimer != nullptr) xTimerStart(xHeartbeatTimer, 0);

    xTaskCreatePinnedToCore(vTaskEmergencyTrigger, "vEmerg", 4096, nullptr, 3, &emergencyTaskHandle, 1);
    xTaskCreatePinnedToCore(vTaskSensorRead, "vSensor", 4096, nullptr, 2, nullptr, 1);
    xTaskCreatePinnedToCore(vTaskMeshNetwork, "vMeshNet", 8192, nullptr, 2, nullptr, 0);

    attachInterrupt(digitalPinToInterrupt(PIN_BTN_PANIC), isrPanicButton, FALLING);
    attachInterrupt(digitalPinToInterrupt(PIN_FLAME_DO), isrFlameDetected, FLAME_ACTIVE_LOW ? FALLING : RISING);

    Serial.printf("[%s] boot complete\n", ZONE_ID);
}

void loop() {
    // Semua task dijalankan FreeRTOS
    vTaskDelay(pdMS_TO_TICKS(1000));
}

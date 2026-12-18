#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <tcpip_adapter.h>
#include <painlessMesh.h>
#include <PubSubClient.h>
#include "config.h"
#include "secrets.h"
#include "shared_protocol.h"
#include "fusion_engine.h"
#include "oled_panel.h"

struct MeshTxPacket {
    char json[384];
};

struct MqttTxPacket {
    char topic[40];
    char json[384];
};

static Scheduler userScheduler;
static painlessMesh mesh;
static WiFiClient espClient;
static PubSubClient mqtt(espClient);
static OledPanel oled;

static FusionThresholds fusionCfg{W_GAS, C_GAS, W_TEMP, C_TEMP, SENSOR_TIMEOUT_MS, ESCALATE_MS};
static FusionEngine fusion(fusionCfg);

static SemaphoreHandle_t xI2CMutex = nullptr;
static SemaphoreHandle_t xHealthMutex = nullptr;
static QueueHandle_t btnQueue = nullptr;
static QueueHandle_t meshTxQueue = nullptr;
static QueueHandle_t mqttTxQueue = nullptr;
static TimerHandle_t xHealthMonitorTimer = nullptr;

static volatile TickType_t lastAckTick = 0;
static volatile TickType_t lastResetTick = 0;
static volatile bool intOnline = true;
static volatile uint32_t lastIntSeenMs = 0;
static volatile bool mqttConnectedFlag = false;
static volatile uint16_t meshNodeCount = 0;
static volatile bool healthCheckDue = false;
static bool syncRequestedOnBoot = false;
static bool syncAppliedOnBoot = false;

static void enqueueMeshJson(const char* json, size_t len) {
    if (len == 0 || meshTxQueue == nullptr) return;
    MeshTxPacket pkt{};
    std::memcpy(pkt.json, json, len < sizeof(pkt.json) ? len : sizeof(pkt.json) - 1);
    if (xQueueSend(meshTxQueue, &pkt, 0) != pdTRUE) {
        MeshTxPacket dropped{};
        xQueueReceive(meshTxQueue, &dropped, 0);
        xQueueSend(meshTxQueue, &pkt, 0);
    }
}

static void enqueueMqttJson(const char* topic, const char* json, size_t len) {
    if (len == 0 || mqttTxQueue == nullptr) return;
    MqttTxPacket pkt{};
    copyFixedStr(pkt.topic, sizeof(pkt.topic), topic);
    std::memcpy(pkt.json, json, len < sizeof(pkt.json) ? len : sizeof(pkt.json) - 1);
    xQueueSend(mqttTxQueue, &pkt, 0);
}

void IRAM_ATTR isrAckButton() {
    TickType_t now = xTaskGetTickCountFromISR();
    if (now - lastAckTick < pdMS_TO_TICKS(200)) return;
    lastAckTick = now;
    CmdType c = CMD_ACK;
    if (btnQueue != nullptr) {
        BaseType_t hpw = pdFALSE;
        xQueueSendFromISR(btnQueue, &c, &hpw);
        if (hpw) portYIELD_FROM_ISR();
    }
}

void IRAM_ATTR isrResetButton() {
    TickType_t now = xTaskGetTickCountFromISR();
    if (now - lastResetTick < pdMS_TO_TICKS(200)) return;
    lastResetTick = now;
    CmdType c = CMD_RESET;
    if (btnQueue != nullptr) {
        BaseType_t hpw = pdFALSE;
        xQueueSendFromISR(btnQueue, &c, &hpw);
        if (hpw) portYIELD_FROM_ISR();
    }
}

static void publishMqttAlertFromState(const char* zone, AlertReason reason, uint32_t seq) {
    MqttAlertMsg ma{};
    FusionStateMsg st{};
    ZoneRuntime zr{};
    if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
        st = fusion.getState();
        int idx = (std::strcmp(zone, "ZONE_B") == 0) ? 1 : 0;
        zr = fusion.getZone(idx);
        xSemaphoreGive(xHealthMutex);
    }
    copyFixedStr(ma.zone, sizeof(ma.zone), zone);
    ma.sysState = st.sysState;
    ma.reason = reason;
    ma.gasDelta = zr.gasDelta;
    ma.temp = zr.temp;
    ma.hum = zr.hum;
    ma.mode = st.mode;
    ma.seq = seq;
    char buf[384];
    size_t n = encodeMqttAlert(ma, buf, sizeof(buf));
    enqueueMqttJson(TOPIC_ALERT, buf, n);
}

static void onMeshReceive(uint32_t from, String& msg) {
    (void)from;
    const char* raw = msg.c_str();
    MsgType t = peekMsgType(raw);
    uint32_t now = millis();

    if (t == MSG_TELEMETRY) {
        TelemetryMsg tel{};
        if (decodeTelemetry(raw, tel)) {
            if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                SysState prev = fusion.getState().sysState;
                fusion.onTelemetry(tel, now);
                SysState cur = fusion.getState().sysState;
                AlertReason r = fusion.getLastReason();
                xSemaphoreGive(xHealthMutex);
                if (cur != STATE_SAFE && cur != prev) {
                    publishMqttAlertFromState(tel.zone, r, tel.seq);
                }
            }
            char buf[384];
            size_t n = encodeTelemetry(tel, buf, sizeof(buf));
            enqueueMqttJson(TOPIC_TELEMETRY, buf, n);
        }
    } else if (t == MSG_ALERT) {
        AlertMsg al{};
        if (decodeAlert(raw, al)) {
            if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                fusion.onAlert(al, now);
                xSemaphoreGive(xHealthMutex);
            }
            publishMqttAlertFromState(al.zone, al.reason, al.seq);
        }
    } else if (t == MSG_FUSION_STATE) {
        FusionStateMsg fus{};
        if (decodeFusionState(raw, fus)) {
            intOnline = true;
            lastIntSeenMs = now;
            if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                fusion.setIntermediateOnline(true, now);
                fusion.setOpMode(MODE_NORMAL);
                fusion.mirrorRemoteFusion(fus, now);
                xSemaphoreGive(xHealthMutex);
            }
            char buf[384];
            size_t n = encodeFusionState(fus, buf, sizeof(buf));
            enqueueMqttJson(TOPIC_FUSION, buf, n);
        }
    } else if (t == MSG_HEARTBEAT) {
        HeartbeatMsg hb{};
        if (decodeHeartbeat(raw, hb) && std::strcmp(hb.nodeId, "INT") == 0) {
            intOnline = true;
            lastIntSeenMs = now;
            if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                fusion.setIntermediateOnline(true, now);
                fusion.setOpMode(MODE_NORMAL);
                xSemaphoreGive(xHealthMutex);
            }
        }
    } else if (t == MSG_SYNC_REQ) {
        SyncReqMsg req{};
        if (decodeSyncReq(raw, req) && std::strcmp(req.nodeId, NODE_ID_STR) != 0) {
            SyncSnapshotMsg snap{};
            bool hasData = false;
            if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                hasData = (fusion.getZone(0).lastSeenMs > 0 || fusion.getZone(1).lastSeenMs > 0 ||
                           fusion.getState().latched || fusion.getState().manualOverride);
                if (hasData) {
                    snap = fusion.buildSnapshot();
                }
                xSemaphoreGive(xHealthMutex);
            }
            if (hasData) {
                char buf[384];
                size_t n = encodeSyncSnapshot(snap, buf, sizeof(buf));
                enqueueMeshJson(buf, n);
            }
        }
    } else if (t == MSG_SYNC_SNAPSHOT) {
        if (!syncAppliedOnBoot) {
            SyncSnapshotMsg snap{};
            if (decodeSyncSnapshot(raw, snap)) {
                bool useful = (snap.gasBaseA > 0 || snap.gasBaseB > 0 ||
                               snap.fusion.sysState != STATE_SAFE || snap.fusion.manualOverride);
                if (useful && xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
                    fusion.applySyncSnapshot(snap, now);
                    syncAppliedOnBoot = true;
                    xSemaphoreGive(xHealthMutex);
                    Serial.println("[ROOT] applied SYNC_SNAPSHOT");
                }
            }
        }
    }
}

static void onMqttCallback(char* topic, byte* payload, unsigned int length) {
    (void)topic;
    char raw[384];
    size_t copyLen = (length < sizeof(raw) - 1) ? length : sizeof(raw) - 1;
    std::memcpy(raw, payload, copyLen);
    raw[copyLen] = '\0';

    CommandMsg cmd{};
    if (decodeCommand(raw, cmd)) {
        if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(30)) == pdTRUE) {
            fusion.applyCommand(cmd.cmd, cmd.val, millis());
            xSemaphoreGive(xHealthMutex);
        }
        char buf[128];
        size_t n = encodeCommand(cmd, buf, sizeof(buf));
        enqueueMeshJson(buf, n);
        Serial.printf("[ROOT] mqtt cmd=%s val=%d\n", cmdTypeToStr(cmd.cmd), cmd.val);
    }
}

static void onHealthMonitorTimer(TimerHandle_t) {
    healthCheckDue = true;
}

static void runHealthMonitorTick() {
    uint32_t now = millis();

    HeartbeatMsg hb{};
    copyFixedStr(hb.nodeId, sizeof(hb.nodeId), NODE_ID_STR);
    copyFixedStr(hb.role, sizeof(hb.role), "COORDINATOR");
    hb.upMs = now;
    hb.cpuMhz = static_cast<uint16_t>(getCpuFrequencyMhz());
    char hbBuf[192];
    size_t hbLen = encodeHeartbeat(hb, hbBuf, sizeof(hbBuf));
    enqueueMeshJson(hbBuf, hbLen);

    HealthMsg hm{};
    char faultNode[12] = {0};
    bool hasFault = false;
    FusionStateMsg fallbackSt{};
    bool publishFallbackFusion = false;

    if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(40)) == pdTRUE) {
        if (intOnline && (now - lastIntSeenMs > INT_TIMEOUT_MS)) {
            intOnline = false;
            fusion.setIntermediateOnline(false, now);
            fusion.setOpMode(MODE_FALLBACK);
            Serial.println("[ROOT] INT offline -> MODE_FALLBACK");
        }
        fusion.tick(now);
        hasFault = fusion.pollNodeFault(faultNode, sizeof(faultNode));
        const ZoneRuntime& zA = fusion.getZone(0);
        const ZoneRuntime& zB = fusion.getZone(1);
        hm.zoneAOnline = zA.online;
        hm.zoneBOnline = zB.online;
        hm.intOnline = intOnline;
        hm.rootOnline = true;
        fallbackSt = fusion.getState();
        hm.mode = fallbackSt.mode;
        hm.meshNodes = meshNodeCount;
        hm.pdrA = fusion.getZonePdr(0);
        hm.pdrB = fusion.getZonePdr(1);
        publishFallbackFusion = !intOnline;
        xSemaphoreGive(xHealthMutex);
    }

    copyFixedStr(hm.event, sizeof(hm.event), hasFault ? "NODE_FAULT" : "STATUS");
    copyFixedStr(hm.faultNode, sizeof(hm.faultNode), hasFault ? faultNode : "");
    char hmBuf[384];
    size_t hmLen = encodeHealth(hm, hmBuf, sizeof(hmBuf));
    enqueueMqttJson(TOPIC_HEALTH, hmBuf, hmLen);

    if (publishFallbackFusion) {
        char fBuf[384];
        size_t fLen = encodeFusionState(fallbackSt, fBuf, sizeof(fBuf));
        enqueueMqttJson(TOPIC_FUSION, fBuf, fLen);
    }
}

static bool tryNonBlockingBrokerProbe(IPAddress& outIp) {
    static uint8_t candidateIdx = 0;
    WiFiClient probe;

    if (STATION_SSID[0] != '\0') {
        if (WiFi.status() != WL_CONNECTED) return false;
        IPAddress cfgIp;
        if (cfgIp.fromString(MQTT_BROKER_IP) &&
            probe.connect(cfgIp, MQTT_PORT, MQTT_CONNECT_TIMEOUT_MS)) {
            probe.stop();
            outIp = cfgIp;
            return true;
        }
        return false;
    }

    if (candidateIdx == 0) {
        IPAddress cfgIp;
        if (cfgIp.fromString(MQTT_BROKER_IP)) {
            if (probe.connect(cfgIp, MQTT_PORT, MQTT_CONNECT_TIMEOUT_MS)) {
                probe.stop();
                outIp = cfgIp;
                return true;
            }
        }
        candidateIdx = 1;
        return false;
    }

    wifi_sta_list_t wifiList{};
    tcpip_adapter_sta_list_t adapterList{};
    if (esp_wifi_ap_get_sta_list(&wifiList) == ESP_OK &&
        tcpip_adapter_get_sta_list(&wifiList, &adapterList) == ESP_OK &&
        adapterList.num > 0) {
        uint8_t idx = (candidateIdx - 1) % adapterList.num;
        IPAddress staIp(adapterList.sta[idx].ip.addr);
        candidateIdx = static_cast<uint8_t>((idx + 1 < adapterList.num) ? (idx + 2) : 0);
        if (staIp != IPAddress(0, 0, 0, 0) && probe.connect(staIp, MQTT_PORT, MQTT_CONNECT_TIMEOUT_MS)) {
            probe.stop();
            outIp = staIp;
            return true;
        }
    } else {
        candidateIdx = 0;
    }
    return false;
}

static void vTaskLocalPanel(void* param) {
    (void)param;
    CmdType btnCmd = CMD_NONE;

    while(1){
        while (xQueueReceive(btnQueue, &btnCmd, 0) == pdTRUE) {
            if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(40)) == pdTRUE) {
                fusion.applyCommand(btnCmd, 1, millis());
                xSemaphoreGive(xHealthMutex);
            }
            CommandMsg cm{btnCmd, 1};
            char buf[128];
            size_t n = encodeCommand(cm, buf, sizeof(buf));
            enqueueMeshJson(buf, n);
            Serial.printf("[ROOT] button %s\n", cmdTypeToStr(btnCmd));
        }

        FusionStateMsg st{};
        ZoneRuntime zA{};
        ZoneRuntime zB{};
        PanelHealth ph{};
        bool esc = false;

        if (xSemaphoreTake(xHealthMutex, pdMS_TO_TICKS(40)) == pdTRUE) {
            st = fusion.getState();
            zA = fusion.getZone(0);
            zB = fusion.getZone(1);
            esc = fusion.isEscalated();
            ph.zoneAOnline = zA.online;
            ph.zoneBOnline = zB.online;
            ph.intOnline = intOnline;
            ph.mqttConnected = mqttConnectedFlag;
            ph.meshNodes = meshNodeCount;
            xSemaphoreGive(xHealthMutex);
        }

        uint32_t now = millis();
        bool buzz = (st.sysState == STATE_CRITICAL && !st.ack) &&
                    (esc ? (((now / 150) % 2) == 0) : (((now / 400) % 2) == 0));
        static bool lastBuzz = false;
        if (buzz != lastBuzz) {
            if (buzz) tone(PIN_BUZZER, 2200);
            else noTone(PIN_BUZZER);
            lastBuzz = buzz;
        }
        digitalWrite(PIN_LED_STATUS, (st.sysState == STATE_SAFE) ? HIGH : LOW);
        bool alertLed = (st.sysState == STATE_CRITICAL) ||
                        (st.sysState == STATE_WARNING && (((now / 500) % 2) == 0));
        digitalWrite(PIN_LED_ALERT, alertLed ? HIGH : LOW);

        if (xSemaphoreTake(xI2CMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            oled.render(st, zA, zB, ph, !ph.intOnline);
            xSemaphoreGive(xI2CMutex);
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

static void vTaskRootBridge(void* param) {
    (void)param;
    mesh.setDebugMsgTypes(ERROR | STARTUP | CONNECTION);
    mesh.init(MESH_PREFIX, MESH_PASSWORD, &userScheduler, MESH_PORT, WIFI_AP_STA, MESH_CHANNEL);
    if (STATION_SSID[0] != '\0') {
        mesh.stationManual(STATION_SSID, STATION_PASSWORD);
        mesh.setHostname("SafeMesh20-Root");
        Serial.printf("[ROOT] bridge STA -> %s (ch %u)\n", STATION_SSID, MESH_CHANNEL);
    }
    mesh.setRoot(true);
    mesh.setContainsRoot(true);
    mesh.onReceive(&onMeshReceive);
    WiFi.setTxPower(WIFI_POWER_19_5dBm);

    mqtt.setBufferSize(512);
    mqtt.setKeepAlive(30);
    mqtt.setSocketTimeout(2);
    mqtt.setCallback(&onMqttCallback);
    Serial.print("[ROOT] SoftAP IP: ");
    Serial.println(WiFi.softAPIP());

    uint32_t lastProbeMs = 0;
    IPAddress activeBrokerIp;
    bool hasBrokerIp = false;
    MeshTxPacket meshPkt{};
    MqttTxPacket mqttPkt{};

    while(1){
        mesh.update();
        meshNodeCount = static_cast<uint16_t>(mesh.getNodeList().size());

        if (healthCheckDue) {
            healthCheckDue = false;
            runHealthMonitorTick();
        }

        if (!syncRequestedOnBoot && meshNodeCount > 0) {
            SyncReqMsg req{};
            copyFixedStr(req.nodeId, sizeof(req.nodeId), NODE_ID_STR);
            copyFixedStr(req.reason, sizeof(req.reason), "BOOT");
            char buf[128];
            size_t n = encodeSyncReq(req, buf, sizeof(buf));
            if (n > 0) {
                String payload(buf);
                mesh.sendBroadcast(payload);
            }
            syncRequestedOnBoot = true;
            Serial.println("[ROOT] sent SYNC_REQ");
        }

        while (xQueueReceive(meshTxQueue, &meshPkt, 0) == pdTRUE) {
            String payload(meshPkt.json);
            mesh.sendBroadcast(payload);
        }

        uint32_t now = millis();
        if (mqtt.connected()) {
            mqttConnectedFlag = true;
            mqtt.loop();
            while (xQueueReceive(meshTxQueue, &meshPkt, 0) == pdTRUE) {
                String payload(meshPkt.json);
                mesh.sendBroadcast(payload);
            }
            while (xQueueReceive(mqttTxQueue, &mqttPkt, 0) == pdTRUE) {
                mqtt.publish(mqttPkt.topic, mqttPkt.json);
            }
        } else {
            mqttConnectedFlag = false;
            if (now - lastProbeMs >= MQTT_PROBE_BACKOFF_MS) {
                lastProbeMs = now;
                if (tryNonBlockingBrokerProbe(activeBrokerIp)) {
                    hasBrokerIp = true;
                    mqtt.setServer(activeBrokerIp, MQTT_PORT);
                    if (mqtt.connect("SafeMesh20-Root")) {
                        mqtt.subscribe(TOPIC_CMD);
                        mqttConnectedFlag = true;
                        Serial.print("[ROOT] mqtt connected: ");
                        Serial.println(activeBrokerIp);
                    }
                } else {
                    (void)hasBrokerIp;
                }
            }
            while (xQueueReceive(mqttTxQueue, &mqttPkt, 0) == pdTRUE) {
            }
        }

        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

void setup() {
    Serial.begin(115200);
    pinMode(PIN_BTN_ACK, INPUT_PULLUP);
    pinMode(PIN_BTN_RESET, INPUT_PULLUP);
    pinMode(PIN_BUZZER, OUTPUT);
    pinMode(PIN_LED_STATUS, OUTPUT);
    pinMode(PIN_LED_ALERT, OUTPUT);
    digitalWrite(PIN_BUZZER, LOW);
    digitalWrite(PIN_LED_STATUS, HIGH);
    digitalWrite(PIN_LED_ALERT, LOW);

    xI2CMutex = xSemaphoreCreateMutex();
    xHealthMutex = xSemaphoreCreateMutex();
    btnQueue = xQueueCreate(8, sizeof(CmdType));
    meshTxQueue = xQueueCreate(16, sizeof(MeshTxPacket));
    mqttTxQueue = xQueueCreate(24, sizeof(MqttTxPacket));

    oled.begin();
    lastIntSeenMs = millis();

    xHealthMonitorTimer = xTimerCreate("healthTmr", pdMS_TO_TICKS(2000), pdTRUE, nullptr, onHealthMonitorTimer);
    if (xHealthMonitorTimer != nullptr) xTimerStart(xHealthMonitorTimer, 0);

    xTaskCreatePinnedToCore(vTaskLocalPanel, "vPanel", 4096, nullptr, 3, nullptr, 1);
    xTaskCreatePinnedToCore(vTaskRootBridge, "vRootBridge", 8192, nullptr, 2, nullptr, 0);

    attachInterrupt(digitalPinToInterrupt(PIN_BTN_ACK), isrAckButton, FALLING);
    attachInterrupt(digitalPinToInterrupt(PIN_BTN_RESET), isrResetButton, FALLING);

    Serial.println("[ROOT] boot complete");
}

void loop() {
    vTaskDelay(pdMS_TO_TICKS(1000));
}

#include <Arduino.h>
#include <painlessMesh.h>
#include "config.h"
#include "shared_protocol.h"
#include "fusion_engine.h"
#include "actuators.h"

struct RxSensorEvent {
    MsgType type;
    TelemetryMsg tel;
    AlertMsg al;
};

struct TxPacket {
    char json[384];
};

static Scheduler userScheduler;
static painlessMesh mesh;
static EvacActuators actuators;

static FusionThresholds fusionCfg{W_GAS, C_GAS, W_TEMP, C_TEMP, SENSOR_TIMEOUT_MS, ESCALATE_MS};
static FusionEngine fusion(fusionCfg);

static SemaphoreHandle_t xFusionMutex = nullptr;
static QueueHandle_t rxSensorQueue = nullptr;
static QueueHandle_t cmdQueue = nullptr;
static QueueHandle_t txMeshQueue = nullptr;
static TimerHandle_t xEscalateTimer = nullptr;
static TimerHandle_t xRootWatchdogTimer = nullptr;

static volatile bool timerEscalated = false;
static volatile bool rootOffline = false;
static volatile bool rootWatchdogFired = false;
static bool syncRequestedOnBoot = false;
static bool syncAppliedOnBoot = false;

static bool fusionStateEquals(const FusionStateMsg& a, const FusionStateMsg& b) {
    return a.sysState == b.sysState &&
           a.zoneA == b.zoneA &&
           a.zoneB == b.zoneB &&
           a.evacDir == b.evacDir &&
           a.fan == b.fan &&
           a.servo == b.servo &&
           a.ack == b.ack &&
           a.latched == b.latched &&
           a.manualOverride == b.manualOverride &&
           a.mode == b.mode;
}

static void enqueueMeshJson(const char* json, size_t len) {
    if (len == 0 || txMeshQueue == nullptr) return;
    TxPacket pkt{};
    std::memcpy(pkt.json, json, len < sizeof(pkt.json) ? len : sizeof(pkt.json) - 1);
    if (xQueueSend(txMeshQueue, &pkt, 0) != pdTRUE) {
        TxPacket dropped{};
        xQueueReceive(txMeshQueue, &dropped, 0);
        xQueueSend(txMeshQueue, &pkt, 0);
    }
}

static void onEscalateTimer(TimerHandle_t) {
    timerEscalated = true;
}

static void onRootWatchdogTimer(TimerHandle_t) {
    rootWatchdogFired = true;
}

static void onMeshReceive(uint32_t from, String& msg) {
    (void)from;
    const char* raw = msg.c_str();
    MsgType t = peekMsgType(raw);

    if (t == MSG_TELEMETRY) {
        RxSensorEvent ev{};
        ev.type = MSG_TELEMETRY;
        if (decodeTelemetry(raw, ev.tel)) {
            xQueueSend(rxSensorQueue, &ev, 0);
        }
    } else if (t == MSG_ALERT) {
        RxSensorEvent ev{};
        ev.type = MSG_ALERT;
        if (decodeAlert(raw, ev.al)) {
            xQueueSend(rxSensorQueue, &ev, 0);
        }
    } else if (t == MSG_COMMAND) {
        CommandMsg cmd{};
        if (decodeCommand(raw, cmd)) {
            xQueueSend(cmdQueue, &cmd, 0);
        }
    } else if (t == MSG_HEARTBEAT) {
        HeartbeatMsg hb{};
        if (decodeHeartbeat(raw, hb) && std::strcmp(hb.nodeId, "ROOT") == 0) {
            if (xRootWatchdogTimer != nullptr) {
                xTimerReset(xRootWatchdogTimer, 0);
            }
            if (rootOffline) {
                rootOffline = false;
                if (xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                    fusion.setOpMode(MODE_NORMAL);
                    xSemaphoreGive(xFusionMutex);
                }
                Serial.println("[INT] root online -> MODE_NORMAL");
            }
        }
    } else if (t == MSG_SYNC_REQ) {
        SyncReqMsg req{};
        if (decodeSyncReq(raw, req) && std::strcmp(req.nodeId, NODE_ID_STR) != 0) {
            SyncSnapshotMsg snap{};
            bool hasData = false;
            if (xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                hasData = (fusion.getZone(0).lastSeenMs > 0 || fusion.getZone(1).lastSeenMs > 0 ||
                           fusion.getState().latched || fusion.getState().manualOverride);
                if (hasData) {
                    snap = fusion.buildSnapshot();
                }
                xSemaphoreGive(xFusionMutex);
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
                if (useful && xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                    fusion.applySyncSnapshot(snap, millis());
                    syncAppliedOnBoot = true;
                    xSemaphoreGive(xFusionMutex);
                    Serial.println("[INT] applied SYNC_SNAPSHOT");
                }
            }
        }
    }
}

static void vTaskFusionAndEvac(void* param) {
    (void)param;
    RxSensorEvent ev{};
    CommandMsg cmd{};
    FusionStateMsg prevSt{};
    bool hasPrev = false;
    uint32_t lastFusionTxMs = 0;

    while(1){
        bool cmdApplied = false;
        if (xQueueReceive(rxSensorQueue, &ev, pdMS_TO_TICKS(50)) == pdTRUE) {
            do {
                if (xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                    uint32_t now = millis();
                    if (ev.type == MSG_TELEMETRY) {
                        fusion.onTelemetry(ev.tel, now);
                    } else if (ev.type == MSG_ALERT) {
                        fusion.onAlert(ev.al, now);
                    }
                    xSemaphoreGive(xFusionMutex);
                }
            } while (xQueueReceive(rxSensorQueue, &ev, 0) == pdTRUE);
        }

        if (rootWatchdogFired) {
            rootWatchdogFired = false;
            rootOffline = true;
            if (xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                fusion.setOpMode(MODE_AUTONOMOUS);
                xSemaphoreGive(xFusionMutex);
            }
            Serial.println("[INT] root offline -> MODE_AUTONOMOUS");
        }

        while (xQueueReceive(cmdQueue, &cmd, 0) == pdTRUE) {
            if (xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                fusion.applyCommand(cmd.cmd, cmd.val, millis());
                if (cmd.cmd == CMD_ACK || cmd.cmd == CMD_RESET) {
                    timerEscalated = false;
                    if (xEscalateTimer != nullptr) xTimerStop(xEscalateTimer, 0);
                }
                xSemaphoreGive(xFusionMutex);
            }
            cmdApplied = true;
        }

        FusionStateMsg st{};
        bool esc = false;
        uint32_t now = millis();
        if (xSemaphoreTake(xFusionMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            fusion.tick(now);
            st = fusion.getState();
            esc = fusion.isEscalated() || timerEscalated;
            xSemaphoreGive(xFusionMutex);
        }

        bool enteringUnackedCrit = (st.sysState == STATE_CRITICAL && !st.ack) &&
                                   (!hasPrev || prevSt.sysState != STATE_CRITICAL || prevSt.ack);
        if (enteringUnackedCrit && xEscalateTimer != nullptr) {
            timerEscalated = false;
            xTimerReset(xEscalateTimer, 0);
        } else if ((st.sysState != STATE_CRITICAL || st.ack) && xEscalateTimer != nullptr) {
            timerEscalated = false;
            xTimerStop(xEscalateTimer, 0);
        }

        actuators.apply(st, esc, rootOffline, now);

        bool changed = !hasPrev || !fusionStateEquals(st, prevSt);
        if (cmdApplied || changed || (now - lastFusionTxMs >= 2000)) {
            char buf[384];
            size_t n = encodeFusionState(st, buf, sizeof(buf));
            enqueueMeshJson(buf, n);
            prevSt = st;
            hasPrev = true;
            lastFusionTxMs = now;
        }
    }
}

static void vTaskMeshNetwork(void* param) {
    (void)param;
    mesh.setDebugMsgTypes(ERROR | STARTUP | CONNECTION);
    mesh.init(MESH_PREFIX, MESH_PASSWORD, &userScheduler, MESH_PORT, WIFI_AP_STA, MESH_CHANNEL);
    mesh.setContainsRoot(true);
    mesh.onReceive(&onMeshReceive);

    TxPacket pkt{};
    uint32_t lastHbMs = 0;

    while(1){
        uint32_t now = millis();
        mesh.update();

        if (!syncRequestedOnBoot && mesh.getNodeList().size() > 0) {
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
            Serial.println("[INT] sent SYNC_REQ");
        }

        if (now - lastHbMs >= 2000) {
            HeartbeatMsg hb{};
            copyFixedStr(hb.nodeId, sizeof(hb.nodeId), NODE_ID_STR);
            copyFixedStr(hb.role, sizeof(hb.role), "INTERMEDIATE");
            hb.upMs = now;
            hb.cpuMhz = static_cast<uint16_t>(getCpuFrequencyMhz());
            char buf[192];
            size_t n = encodeHeartbeat(hb, buf, sizeof(buf));
            if (n > 0) {
                String payload(buf);
                mesh.sendBroadcast(payload);
            }
            lastHbMs = now;
        }

        while (xQueueReceive(txMeshQueue, &pkt, 0) == pdTRUE) {
            String payload(pkt.json);
            mesh.sendBroadcast(payload);
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void setup() {
    Serial.begin(115200);
    actuators.begin();

    xFusionMutex = xSemaphoreCreateMutex();
    rxSensorQueue = xQueueCreate(16, sizeof(RxSensorEvent));
    cmdQueue = xQueueCreate(8, sizeof(CommandMsg));
    txMeshQueue = xQueueCreate(16, sizeof(TxPacket));

    xEscalateTimer = xTimerCreate("escTimer", pdMS_TO_TICKS(ESCALATE_MS), pdFALSE, nullptr, onEscalateTimer);
    xRootWatchdogTimer = xTimerCreate("rootWd", pdMS_TO_TICKS(ROOT_TIMEOUT_MS), pdFALSE, nullptr, onRootWatchdogTimer);
    if (xRootWatchdogTimer != nullptr) xTimerStart(xRootWatchdogTimer, 0);

    xTaskCreatePinnedToCore(vTaskFusionAndEvac, "vFusion", 4096, nullptr, 3, nullptr, 1);
    xTaskCreatePinnedToCore(vTaskMeshNetwork, "vMeshNet", 8192, nullptr, 2, nullptr, 0);

    Serial.println("[INT] boot complete");
}

void loop() {
    vTaskDelay(pdMS_TO_TICKS(1000));
}

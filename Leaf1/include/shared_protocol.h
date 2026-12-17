#pragma once

#include <ArduinoJson.h>
#include <cstdint>
#include <cstddef>
#include <cstring>

// ==================================================================================
// Konfigurasi Mesh
// ==================================================================================

static constexpr const char* MESH_PREFIX = "SafeMesh20";
static constexpr const char* MESH_PASSWORD = "safemesh2026";
static constexpr uint16_t MESH_PORT = 5555;
static constexpr uint8_t MESH_CHANNEL = 11;

// ==================================================================================
// Konfigurasi MQTT Topic
// ==================================================================================

static constexpr const char* TOPIC_TELEMETRY = "safemesh/telemetry";
static constexpr const char* TOPIC_FUSION = "safemesh/fusion";
static constexpr const char* TOPIC_ALERT = "safemesh/alert";
static constexpr const char* TOPIC_HEALTH = "safemesh/health";
static constexpr const char* TOPIC_CMD = "safemesh/cmd";


// ==================================================================================
// Enum untuk State
// ==================================================================================

enum MsgType : uint8_t {
    MSG_UNKNOWN = 0,
    MSG_TELEMETRY,
    MSG_ALERT,
    MSG_FUSION_STATE,
    MSG_HEARTBEAT,
    MSG_COMMAND,
    MSG_SYNC_REQ,
    MSG_SYNC_SNAPSHOT
};

enum SysState : uint8_t {
    STATE_SAFE = 0,
    STATE_WARNING,
    STATE_CRITICAL
};

enum EvacDir : uint8_t {
    EVAC_NONE = 0,
    EVAC_TO_A,
    EVAC_TO_B,
    EVAC_BOTH_BLOCKED
};

enum OpMode : uint8_t {
    MODE_NORMAL = 0,
    MODE_DEGRADED,
    MODE_AUTONOMOUS,
    MODE_FALLBACK
};

enum CmdType : uint8_t {
    CMD_NONE = 0,
    CMD_ACK,
    CMD_RESET,
    CMD_OVERRIDE_FAN,
    CMD_OVERRIDE_SERVO,
    CMD_CALIBRATE_MQ
};

enum AlertReason : uint8_t {
    REASON_NONE = 0,
    REASON_PANIC,
    REASON_FLAME,
    REASON_GAS,
    REASON_GAS_TEMP,
    REASON_NODE_FAULT
};
// ==================================================================================
// Struct untuk enkapsulasi data pesan yang akan dikirim ke node lain
// ==================================================================================

struct TelemetryMsg {
    char zone[8];
    int gasRaw;
    int gasBase;
    int gasDelta;
    bool flame;
    float temp;
    float hum;
    uint16_t cpuMhz;
    bool eco;
    uint32_t seq;
};

struct AlertMsg {
    char zone[8];
    AlertReason reason;
    int gasDelta;
    bool flame;
    uint32_t seq;
};

struct FusionStateMsg {
    SysState sysState;
    SysState zoneA;
    SysState zoneB;
    EvacDir evacDir;
    bool fan;
    int servo;
    bool ack;
    bool latched;
    bool manualOverride;
    OpMode mode;
};

struct HeartbeatMsg {
    char nodeId[12];
    char role[16];
    uint32_t upMs;
    uint16_t cpuMhz;
};

struct CommandMsg {
    CmdType cmd;
    int val;
};

struct SyncReqMsg {
    char nodeId[12];
    char reason[12];
};

struct SyncSnapshotMsg {
    FusionStateMsg fusion;
    int gasBaseA;
    int gasBaseB;
};

struct HealthMsg {
    bool zoneAOnline;
    bool zoneBOnline;
    bool intOnline;
    bool rootOnline;
    OpMode mode;
    uint16_t meshNodes;
    float pdrA;
    float pdrB;
    char event[16];
    char faultNode[12];
};

struct MqttAlertMsg {
    char zone[8];
    SysState sysState;
    AlertReason reason;
    int gasDelta;
    float temp;
    float hum;
    OpMode mode;
    uint32_t seq;
};

// Helper function
inline void copyFixedStr(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

// ==================================================================================
// Translate state dari enum ke string atau sebaliknya
// ==================================================================================

// System State
inline const char* sysStateToStr(SysState s) {
    switch (s) {
        case STATE_SAFE: return "SAFE";
        case STATE_WARNING: return "WARNING";
        case STATE_CRITICAL: return "CRITICAL";
        default: return "SAFE";
    }
}

inline SysState strToSysState(const char* s) {
    if (!s) return STATE_SAFE;
    if (std::strcmp(s, "CRITICAL") == 0) return STATE_CRITICAL;
    if (std::strcmp(s, "WARNING") == 0) return STATE_WARNING;
    return STATE_SAFE;
}

// Arah evakuasi
inline const char* evacDirToStr(EvacDir d) {
    switch (d) {
        case EVAC_NONE: return "EVAC_NONE";
        case EVAC_TO_A: return "EVAC_TO_A";
        case EVAC_TO_B: return "EVAC_TO_B";
        case EVAC_BOTH_BLOCKED: return "EVAC_BOTH_BLOCKED";
        default: return "EVAC_NONE";
    }
}

inline EvacDir strToEvacDir(const char* s) {
    if (!s) return EVAC_NONE;
    if (std::strcmp(s, "EVAC_TO_A") == 0) return EVAC_TO_A;
    if (std::strcmp(s, "EVAC_TO_B") == 0) return EVAC_TO_B;
    if (std::strcmp(s, "EVAC_BOTH_BLOCKED") == 0) return EVAC_BOTH_BLOCKED;
    return EVAC_NONE;
}

// Operation Mode
inline const char* opModeToStr(OpMode m) {
    switch (m) {
        case MODE_NORMAL: return "NORMAL";
        case MODE_DEGRADED: return "DEGRADED";
        case MODE_AUTONOMOUS: return "AUTONOMOUS";
        case MODE_FALLBACK: return "FALLBACK";
        default: return "NORMAL";
    }
}

inline OpMode strToOpMode(const char* s) {
    if (!s) return MODE_NORMAL;
    if (std::strcmp(s, "DEGRADED") == 0) return MODE_DEGRADED;
    if (std::strcmp(s, "AUTONOMOUS") == 0) return MODE_AUTONOMOUS;
    if (std::strcmp(s, "FALLBACK") == 0) return MODE_FALLBACK;
    return MODE_NORMAL;
}

// Tipe Command yang diterima
inline const char* cmdTypeToStr(CmdType c) {
    switch (c) {
        case CMD_ACK: return "ACK";
        case CMD_RESET: return "RESET";
        case CMD_OVERRIDE_FAN: return "OVERRIDE_FAN";
        case CMD_OVERRIDE_SERVO: return "OVERRIDE_SERVO";
        case CMD_CALIBRATE_MQ: return "CALIBRATE_MQ";
        default: return "NONE";
    }
}

inline CmdType strToCmdType(const char* s) {
    if (!s) return CMD_NONE;
    if (std::strcmp(s, "ACK") == 0) return CMD_ACK;
    if (std::strcmp(s, "RESET") == 0) return CMD_RESET;
    if (std::strcmp(s, "OVERRIDE_FAN") == 0) return CMD_OVERRIDE_FAN;
    if (std::strcmp(s, "OVERRIDE_SERVO") == 0) return CMD_OVERRIDE_SERVO;
    if (std::strcmp(s, "CALIBRATE_MQ") == 0) return CMD_CALIBRATE_MQ;
    return CMD_NONE;
}

// Alert Reason
inline const char* alertReasonToStr(AlertReason r) {
    switch (r) {
        case REASON_PANIC: return "PANIC";
        case REASON_FLAME: return "FLAME";
        case REASON_GAS: return "GAS";
        case REASON_GAS_TEMP: return "GAS_TEMP";
        case REASON_NODE_FAULT: return "NODE_FAULT";
        default: return "NONE";
    }
}

inline AlertReason strToAlertReason(const char* s) {
    if (!s) return REASON_NONE;
    if (std::strcmp(s, "PANIC") == 0) return REASON_PANIC;
    if (std::strcmp(s, "FLAME") == 0) return REASON_FLAME;
    if (std::strcmp(s, "GAS") == 0) return REASON_GAS;
    if (std::strcmp(s, "GAS_TEMP") == 0) return REASON_GAS_TEMP;
    if (std::strcmp(s, "NODE_FAULT") == 0) return REASON_NODE_FAULT;
    return REASON_NONE;
}

// Tipe pesan yang diterima
inline const char* msgTypeToStr(MsgType t) {
    switch (t) {
        case MSG_TELEMETRY: return "TELEMETRY";
        case MSG_ALERT: return "ALERT";
        case MSG_FUSION_STATE: return "FUSION_STATE";
        case MSG_HEARTBEAT: return "HEARTBEAT";
        case MSG_COMMAND: return "COMMAND";
        case MSG_SYNC_REQ: return "SYNC_REQ";
        case MSG_SYNC_SNAPSHOT: return "SYNC_SNAPSHOT";
        default: return "UNKNOWN";
    }
}

inline MsgType strToMsgType(const char* s) {
    if (!s) return MSG_UNKNOWN;
    if (std::strcmp(s, "TELEMETRY") == 0) return MSG_TELEMETRY;
    if (std::strcmp(s, "ALERT") == 0) return MSG_ALERT;
    if (std::strcmp(s, "FUSION_STATE") == 0) return MSG_FUSION_STATE;
    if (std::strcmp(s, "HEARTBEAT") == 0) return MSG_HEARTBEAT;
    if (std::strcmp(s, "COMMAND") == 0) return MSG_COMMAND;
    if (std::strcmp(s, "SYNC_REQ") == 0) return MSG_SYNC_REQ;
    if (std::strcmp(s, "SYNC_SNAPSHOT") == 0) return MSG_SYNC_SNAPSHOT;
    return MSG_UNKNOWN;
}

// ==================================================================================
// Encode / Decode pesan JSON
// ==================================================================================

// Cek tipe pesan
inline MsgType peekMsgType(const char* json) {
    if (!json || json[0] == '\0') return MSG_UNKNOWN;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return MSG_UNKNOWN;
    return strToMsgType(doc["type"] | "");
}

inline size_t serializeDoc(const JsonDocument& doc, char* buf, size_t cap) {
    if (!buf || cap == 0) return 0;
    size_t len = measureJson(doc);
    if (len + 1 > cap) return 0;
    return serializeJson(doc, buf, cap);
}

// Pesan Telemetry
inline size_t encodeTelemetry(const TelemetryMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["type"] = msgTypeToStr(MSG_TELEMETRY);
    doc["zone"] = m.zone;
    doc["gasRaw"] = m.gasRaw;
    doc["gasBase"] = m.gasBase;
    doc["gasDelta"] = m.gasDelta;
    doc["flame"] = m.flame;
    doc["temp"] = m.temp;
    doc["hum"] = m.hum;
    doc["cpuMhz"] = m.cpuMhz;
    doc["eco"] = m.eco;
    doc["seq"] = m.seq;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeTelemetry(const char* json, TelemetryMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    const char* z = doc["zone"] | "";
    if (z[0] == '\0') return false;
    copyFixedStr(out.zone, sizeof(out.zone), z);
    out.gasRaw = doc["gasRaw"] | 0;
    out.gasBase = doc["gasBase"] | 0;
    out.gasDelta = doc["gasDelta"] | 0;
    out.flame = doc["flame"] | false;
    out.temp = doc["temp"] | 0.0f;
    out.hum = doc["hum"] | 0.0f;
    out.cpuMhz = doc["cpuMhz"] | 240;
    out.eco = doc["eco"] | false;
    out.seq = doc["seq"] | 0U;
    return true;
}

// Pesan alert
inline size_t encodeAlert(const AlertMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["type"] = msgTypeToStr(MSG_ALERT);
    doc["zone"] = m.zone;
    doc["reason"] = alertReasonToStr(m.reason);
    doc["gasDelta"] = m.gasDelta;
    doc["flame"] = m.flame;
    doc["seq"] = m.seq;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeAlert(const char* json, AlertMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    const char* z = doc["zone"] | "";
    if (z[0] == '\0') return false;
    copyFixedStr(out.zone, sizeof(out.zone), z);
    out.reason = strToAlertReason(doc["reason"] | "");
    out.gasDelta = doc["gasDelta"] | 0;
    out.flame = doc["flame"] | false;
    out.seq = doc["seq"] | 0U;
    return out.reason != REASON_NONE;
}


// Fusion
inline void writeFusionFields(JsonObject obj, const FusionStateMsg& m) {
    obj["sysState"] = sysStateToStr(m.sysState);
    obj["zoneA"] = sysStateToStr(m.zoneA);
    obj["zoneB"] = sysStateToStr(m.zoneB);
    obj["evacDir"] = evacDirToStr(m.evacDir);
    obj["fan"] = m.fan;
    obj["servo"] = m.servo;
    obj["ack"] = m.ack;
    obj["latched"] = m.latched;
    obj["manualOverride"] = m.manualOverride;
    obj["mode"] = opModeToStr(m.mode);
}

inline bool readFusionFields(JsonObjectConst obj, FusionStateMsg& out) {
    if (!obj["sysState"].is<const char*>()) return false;
    out.sysState = strToSysState(obj["sysState"] | "SAFE");
    out.zoneA = strToSysState(obj["zoneA"] | "SAFE");
    out.zoneB = strToSysState(obj["zoneB"] | "SAFE");
    out.evacDir = strToEvacDir(obj["evacDir"] | "EVAC_NONE");
    out.fan = obj["fan"] | false;
    out.servo = obj["servo"] | 0;
    out.ack = obj["ack"] | false;
    out.latched = obj["latched"] | false;
    out.manualOverride = obj["manualOverride"] | false;
    out.mode = strToOpMode(obj["mode"] | "NORMAL");
    return true;
}

inline size_t encodeFusionState(const FusionStateMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    writeFusionFields(doc.to<JsonObject>(), m);
    doc["type"] = msgTypeToStr(MSG_FUSION_STATE);
    return serializeDoc(doc, buf, cap);
}

inline bool decodeFusionState(const char* json, FusionStateMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    return readFusionFields(doc.as<JsonObjectConst>(), out);
}

// Heartbeat
inline size_t encodeHeartbeat(const HeartbeatMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["type"] = msgTypeToStr(MSG_HEARTBEAT);
    doc["nodeId"] = m.nodeId;
    doc["role"] = m.role;
    doc["upMs"] = m.upMs;
    doc["cpuMhz"] = m.cpuMhz;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeHeartbeat(const char* json, HeartbeatMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    const char* id = doc["nodeId"] | "";
    if (id[0] == '\0') return false;
    copyFixedStr(out.nodeId, sizeof(out.nodeId), id);
    copyFixedStr(out.role, sizeof(out.role), doc["role"] | "");
    out.upMs = doc["upMs"] | 0U;
    out.cpuMhz = doc["cpuMhz"] | 240;
    return true;
}

// Command
inline size_t encodeCommand(const CommandMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["type"] = msgTypeToStr(MSG_COMMAND);
    doc["cmd"] = cmdTypeToStr(m.cmd);
    doc["val"] = m.val;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeCommand(const char* json, CommandMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    CmdType c = strToCmdType(doc["cmd"] | "");
    if (c == CMD_NONE) return false;
    out.cmd = c;
    out.val = doc["val"] | 0;
    return true;
}

// Request Simkronisasi
inline size_t encodeSyncReq(const SyncReqMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["type"] = msgTypeToStr(MSG_SYNC_REQ);
    doc["nodeId"] = m.nodeId;
    doc["reason"] = m.reason;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeSyncReq(const char* json, SyncReqMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    const char* id = doc["nodeId"] | "";
    if (id[0] == '\0') return false;
    copyFixedStr(out.nodeId, sizeof(out.nodeId), id);
    copyFixedStr(out.reason, sizeof(out.reason), doc["reason"] | "");
    return true;
}

// Snapshot sinkronisasi 
inline size_t encodeSyncSnapshot(const SyncSnapshotMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["type"] = msgTypeToStr(MSG_SYNC_SNAPSHOT);
    JsonObject f = doc["fusion"].to<JsonObject>();
    writeFusionFields(f, m.fusion);
    doc["gasBaseA"] = m.gasBaseA;
    doc["gasBaseB"] = m.gasBaseB;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeSyncSnapshot(const char* json, SyncSnapshotMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    if (!doc["fusion"].is<JsonObjectConst>()) return false;
    if (!readFusionFields(doc["fusion"].as<JsonObjectConst>(), out.fusion)) return false;
    out.gasBaseA = doc["gasBaseA"] | 0;
    out.gasBaseB = doc["gasBaseB"] | 0;
    return true;
}

// Health
inline size_t encodeHealth(const HealthMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["zoneAOnline"] = m.zoneAOnline;
    doc["zoneBOnline"] = m.zoneBOnline;
    doc["intOnline"] = m.intOnline;
    doc["rootOnline"] = m.rootOnline;
    doc["mode"] = opModeToStr(m.mode);
    doc["meshNodes"] = m.meshNodes;
    doc["pdrA"] = m.pdrA;
    doc["pdrB"] = m.pdrB;
    doc["event"] = m.event;
    doc["faultNode"] = m.faultNode;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeHealth(const char* json, HealthMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    if (!doc["event"].is<const char*>()) return false;
    out.zoneAOnline = doc["zoneAOnline"] | false;
    out.zoneBOnline = doc["zoneBOnline"] | false;
    out.intOnline = doc["intOnline"] | false;
    out.rootOnline = doc["rootOnline"] | false;
    out.mode = strToOpMode(doc["mode"] | "NORMAL");
    out.meshNodes = doc["meshNodes"] | 0;
    out.pdrA = doc["pdrA"] | 0.0f;
    out.pdrB = doc["pdrB"] | 0.0f;
    copyFixedStr(out.event, sizeof(out.event), doc["event"] | "STATUS");
    copyFixedStr(out.faultNode, sizeof(out.faultNode), doc["faultNode"] | "");
    return true;
}

// MQTT Alert
inline size_t encodeMqttAlert(const MqttAlertMsg& m, char* buf, size_t cap) {
    JsonDocument doc;
    doc["zone"] = m.zone;
    doc["sysState"] = sysStateToStr(m.sysState);
    doc["reason"] = alertReasonToStr(m.reason);
    doc["gasDelta"] = m.gasDelta;
    doc["temp"] = m.temp;
    doc["hum"] = m.hum;
    doc["mode"] = opModeToStr(m.mode);
    doc["seq"] = m.seq;
    return serializeDoc(doc, buf, cap);
}

inline bool decodeMqttAlert(const char* json, MqttAlertMsg& out) {
    if (!json) return false;
    JsonDocument doc;
    if (deserializeJson(doc, json) != DeserializationError::Ok) return false;
    const char* z = doc["zone"] | "";
    if (z[0] == '\0') return false;
    copyFixedStr(out.zone, sizeof(out.zone), z);
    out.sysState = strToSysState(doc["sysState"] | "SAFE");
    out.reason = strToAlertReason(doc["reason"] | "");
    out.gasDelta = doc["gasDelta"] | 0;
    out.temp = doc["temp"] | 0.0f;
    out.hum = doc["hum"] | 0.0f;
    out.mode = strToOpMode(doc["mode"] | "NORMAL");
    out.seq = doc["seq"] | 0U;
    return out.reason != REASON_NONE;
}

#include <ArduinoJson.h>
#include <cstdint>
#include <cstddef>
#include <cstring>

static constexpr const char* MESH_PREFIX = "SafeMesh20";
static constexpr const char* MESH_PASSWORD = "safemesh2026";
static constexpr uint16_t MESH_PORT = 5555;

static constexpr const char* TOPIC_TELEMETRY = "safemesh/telemetry";
static constexpr const char* TOPIC_FUSION = "safemesh/fusion";
static constexpr const char* TOPIC_ALERT = "safemesh/alert";
static constexpr const char* TOPIC_HEALTH = "safemesh/health";
static constexpr const char* TOPIC_CMD = "safemesh/cmd";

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

inline void copyFixedStr(char* dst, size_t cap, const char* src) {
    // Masih dibikin
}

// YAYAYA belom selesai
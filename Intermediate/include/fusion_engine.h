#pragma once

#include "shared_protocol.h"
#include <cstdint>
#include <cstddef>
#include <cstring>

struct FusionThresholds {
    int wGas;
    int cGas;
    float wTemp;
    float cTemp;
    uint32_t sensorTimeoutMs;
    uint32_t escalateMs;
};

struct ZoneRuntime {
    bool online;
    bool faultReported;
    uint32_t lastSeenMs;
    int gasRaw;
    int gasBase;
    int gasDelta;
    bool flame;
    bool panic;
    float temp;
    float hum;
    uint16_t cpuMhz;
    bool eco;
    uint32_t lastSeq;
    uint32_t firstSeq;
    uint32_t rxCount;
    bool criticalLatched;
    bool hardLatched;
    bool critCooldownActive;
    uint32_t critCooldownStartMs;
    SysState state;
};

class FusionEngine {
public:
    explicit FusionEngine(const FusionThresholds& cfg)
        : cfg_(cfg),
          opMode_(MODE_NORMAL),
          ack_(false),
          overrideFanActive_(false),
          overrideFanVal_(false),
          overrideServoActive_(false),
          overrideServoDeg_(0),
          intOnline_(true),
          intFaultReported_(false),
          critStartMs_(0),
          critActiveForTimer_(false),
          escalated_(false),
          lastReason_(REASON_NONE) {
        std::memset(zones_, 0, sizeof(zones_));
        std::memset(&cachedState_, 0, sizeof(cachedState_));
        cachedState_.mode = MODE_NORMAL;
    }

    void onTelemetry(const TelemetryMsg& msg, uint32_t nowMs) {
        int idx = zoneIndex(msg.zone);
        if (idx < 0) return;
        ZoneRuntime& z = zones_[idx];
        z.online = true;
        z.faultReported = false;
        z.lastSeenMs = nowMs;
        z.gasRaw = msg.gasRaw;
        z.gasBase = msg.gasBase;
        z.gasDelta = msg.gasDelta;
        z.flame = msg.flame;
        z.temp = msg.temp;
        z.hum = msg.hum;
        z.cpuMhz = msg.cpuMhz;
        z.eco = msg.eco;
        trackSeq(z, msg.seq);

        if (msg.flame) {
            lastReason_ = REASON_FLAME;
        } else if (msg.gasDelta >= cfg_.cGas) {
            lastReason_ = REASON_GAS;
        } else if (msg.temp >= cfg_.cTemp) {
            lastReason_ = REASON_GAS_TEMP;
        }

        evaluateZoneLive(z, nowMs);
        recompute(nowMs);
    }

    void onAlert(const AlertMsg& msg, uint32_t nowMs) {
        int idx = zoneIndex(msg.zone);
        if (idx < 0) return;
        ZoneRuntime& z = zones_[idx];
        z.online = true;
        z.faultReported = false;
        z.lastSeenMs = nowMs;
        z.gasDelta = msg.gasDelta;
        z.flame = msg.flame;
        trackSeq(z, msg.seq);
        if (msg.reason == REASON_PANIC) {
            z.panic = true;
            z.hardLatched = true;
        } else if (msg.reason == REASON_FLAME || msg.flame) {
            z.hardLatched = true;
        }
        z.criticalLatched = true;
        z.critCooldownActive = false;
        z.state = STATE_CRITICAL;
        lastReason_ = msg.reason;
        recompute(nowMs);
    }

    void applyCommand(CmdType cmd, int val, uint32_t nowMs) {
        if (cmd == CMD_ACK) {
            ack_ = true;
            escalated_ = false;
            recompute(nowMs);
        } else if (cmd == CMD_RESET) {
            overrideFanActive_ = false;
            overrideServoActive_ = false;
            ack_ = false;
            escalated_ = false;
            critActiveForTimer_ = false;
            for (int i = 0; i < 2; ++i) {
                zones_[i].criticalLatched = false;
                zones_[i].hardLatched = false;
                zones_[i].critCooldownActive = false;
                zones_[i].panic = false;
                evaluateZoneLive(zones_[i], nowMs);
            }
            recompute(nowMs);
        } else if (cmd == CMD_OVERRIDE_FAN) {
            overrideFanActive_ = true;
            overrideFanVal_ = (val != 0);
            recompute(nowMs);
        } else if (cmd == CMD_OVERRIDE_SERVO) {
            overrideServoActive_ = true;
            overrideServoDeg_ = (val == 1) ? 150 : val;
            recompute(nowMs);
        }
    }

    void mirrorRemoteFusion(const FusionStateMsg& remote, uint32_t nowMs) {
        zones_[0].criticalLatched = (remote.zoneA == STATE_CRITICAL);
        zones_[1].criticalLatched = (remote.zoneB == STATE_CRITICAL);
        zones_[0].state = remote.zoneA;
        zones_[1].state = remote.zoneB;
        ack_ = remote.ack;
        if (ack_) escalated_ = false;
        if (remote.manualOverride) {
            overrideFanActive_ = true;
            overrideFanVal_ = remote.fan;
            overrideServoActive_ = true;
            overrideServoDeg_ = remote.servo;
        } else {
            overrideFanActive_ = false;
            overrideServoActive_ = false;
        }
        recompute(nowMs);
    }

    void setIntermediateOnline(bool online, uint32_t nowMs) {
        (void)nowMs;
        if (online) {
            intOnline_ = true;
            intFaultReported_ = false;
        } else {
            intOnline_ = false;
        }
    }

    void tick(uint32_t nowMs) {
        for (int i = 0; i < 2; ++i) {
            if (zones_[i].online && (nowMs - zones_[i].lastSeenMs > cfg_.sensorTimeoutMs)) {
                zones_[i].online = false;
            }
            if (zones_[i].criticalLatched && !zones_[i].hardLatched &&
                zones_[i].critCooldownActive && (nowMs - zones_[i].critCooldownStartMs >= 5000)) {
                zones_[i].criticalLatched = false;
                zones_[i].critCooldownActive = false;
                evaluateZoneLive(zones_[i], nowMs);
            }
        }
        recompute(nowMs);
        if (cachedState_.sysState == STATE_SAFE) {
            ack_ = false;
            escalated_ = false;
        }
        if (cachedState_.sysState == STATE_CRITICAL && !ack_) {
            if (!critActiveForTimer_) {
                critActiveForTimer_ = true;
                critStartMs_ = nowMs;
            } else if (nowMs - critStartMs_ >= cfg_.escalateMs) {
                escalated_ = true;
            }
        } else {
            critActiveForTimer_ = false;
            escalated_ = false;
        }
    }

    void setOpMode(OpMode mode) {
        opMode_ = mode;
        cachedState_.mode = mode;
    }

    void applySyncSnapshot(const SyncSnapshotMsg& snap, uint32_t nowMs) {
        zones_[0].gasBase = snap.gasBaseA;
        zones_[1].gasBase = snap.gasBaseB;
        zones_[0].criticalLatched = (snap.fusion.zoneA == STATE_CRITICAL);
        zones_[1].criticalLatched = (snap.fusion.zoneB == STATE_CRITICAL);
        zones_[0].state = snap.fusion.zoneA;
        zones_[1].state = snap.fusion.zoneB;
        ack_ = snap.fusion.ack;
        if (ack_) escalated_ = false;
        if (snap.fusion.manualOverride) {
            overrideFanActive_ = true;
            overrideFanVal_ = snap.fusion.fan;
            overrideServoActive_ = true;
            overrideServoDeg_ = snap.fusion.servo;
        } else {
            overrideFanActive_ = false;
            overrideServoActive_ = false;
        }
        recompute(nowMs);
    }

    FusionStateMsg getState() const {
        return cachedState_;
    }

    SyncSnapshotMsg buildSnapshot() const {
        SyncSnapshotMsg snap{};
        snap.fusion = cachedState_;
        snap.gasBaseA = zones_[0].gasBase;
        snap.gasBaseB = zones_[1].gasBase;
        return snap;
    }

    bool pollNodeFault(char* nodeOut, size_t len) {
        if (!zones_[0].online && !zones_[0].faultReported && zones_[0].lastSeenMs > 0) {
            zones_[0].faultReported = true;
            copyFixedStr(nodeOut, len, "ZONE_A");
            return true;
        }
        if (!zones_[1].online && !zones_[1].faultReported && zones_[1].lastSeenMs > 0) {
            zones_[1].faultReported = true;
            copyFixedStr(nodeOut, len, "ZONE_B");
            return true;
        }
        if (!intOnline_ && !intFaultReported_) {
            intFaultReported_ = true;
            copyFixedStr(nodeOut, len, "INT");
            return true;
        }
        return false;
    }

    bool isEscalated() const {
        return escalated_;
    }

    AlertReason getLastReason() const {
        return lastReason_;
    }

    const ZoneRuntime& getZone(int idx) const {
        return zones_[(idx == 1) ? 1 : 0];
    }

    float getZonePdr(int idx) const {
        const ZoneRuntime& z = zones_[(idx == 1) ? 1 : 0];
        if (z.rxCount == 0 || z.lastSeq < z.firstSeq) return 0.0f;
        uint32_t expected = (z.lastSeq - z.firstSeq) + 1;
        float pdr = (100.0f * static_cast<float>(z.rxCount)) / static_cast<float>(expected);
        return (pdr > 100.0f) ? 100.0f : pdr;
    }

private:
    FusionThresholds cfg_;
    ZoneRuntime zones_[2];
    OpMode opMode_;
    bool ack_;
    bool overrideFanActive_;
    bool overrideFanVal_;
    bool overrideServoActive_;
    int overrideServoDeg_;
    bool intOnline_;
    bool intFaultReported_;
    uint32_t critStartMs_;
    bool critActiveForTimer_;
    bool escalated_;
    AlertReason lastReason_;
    FusionStateMsg cachedState_;

    static int zoneIndex(const char* zone) {
        if (!zone) return -1;
        if (std::strcmp(zone, "ZONE_A") == 0) return 0;
        if (std::strcmp(zone, "ZONE_B") == 0) return 1;
        return -1;
    }

    static void trackSeq(ZoneRuntime& z, uint32_t seq) {
        if (seq == 0) return;
        if (z.rxCount == 0 || seq < z.lastSeq) {
            z.firstSeq = seq;
            z.rxCount = 1;
        } else if (seq > z.lastSeq) {
            z.rxCount++;
        }
        z.lastSeq = seq;
    }

    void evaluateZoneLive(ZoneRuntime& z, uint32_t nowMs) {
        if (z.flame || z.panic) {
            z.hardLatched = true;
        }
        bool critLive = z.flame || z.panic || z.hardLatched || (z.gasDelta >= cfg_.cGas) || (z.temp >= cfg_.cTemp);
        if (critLive) {
            z.criticalLatched = true;
            z.critCooldownActive = false;
            z.state = STATE_CRITICAL;
        } else if (z.criticalLatched) {
            if (!z.critCooldownActive) {
                z.critCooldownActive = true;
                z.critCooldownStartMs = nowMs;
            }
            z.state = STATE_CRITICAL;
        } else if (z.gasDelta >= cfg_.wGas || z.temp >= cfg_.wTemp) {
            z.state = STATE_WARNING;
        } else {
            z.state = STATE_SAFE;
        }
    }

    void recompute(uint32_t nowMs) {
        (void)nowMs;
        SysState sA = zones_[0].state;
        SysState sB = zones_[1].state;
        SysState sys = (sA > sB) ? sA : sB;

        EvacDir dir = EVAC_NONE;
        if (sA == STATE_CRITICAL && sB == STATE_CRITICAL) {
            dir = EVAC_BOTH_BLOCKED;
        } else if (sA == STATE_CRITICAL) {
            dir = EVAC_TO_B;
        } else if (sB == STATE_CRITICAL) {
            dir = EVAC_TO_A;
        }

        cachedState_.sysState = sys;
        cachedState_.zoneA = sA;
        cachedState_.zoneB = sB;
        cachedState_.evacDir = dir;
        cachedState_.fan = overrideFanActive_ ? overrideFanVal_ : (sys == STATE_CRITICAL);
        cachedState_.servo = overrideServoActive_ ? overrideServoDeg_ : (sys != STATE_SAFE ? 150 : 0);
        cachedState_.ack = ack_;
        cachedState_.latched = zones_[0].criticalLatched || zones_[1].criticalLatched;
        cachedState_.manualOverride = overrideFanActive_ || overrideServoActive_;
        cachedState_.mode = opMode_;
    }
};

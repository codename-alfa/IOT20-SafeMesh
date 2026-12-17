#pragma once

#include "shared_protocol.h"
#include <cstdint>
#include <cstring>

// ==================================================================================
// Konfigurasi Sensor dan Sistem
// ==================================================================================
struct SensorConfig {
    const char* zoneId;
    int wGas;
    int cGas;
    float wTemp;
    float cTemp;
    uint32_t ecoIntervalMs;
    uint32_t emergIntervalMs;
    uint32_t calibDurationMs;
    uint32_t ecoCooldownMs;
    uint32_t intTimeoutMs;
};

// ==================================================================================
// Output status lokal, daya, dan transmisi sensor
// ==================================================================================
struct SensorOutputs {
    uint16_t targetCpuMhz;
    bool wifiSleep;
    bool buzzerOn;
    bool ledGreen;
    bool ledRed;
    uint32_t txIntervalMs;
    OpMode opMode;
    bool ecoMode;
    SysState state;
    bool calibrating;
};

// ==================================================================================
// Logic inti node sensor (state, kalibrasi, power, & telemetri)
// ==================================================================================
class SensorLogic {
public:
    explicit SensorLogic(const SensorConfig& cfg)
        : cfg_(cfg),
          gasBaseline_(1000),
          gasRaw_(0),
          gasDelta_(0),
          flame_(false),
          temp_(28.0f),
          hum_(50.0f),
          calibrating_(false),
          calibStartMs_(0),
          calibSum_(0),
          calibCount_(0),
          criticalLatched_(false),
          hardLatched_(false),
          warningActive_(false),
          ackMuted_(false),
          ecoMode_(true),
          cooldownActive_(false),
          cooldownStartMs_(0),
          hasIntHeartbeat_(false),
          lastIntHeartbeatMs_(0),
          opMode_(MODE_NORMAL),
          pendingAlert_(false),
          seq_(0),
          synced_(false) {
        std::memset(&pendingAlertMsg_, 0, sizeof(pendingAlertMsg_));
    }

    // ==================================================================================
    // Mulai fase kalibrasi baseline MQ-2
    // ==================================================================================
    void startCalibration(uint32_t nowMs) {
        calibrating_ = true;
        calibStartMs_ = nowMs;
        calibSum_ = 0;
        calibCount_ = 0;
    }

    // ==================================================================================
    // Proses pembacaan sensor berkala dan evaluasi state (SAFE/WARNING/CRITICAL)
    // ==================================================================================
    void feedReading(int mq2AvgRaw, bool flameActive, float temp, float hum, uint32_t nowMs) {
        gasRaw_ = mq2AvgRaw;
        flame_ = flameActive;
        temp_ = temp;
        hum_ = hum;

        if (calibrating_) {
            calibSum_ += mq2AvgRaw;
            calibCount_++;
            gasDelta_ = 0;
            if (nowMs - calibStartMs_ >= cfg_.calibDurationMs) {
                if (calibCount_ > 0) {
                    gasBaseline_ = static_cast<int>(calibSum_ / calibCount_);
                }
                calibrating_ = false;
            }
        } else {
            gasDelta_ = (mq2AvgRaw > gasBaseline_) ? (mq2AvgRaw - gasBaseline_) : 0;
        }

        if (flameActive) {
            hardLatched_ = true;
        }
        bool gasCrit = !calibrating_ && ((gasDelta_ >= cfg_.cGas) || (temp_ >= cfg_.cTemp));
        bool critNow = flameActive || gasCrit || hardLatched_;
        bool warnNow = !calibrating_ && !critNow && ((gasDelta_ >= cfg_.wGas) || (temp_ >= cfg_.wTemp));

        if (critNow) {
            if (!criticalLatched_) {
                AlertReason r = REASON_GAS;
                if (flameActive) r = REASON_FLAME;
                else if (hardLatched_) r = REASON_PANIC;
                else if (temp_ >= cfg_.cTemp) r = REASON_GAS_TEMP;
                queueAlert(r);
            }
            criticalLatched_ = true;
            warningActive_ = false;
            ecoMode_ = false;
            cooldownActive_ = false;
        } else if (criticalLatched_) {
            warningActive_ = warnNow;
            ecoMode_ = false;
            if (!cooldownActive_) {
                cooldownActive_ = true;
                cooldownStartMs_ = nowMs;
            }
        } else if (warnNow) {
            warningActive_ = true;
            ecoMode_ = false;
            cooldownActive_ = false;
        } else {
            warningActive_ = false;
            if (!ecoMode_ && !cooldownActive_) {
                cooldownActive_ = true;
                cooldownStartMs_ = nowMs;
            }
        }
    }

    // ==================================================================================
    // Trigger emergency dari ISR panic button
    // ==================================================================================
    void onPanicTrigger(uint32_t nowMs) {
        (void)nowMs;
        hardLatched_ = true;
        criticalLatched_ = true;
        ackMuted_ = false;
        ecoMode_ = false;
        cooldownActive_ = false;
        queueAlert(REASON_PANIC);
    }

    // ==================================================================================
    // Trigger emergency dari ISR sensor api
    // ==================================================================================
    void onFlameTrigger(uint32_t nowMs) {
        (void)nowMs;
        flame_ = true;
        criticalLatched_ = true;
        ackMuted_ = false;
        ecoMode_ = false;
        cooldownActive_ = false;
        queueAlert(REASON_FLAME);
    }

    // ==================================================================================
    // Catat heartbeat dari node intermediate (kembali ke MODE_NORMAL)
    // ==================================================================================
    void onIntHeartbeat(uint32_t nowMs) {
        hasIntHeartbeat_ = true;
        lastIntHeartbeatMs_ = nowMs;
        opMode_ = MODE_NORMAL;
    }

    // ==================================================================================
    // Apply perintah ACK, RESET, atau CALIBRATE_MQ dari mesh
    // ==================================================================================
    void applyCommand(CmdType cmd, uint32_t nowMs) {
        if (cmd == CMD_ACK) {
            ackMuted_ = true;
        } else if (cmd == CMD_RESET) {
            bool gasCrit = !calibrating_ &&
                           ((gasDelta_ >= cfg_.cGas) || (gasDelta_ >= cfg_.wGas && temp_ >= cfg_.cTemp));
            if (flame_ || gasCrit) {
                criticalLatched_ = true;
                ecoMode_ = false;
                cooldownActive_ = false;
                return;
            }
            criticalLatched_ = false;
            ackMuted_ = false;
            if (!warningActive_ && !ecoMode_) {
                cooldownActive_ = true;
                cooldownStartMs_ = nowMs;
            }
        } else if (cmd == CMD_CALIBRATE_MQ) {
            startCalibration(nowMs);
        }
    }

    // ==================================================================================
    // Update timer (kalibrasi, eco cooldown, & timeout intermediate)
    // ==================================================================================
    void tick(uint32_t nowMs) {
        if (calibrating_ && (nowMs - calibStartMs_ >= cfg_.calibDurationMs)) {
            if (calibCount_ > 0) {
                gasBaseline_ = static_cast<int>(calibSum_ / calibCount_);
            }
            calibrating_ = false;
        }
        if (cooldownActive_ && !hardLatched_) {
            if (nowMs - cooldownStartMs_ >= cfg_.ecoCooldownMs) {
                criticalLatched_ = false;
                ackMuted_ = false;
                if (!warningActive_) {
                    ecoMode_ = true;
                }
                cooldownActive_ = false;
            }
        }
        if (hasIntHeartbeat_ && (nowMs - lastIntHeartbeatMs_ > cfg_.intTimeoutMs)) {
            opMode_ = MODE_DEGRADED;
        }
    }

    // ==================================================================================
    // Getter status kalibrasi, baseline, dan sinkronisasi
    // ==================================================================================
    int getGasBaseline() const { return gasBaseline_; }
    int getGasDelta() const { return gasDelta_; }
    bool isCalibrating() const { return calibrating_; }
    bool isSynced() const { return synced_; }

    // ==================================================================================
    // Apply snapshot state dari mesh saat node baru menyala/terhubung ulang
    // ==================================================================================
    bool applySyncSnapshot(const SyncSnapshotMsg& snap, uint32_t nowMs) {
        (void)nowMs;
        bool isB = (std::strcmp(cfg_.zoneId, "ZONE_B") == 0);
        int snapBase = isB ? snap.gasBaseB : snap.gasBaseA;
        SysState snapState = isB ? snap.fusion.zoneB : snap.fusion.zoneA;
        bool stoppedCalib = false;
        if (snapBase > 0 && calibrating_) {
            gasBaseline_ = snapBase;
            calibrating_ = false;
            stoppedCalib = true;
        }
        if (snapState == STATE_CRITICAL) {
            criticalLatched_ = true;
            ecoMode_ = false;
            cooldownActive_ = false;
        }
        ackMuted_ = snap.fusion.ack;
        synced_ = true;
        return stoppedCalib;
    }

    // ==================================================================================
    // Ambil paket alert darurat yang menunggu dikirim
    // ==================================================================================
    bool hasPendingAlert(AlertMsg& out) {
        if (!pendingAlert_) return false;
        out = pendingAlertMsg_;
        pendingAlert_ = false;
        return true;
    }

    // ==================================================================================
    // Buat paket telemetri secara berkala
    // ==================================================================================
    TelemetryMsg buildTelemetry() {
        TelemetryMsg m{};
        copyFixedStr(m.zone, sizeof(m.zone), cfg_.zoneId);
        m.gasRaw = gasRaw_;
        m.gasBase = gasBaseline_;
        m.gasDelta = gasDelta_;
        m.flame = flame_;
        m.temp = temp_;
        m.hum = hum_;
        m.cpuMhz = ecoMode_ ? 80 : 240;
        m.eco = ecoMode_;
        m.seq = ++seq_;
        return m;
    }

    // ==================================================================================
    // Ambil ringkasan output aktuator, daya CPU, dan interval kirim
    // ==================================================================================
    SensorOutputs getOutputs() const {
        SensorOutputs out{};
        out.targetCpuMhz = ecoMode_ ? 80 : 240;
        out.wifiSleep = ecoMode_;
        out.buzzerOn = criticalLatched_ && !ackMuted_;
        out.ledGreen = !criticalLatched_ && !warningActive_;
        out.ledRed = criticalLatched_ || warningActive_;
        out.txIntervalMs = ecoMode_ ? cfg_.ecoIntervalMs : cfg_.emergIntervalMs;
        out.opMode = opMode_;
        out.ecoMode = ecoMode_;
        out.state = criticalLatched_ ? STATE_CRITICAL : (warningActive_ ? STATE_WARNING : STATE_SAFE);
        out.calibrating = calibrating_;
        return out;
    }
    
    // ==================================================================================
    // Private attribute kelas
    // ==================================================================================
    private:
        SensorConfig cfg_;
        int gasBaseline_;
        int gasRaw_;
        int gasDelta_;
        bool flame_;
        float temp_;
        float hum_;
        bool calibrating_;
        uint32_t calibStartMs_;
        int64_t calibSum_;
        uint32_t calibCount_;
        bool criticalLatched_;
        bool hardLatched_;
        bool warningActive_;
        bool ackMuted_;
        bool ecoMode_;
        bool cooldownActive_;
        uint32_t cooldownStartMs_;
        bool hasIntHeartbeat_;
        uint32_t lastIntHeartbeatMs_;
        OpMode opMode_;
        bool pendingAlert_;
        AlertMsg pendingAlertMsg_;
        uint32_t seq_;
        bool synced_;

    // ==================================================================================
    // Daftarkan pesan alert darurat ke queue dengan sequence number baru
    // ==================================================================================
    void queueAlert(AlertReason reason) {
        copyFixedStr(pendingAlertMsg_.zone, sizeof(pendingAlertMsg_.zone), cfg_.zoneId);
        pendingAlertMsg_.reason = reason;
        pendingAlertMsg_.gasDelta = gasDelta_;
        pendingAlertMsg_.flame = flame_;
        pendingAlertMsg_.seq = ++seq_;
        pendingAlert_ = true;
    }
};

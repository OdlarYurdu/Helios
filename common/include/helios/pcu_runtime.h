// HELIOS 1 — the PCU main loop without any hardware: link protocol,
// heartbeat watch, sequencer and SD logging glued together.
//
// The Teensy firmware feeds it UDP datagrams and a fresh Snapshot every
// millisecond; the host tests feed it the plant model. So the heartbeat-loss
// abort, the command/ack path and the logging are tested on the PC with the
// same code that flies on the pad.
//
// Link rules (docs/PROTOCOL.md):
//   - commands and heartbeats arrive on UDP 5005; bad packets are dropped silently
//   - a command datagram repeated by the network (same sender, sequence
//     number, command and argument within 2 s) gets the same ack again and is
//     not run twice; ABORT always runs
//   - telemetry and events go to the address of the last valid heartbeat or
//     command, UDP 5006; an ack goes to the sender of its command
//   - one console owns a test: the one whose ARM was accepted. From ARMED to
//     PURGE another address's heartbeats are ignored (they do not keep the
//     link alive), its commands are refused (AckResult::NotOwner) and only its
//     ABORT runs. In SAFING and SAFE the lock is off: a backup laptop can take
//     over after an abort and send SAFE. One SD text record per stranger and lock.
//   - replay guard: ARM, PRESSURIZE, FIRE, SET STAGE and an output ON must
//     carry the command token of the PCU's latest Telemetry or Ack; it changes
//     with every command run, so an old datagram is refused
//     (AckResult::StaleToken). ABORT, HOLD, SAFE and an output OFF need none.
//   - no heartbeat for cfg.heartbeatTimeoutMs (250 ms) -> the Sequencer aborts
//     (the abort logic itself is the Sequencer's, not changed here)
//
// Plain C++17, no heap, no Qt.
#pragma once

#include <cstddef>
#include <cstdint>

#include "helios/protocol.h"
#include "helios/sdlog.h"
#include "helios/sequencer.h"

namespace helios {

// Sends one UDP datagram to the ground station (port kGroundPort).
// ip: IPv4 as four bytes a.b.c.d packed a | b<<8 | c<<16 | d<<24.
class PacketSink {
public:
    virtual bool send(const uint8_t* data, size_t len, uint32_t ip) = 0;

protected:
    ~PacketSink() = default;
};

// Optional hooks, for diagnostics and tests. All no-ops by default.
class PcuObserver {
public:
    virtual void onCommand(const Command& c, AckResult result, uint32_t nowMs) {
        (void)c;
        (void)result;
        (void)nowMs;
    }
    virtual void onEvent(const Event& e, uint32_t nowMs) {
        (void)e;
        (void)nowMs;
    }

protected:
    ~PcuObserver() = default;
};

struct PcuRuntimeConfig {
    uint32_t telemetryPeriodMs = 20;     // 50 Hz to the ground station
    uint32_t safeLogPeriodMs = 20;       // SD log rate while SAFE (saves card space)
    uint32_t fullRateHoldMs = 10000;     // keep 1 kHz logging this long after returning to SAFE
    uint32_t linkStatsPeriodMs = 1000;   // Link record in the log
    uint32_t limitsPagePeriodMs = 100;   // one MsgType::Limits page to the ground station
    uint32_t limitsLogPeriodMs = 60000;  // all Limits pages again in the log (and at boot, and on a change)
};

class PcuRuntime {
public:
    // log may be nullptr (no SD card): the PCU still runs, telemetry still goes out.
    PcuRuntime(Sequencer& seq, PacketSink& sink, LogWriter* log,
               const PcuRuntimeConfig& cfg = PcuRuntimeConfig{});

    // One UDP datagram received on kPcuPort. Same clock as tick().
    void onDatagram(const uint8_t* data, size_t len, uint32_t fromIp, uint32_t nowMs, uint32_t nowUs);

    // Once per millisecond with the fresh sensor snapshot.
    void tick(uint32_t nowMs, uint32_t nowUs, const Snapshot& s);

    void setObserver(PcuObserver* o) { observer_ = o; }
    // SD log state (the firmware updates it every tick: a card can fail
    // mid-run): the SdOk telemetry flag, and the sequencer's SD rule
    // (Sequencer::setSdLogOk: no ARM without it, cold abort before ignition).
    // Until the firmware says so there is no log.
    void setSdOk(bool ok) {
        sdOk_ = ok;
        seq_.setSdLogOk(ok);
    }
    // Actuator health for the telemetry and the log (act:: bits, VESC fault
    // codes). The firmware updates it every tick. The act:: bits are only
    // shown, except VESC offline; the VESC fault codes and offline bits also
    // go to the sequencer (Sequencer::setVescFault, setVescOffline: FIRE
    // blocked, abort from TERMINAL on).
    void setActuatorHealth(uint16_t bits, uint8_t vescFault1, uint8_t vescFault2) {
        actHealth_ = bits;
        vescFault_[0] = vescFault1;
        vescFault_[1] = vescFault2;
        seq_.setVescFault(vescFault1, vescFault2);
        seq_.setVescOffline((bits & act::Vesc1Offline) != 0, (bits & act::Vesc2Offline) != 0);
    }

    bool heartbeatOk(uint32_t nowMs) const;
    bool hasGround() const { return hasGround_; }
    uint32_t groundIp() const { return groundIp_; }
    const LogLink& linkStats() const { return stats_; }  // totals since boot
    // Command datagrams the network repeated: answered again, not run again.
    uint32_t duplicateCommands() const { return duplicates_; }
    static constexpr uint32_t kDuplicateWindowMs = 2000;
    // Heartbeats and commands from a console that does not own the test
    // (see "Link rules" above): heartbeats ignored, commands refused, ABORT run.
    uint32_t foreignPackets() const { return foreign_; }
    // ARMED .. PURGE with an owner: only ownerIp() keeps the link alive and commands.
    bool locked() const;
    uint32_t ownerIp() const { return ownerIp_; }
    // Replay guard (see "Link rules"). The firmware seeds it once at boot
    // with something different every boot, so a datagram recorded before a
    // restart does not match either.
    void seedCommandToken(uint32_t seed);
    uint32_t commandToken() const { return token_; }
    uint32_t staleCommands() const { return stale_; }  // refused as old, since boot
    static constexpr uint32_t kDefaultTokenSeed = 0x48454C31u;  // "HEL1"

private:
    template <typename Encode>
    void send(uint32_t nowMs, Encode encode) { sendTo(groundIp_, nowMs, encode); }
    template <typename Encode>
    void sendTo(uint32_t ip, uint32_t nowMs, Encode encode);
    void noteForeign(uint32_t ip, uint32_t nowUs);
    void rotateToken();
    void logCommand(uint32_t nowUs, uint32_t seq, uint32_t fromIp, const Command& c, AckResult r);
    void fill(Telemetry& t) const;
    void sendTelemetry(uint32_t nowMs);
    void sendLimits(uint32_t nowMs, uint32_t nowUs);
    bool logThisTick(uint32_t nowMs) const;

    Sequencer& seq_;
    PacketSink& sink_;
    LogWriter* log_;
    PcuRuntimeConfig cfg_;
    PcuObserver* observer_ = nullptr;
    bool sdOk_ = false;
    uint16_t actHealth_ = 0;
    uint8_t vescFault_[2] = {0, 0};

    Snapshot snap_;

    bool hasGround_ = false;
    uint32_t groundIp_ = 0;
    bool heardHeartbeat_ = false;
    uint32_t lastHeartbeatMs_ = 0;
    uint32_t txSeq_ = 0;

    uint32_t lastTelemetryMs_ = 0;
    bool sentTelemetry_ = false;
    uint32_t lastLogMs_ = 0;
    bool loggedOnce_ = false;
    uint32_t lastNotSafeMs_ = 0;
    bool everNotSafe_ = false;
    uint32_t lastStatsMs_ = 0;
    bool statsStarted_ = false;  // lastStatsMs_ set by the first tick
    uint32_t lastLimitsPageMs_ = 0;
    bool sentLimitsPage_ = false;
    uint8_t nextLimitsPage_ = 0;
    uint32_t lastLimitsLogMs_ = 0;
    bool loggedLimits_ = false;
    LimitsInfo loggedLimitsInfo_;

    // Last command run, to spot a datagram the network repeated.
    bool haveLastCmd_ = false;
    uint32_t lastCmdIp_ = 0;
    uint32_t lastCmdSeq_ = 0;
    Command lastCmd_;
    AckResult lastCmdResult_ = AckResult::Ok;
    uint32_t lastCmdMs_ = 0;
    uint32_t duplicates_ = 0;
    uint32_t foreign_ = 0;

    // The console that ARMED (see locked()), and the strangers already named
    // in the log during this lock.
    uint32_t token_ = kDefaultTokenSeed;
    uint32_t stale_ = 0;

    bool haveOwner_ = false;
    uint32_t ownerIp_ = 0;
    static constexpr uint8_t kMaxNoted = 4;
    uint32_t noted_[kMaxNoted] = {};
    uint8_t notedCount_ = 0;

    LogLink stats_;
    uint32_t gapSinceStats_ = 0;
};

}  // namespace helios

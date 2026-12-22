// HELIOS 1 — test sequencer and abort logic (safety layers L1–L3).
//
// Runs 1000 times a second. Each step:
//   sensors -> switch and link checks -> redlines -> state machine -> outputs
//
// The hard-wired layers (watchdog L4, E-stop L5, passive design L6) work
// without this code; see HEL1-ELEC-002 §6.6.
//
// Plain C++17, no heap, no Qt: the tests and the Teensy run the same code.
#pragma once

#include <cstdint>

#include "helios/channels.h"
#include "helios/config.h"
#include "helios/limits.h"
#include "helios/protocol.h"
#include "helios/redlines.h"
#include "helios/types.h"

namespace helios {

// One sample of everything the PCU reads.
struct Snapshot {
    float value[kChannelCount] = {};
    uint8_t status[kChannelCount] = {};
    uint16_t inputs = 0;  // bit per in::
};

class Sequencer {
public:
    // A SAFE check-out output (SetOutput) switches itself off this long after
    // its last ON command, in case it is forgotten (EventCode::ManualOff).
    static constexpr uint32_t kManualMaxMs = 60000;

    // Built-in redlines with these timings (tests). ARM allowed.
    explicit Sequencer(const SequencerConfig& cfg = SequencerConfig{});
    // Limits from the SD card file (or the built-in ones marked unusable).
    explicit Sequencer(const Limits& limits);

    // Replaces timings, set points and redlines. Only in SAFE: returns false
    // (and changes nothing) in any other state. If limits.info is not ok(),
    // ARM is refused with AckResult::NoLimits until good limits are set.
    bool setLimits(const Limits& limits);
    const LimitsInfo& limitsInfo() const { return limitsInfo_; }
    const Redline* redlines() const { return redlines_; }
    uint8_t redlineCount() const { return redlineCount_; }
    // Copy of the limits in use (owner texts point into kRedlines).
    Limits limits() const;
    // A channel whose abort limit the limits file switched off.
    bool channelBypassed(uint8_t c) const { return c < kChannelCount && bypassed_[c]; }
    bool anyBypassed() const { return anyBypassed_; }

    // Call once per millisecond. heartbeatOk = a ground-station heartbeat
    // arrived within cfg.heartbeatTimeoutMs.
    void step(uint32_t nowMs, const Snapshot& s, bool heartbeatOk);

    // Before step(), on the raw snapshot from the sensors (PcuRuntime does
    // it): gauge sensors on bar(a) channels get ambient.bar_a added (and
    // absolute sensors on gauge channels lose it), and the calculated FT-14
    // is filled in. Telemetry and the log carry the result.
    void condition(Snapshot& s, uint32_t nowMs);
    // LOX flow from the LT-06 fall over ft14.check_window_ms [L/s] (0 until known).
    float ft14LevelLps() const { return ft14LevelLps_; }

    // Operator command from the ground station.
    AckResult command(const Command& c, uint32_t nowMs, const Snapshot& s);

    // The PCU's output stage (A20: I2C expander, DO_EN) works. false: every
    // output is already off in hardware, K1/K2 included, so the sequencer
    // aborts (a hot abort still stops the pumps over CAN), takes a closed
    // contactor for dropped out (its pump is released, and it is not asked
    // for again before SAFE, so A20 coming back cannot close it without the
    // pre-charge) and refuses ARM until it is back.
    void setOutputStageOk(bool ok, uint32_t nowMs);
    bool outputStageOk() const { return outputStageOk_; }

    // The PCU's input stage (A21) answers. false: every input reads as off,
    // but A21 losing them switched nothing off (A21 runs from 24V_AUX and +5V,
    // not from behind the E-stop). The switch watch still aborts (an unknown
    // E-stop chain is an open one), but the contactors are not taken for
    // dropped out and the pumps ramp down into their battery instead of being
    // released. A cut the PCU saw before A21 was lost still counts: a
    // released pump stays released until SAFE.
    void setInputStageOk(bool ok) { inputStageOk_ = ok; }
    bool inputStageOk() const { return inputStageOk_; }

    // The SD log is being written (the firmware tells PcuRuntime every
    // tick). Without it ARM is refused (AckResult::NoLog); lost in ARMED ..
    // TERMINAL it is a cold abort (AbortReason::SdLogLost), nothing has
    // burned yet; lost from IGNITION on, the burn goes on: a hot abort is a
    // transient of its own and the console still records 50 Hz. The console
    // shows the SdOk flag and the go/no-go check either way.
    void setSdLogOk(bool ok) { sdLogOk_ = ok; }
    bool sdLogOk() const { return sdLogOk_; }

    // VESC fault codes (mc_fault_code, 0 = none) of the LOX (PU1) and fuel
    // (PU2) pump controllers; the firmware tells PcuRuntime every tick. A
    // fault keeps FIRE blocked (check::VescOk); from TERMINAL on it aborts
    // (AbortReason::VescFault): cold in TERMINAL and IGNITION, where the mains
    // have not opened, hot in START and MAINSTAGE. Before TERMINAL it is only
    // shown: the motors do not turn yet. kVescFaultUnknown (the VESC does not
    // answer the fault poll) blocks and aborts before ignition only: it does
    // not stop a burn that runs.
    void setVescFault(uint8_t lox, uint8_t fuel) {
        vescFault_[0] = lox;
        vescFault_[1] = fuel;
    }
    // A pump controller that sends no STATUS frame (act::Vesc1Offline,
    // Vesc2Offline: 100 ms on CAN1) counts as a fault: FIRE blocked, abort
    // (AbortReason::VescFault) from TERMINAL on. A VESC that hears nothing
    // releases its motor after its own 100 ms timeout, so a count started
    // without it would open the mains onto pumps that never turn. Before
    // the pre-charge the VESCs are unpowered and offline: only shown.
    void setVescOffline(bool lox, bool fuel) {
        vescOffline_[0] = lox;
        vescOffline_[1] = fuel;
    }
    bool vescOk() const { return !vescBad(0) && !vescBad(1); }

    // K1 or K2 reads closed (aux contact) while the PCU holds it open, for
    // longer than precharge.contactor_confirm_ms: welded, or its aux contact
    // stuck. The battery is then on the pump controller in SAFE. ARM is
    // refused while an aux contact reads closed, and a pre-charge onto a
    // contactor that is already closed aborts (AbortReason::ContactorFailed).
    bool contactorStuck(int i) const { return stuckMs_[i & 1] >= cfg_.contactorConfirmMs; }

    // A tank pressure above its high limit (PT-04, PT-07), or no healthy
    // sensor left to see it, in a burn, in SHUTDOWN or in PURGE: He valve V1
    // closes at once and both vents open as soon as the mains are closed
    // (stop.fuel_main_lag_ms), through SHUTDOWN and PURGE. Blind, more helium
    // into a closed tank is the worse mistake; the vents open in SAFING a few
    // seconds later anyway. Before ignition the abort goes straight to
    // SAFING, which does the same.
    bool tankVent() const { return tankVent_; }

    State state() const { return state_; }
    uint16_t outputs() const { return outputs_; }
    float pumpCommandKrpm(int pump) const { return pump_[pump & 1]; }
    // TVC servo angle command (PWM on the Teensy). 0 in SAFE (servos unpowered).
    float tvcCommandDeg(int servo) const { return state_ == State::Safe ? 0.0f : cfg_.tvcHoldDeg[servo & 1]; }
    int32_t tMs() const { return tMs_; }
    bool countdownActive() const { return countdown_; }
    AbortReason abortReason() const { return abortReason_; }
    uint8_t abortChannel() const { return abortChannel_; }
    uint8_t stageSeconds() const { return stageSeconds_; }
    uint16_t checks() const { return checks_; }
    // Redundant sensors that disagree (vote.warn_ms): any group, and a bit per group.
    bool pairWarning() const { return groupWarn_ != 0; }
    uint32_t groupWarnings() const { return groupWarn_; }
    const VoteTolerance& voteTolerance() const { return voteTol_; }
    bool prechargeDone() const { return precharge_[0].done && precharge_[1].done; }
    const SequencerConfig& config() const { return cfg_; }

    // Copies the state fields into a telemetry packet (not the sensor values).
    void fillTelemetry(Telemetry& t) const;

    // Events for the ground station, oldest first.
    bool popEvent(Event& e);

private:
    struct Precharge {
        uint8_t phase = 0;  // 0 idle, 1 KP on, 2 K+KP on, 3 K on, 4 failed
        uint32_t since = 0;
        uint32_t kOnAt = 0;
        bool done = false;     // aux contact confirmed the contactor closed
        bool auxLost = false;  // aux open since auxLostAt (after done)
        uint32_t auxLostAt = 0;
        bool auxDead = false;  // aux open but the battery current flows: K is closed, its aux circuit failed
    };
    // Battery current (IT-36) that only a closed contactor can carry.
    static constexpr float kContactorCarriesA = 20.0f;

    void enter(State s, uint32_t now);
    void abort(AbortReason r, uint8_t channel, uint32_t now);
    void watchSensors(const Snapshot& s);
    void watchSwitches(const Snapshot& s, uint32_t now);
    void watchRedlines(const Snapshot& s, uint32_t now);
    void watchStuckContactors(const Snapshot& s);
    void runPrecharge(const Snapshot& s, uint32_t now);
    void runState(const Snapshot& s, uint32_t now);
    uint16_t computeChecks(const Snapshot& s, bool heartbeatOk) const;
    bool tanksInBand(const Snapshot& s) const;
    bool loxChilled(const Snapshot& s) const;
    bool pumpsStopped(const Snapshot& s) const;
    bool tvcInPosition(const Snapshot& s) const;
    void push(EventCode code, uint8_t channel, uint16_t arg, float value);
    void reportBypass();

    SequencerConfig cfg_;
    VoteTolerance voteTol_;  // of cfg_ and chan_
    Redline redlines_[kMaxRedlines] = {};
    uint8_t redlineCount_ = 0;
    // Sensor ranges and nominal bands: not used here, kept so that limits()
    // gives the ground station and the log the whole file.
    ChannelSetup chan_[kChannelCount] = {};
    bool bypassed_[kChannelCount] = {};
    bool anyBypassed_ = false;
    LimitsInfo limitsInfo_;
    State state_ = State::Safe;
    uint32_t enteredAt_ = 0;
    uint32_t now_ = 0;
    // Time since the previous step [ms], 1 .. kMaxStepMs: the redline
    // persistence and the vote warning count milliseconds, not steps, so a
    // late loop pass (an SD write, a slow bus) does not stretch an abort time.
    static constexpr uint32_t kMaxStepMs = 100;
    uint32_t stepMs_ = 1;
    uint32_t lastStepMs_ = 0;
    bool stepped_ = false;
    // millis() at T0. Unsigned, like the clock: T-/T+ is the modular
    // difference (sinceT0), right across the 2^31 and 2^32 ms wraps.
    uint32_t t0_ = 0;
    int32_t sinceT0(uint32_t nowMs) const;
    int32_t tMs_ = 0;
    bool countdown_ = false;

    uint16_t outputs_ = 0;
    // SAFE check-out outputs the operator switched on (SetOutput). Off on
    // ABORT, on heartbeat loss, and kManualMaxMs after the last ON of each.
    uint16_t manual_ = 0;
    // One per output bit (u16). Sized without helios/io.h: its bit() clashes
    // with the Arduino bit() macro in firmware files that include this header.
    uint32_t manualOnMs_[16] = {};
    void manualOff(uint16_t bits, ManualOffReason why);
    bool outputStageOk_ = true;
    bool inputStageOk_ = true;
    bool sdLogOk_ = true;  // PcuRuntime sets it; the Sequencer alone (tests) has a log
    uint8_t vescFault_[2] = {0, 0};
    bool vescOffline_[2] = {false, false};
    bool vescBad(int i) const { return vescFault_[i] != 0 || vescOffline_[i]; }
    // Bad enough to stop a burn: not a fault code that is only unknown.
    bool vescStopsBurn(int i) const { return vescBad(i) && (vescOffline_[i] || vescFault_[i] != kVescFaultUnknown); }
    bool tankVent_ = false;  // tank above its high limit: He closed, vents open (see tankVent())
    float pump_[2] = {0, 0};
    float pumpAtShutdown_[2] = {0, 0};
    // Its battery was seen cut (E-stop chain or ARM key open with A21
    // answering, or its contactor dropped out): SET_CURRENT 0 until SAFE or
    // the next ARM, whatever the inputs read afterwards.
    bool pumpReleased_[2] = {false, false};

    Precharge precharge_[2];
    uint32_t stuckMs_[2] = {0, 0};  // aux closed while K is not driven [ms]
    bool contactorsOn_ = false;

    uint32_t bandSince_ = 0;
    bool inBand_ = false;
    bool igniterConfirmed_ = false;
    bool pc1Checked_ = false;
    uint32_t checksBadMs_ = 0;  // TERMINAL: ms a go/no-go check has been lost (count.check_hold_ms)

    AbortReason abortReason_ = AbortReason::None;
    uint8_t abortChannel_ = kNoChannel;

    uint16_t persist_[kMaxRedlines] = {};
    uint8_t lastStatus_[kChannelCount] = {};
    bool heartbeatOk_ = false;
    uint32_t groupWarn_ = 0;                 // bit per group (grp::)
    uint32_t groupApartMs_[kGroupCount] = {};  // consecutive ms apart
    uint32_t groupAgreeMs_[kGroupCount] = {};  // consecutive ms together (clears the warning)
    // FT-14 cross-check: LT-06 level a window ago.
    float ft14LevelLps_ = 0;                 // LOX flow from the LT-06 fall [L/s]
    float lt06WindowStart_ = 0;
    uint32_t lt06WindowStartMs_ = 0;
    bool lt06WindowValid_ = false;
    bool ft14Mismatch_ = false;
    uint16_t checks_ = 0;
    uint8_t stageSeconds_ = 1;
    // Pulse speed sensors read 0 when no edges arrive, so a dead one (cable
    // cut, sensor dead) looks like a stopped pump with status Ok. One that
    // reads stopped while its partner reads a turning pump (kTachPartnerKrpm)
    // for kTachDeadMs is dropped (status Stale) until SAFE: the group goes on
    // with the partner, as for any failed unit.
    static constexpr float kTachPartnerKrpm = 5.0f;
    static constexpr uint32_t kTachDeadMs = 100;
    uint32_t tachZeroMs_[4] = {};
    bool tachDead_[4] = {};
    uint32_t lastConditionMs_ = 0;
    bool conditioned_ = false;
    void checkTachs(Snapshot& s, uint32_t nowMs);

    // More than every channel failing in one tick (a whole ADC bank), plus
    // the abort and state events that follow: none is dropped.
    static constexpr uint8_t kEventSlots = 128;
    static_assert(kEventSlots > kChannelCount + 16, "room for every channel's fault in one tick");
    Event events_[kEventSlots];
    uint8_t evHead_ = 0;
    uint8_t evCount_ = 0;
};

}  // namespace helios

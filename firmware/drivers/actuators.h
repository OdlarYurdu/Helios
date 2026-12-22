// HELIOS 1 firmware — all actuators of the PCU, driven by the core
// sequencer outputs once per loop:
//
//   Sequencer::pumpCommandKrpm(0/1) -> VESC 1 / VESC 2, both on CAN1 (CanHub)
//   Sequencer::tvcCommandDeg(0/1)   -> TVC servo 1/2 (PWM), feedback ZT-40-1/2
//   Sequencer::outputs()            -> valve / relay outputs (A20 output stage),
//                                      or a PWM servo for a valve set up as one
//
// Main valve position switches (ZSO/ZSC-10, ZSO/ZSC-15) are checked against
// the command. Every check here is a REPORT (health bits for telemetry and
// the log), except a lost output stage (act::OutputsLost), on which the
// firmware aborts (Sequencer::setOutputStageOk).
#pragma once

#include <cstdint>

#include "can_bus.h"
#include "servo_pwm.h"
#include "helios/io.h"
#include "helios/limits.h"
#include "helios/sequencer.h"
#include "servo.h"
#include "vesc_can.h"

namespace helios {
namespace fw {

// How one discrete output reaches its valve.
struct ValveDrive {
    enum Kind : uint8_t { Gpio = 0, Servo = 1 };
    Kind kind = Gpio;
    uint8_t pwmChannel = 0;   // Servo only (TVC uses 0 and 1)
    uint16_t onUs = 2000;     // Servo only: pulse when the output bit is on
    uint16_t offUs = 1000;    // Servo only: pulse when off (held while powered)
};

struct ActuatorConfig {
    VescConfig vesc[2];
    ServoCal tvc[2];
    uint8_t tvcPwmChannel[2] = {0, 1};
    // All valves are 24 V solenoids on the A20 high-side switches unless set
    // to Servo here.
    ValveDrive valve[out::COUNT];
    uint16_t valveTravelMs = 1000;  // PLACEHOLDER: main valve open/close time

    ActuatorConfig() {
        vesc[0].controllerId = 1;  // VESC 1, LOX pump
        vesc[1].controllerId = 2;  // VESC 2, fuel pump
        vesc[0].ourId = 100;       // both on CAN1: each driver its own reply id
        vesc[1].ourId = 101;
    }
};

// VESC ids, pole pairs, set point clamp and TVC servo calibration from the
// limits file (pump.*, vesc.*, tvc.*).
ActuatorConfig actuatorConfigFrom(const Limits& l);

// Health bits: helios::act in helios/types.h (shared with the telemetry and
// the console).
namespace act = ::helios::act;

// What the sequencer asks for this loop.
struct ActuatorCommand {
    State state = State::Safe;
    uint16_t outputs = 0;
    float pumpKrpm[2] = {0, 0};
    float tvcDeg[2] = {0, 0};

    static ActuatorCommand from(const Sequencer& s);
};

class Actuators {
public:
    // vesc1Bus / vesc2Bus: on the PCU two ports of one CanHub on CAN1.
    Actuators(CanBus& vesc1Bus, CanBus& vesc2Bus, PwmOut& pwm, OutputPort& port,
              const ActuatorConfig& cfg = ActuatorConfig{});

    // Call once per loop, after Sequencer::step().
    void update(uint32_t nowMs, const ActuatorCommand& cmd, const Snapshot& snap);

    uint16_t health() const { return health_; }
    const VescStatus& vesc(int i) const { return vesc_[i & 1].status(); }
    const ServoDriver& tvc(int i) const { return tvc_[i & 1]; }
    uint16_t outputsWritten() const { return written_; }
    const ActuatorConfig& config() const { return cfg_; }

private:
    void driveValves(uint32_t nowMs, const ActuatorCommand& cmd);
    bool mainMismatch(uint32_t nowMs, uint8_t output, uint8_t zso, uint8_t zsc, uint16_t inputs) const;

    ActuatorConfig cfg_;
    VescDriver vesc_[2];
    ServoDriver tvc_[2];
    PwmOut& pwm_;
    OutputPort& port_;
    uint16_t health_ = 0;
    uint16_t written_ = 0;
    uint16_t lastOutputs_ = 0;
    uint32_t changedAt_[out::COUNT] = {};
    bool started_ = false;
    // act::CanTxDropped: on from a dropped frame until none for this long.
    static constexpr uint32_t kDropShownMs = 1000;
    uint32_t dropsSeen_[2] = {};
    uint32_t dropAt_[2] = {};
    bool dropping_[2] = {};
};

}  // namespace fw
}  // namespace helios

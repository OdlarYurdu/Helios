// HELIOS 1 firmware — all actuators of the PCU, driven by the core
// sequencer outputs once per loop:
//
//   Sequencer::pumpCommandKrpm(0/1) -> VESC 1 on CAN1 / VESC 2 on CAN2
//   Sequencer::tvcCommandDeg(0/1)   -> TVC servo 1/2 (PWM), feedback ZT-40-1/2
//   Sequencer::outputs()            -> valve / relay outputs (low-side drivers),
//                                      or a PWM servo for a valve set up as one
//
// Main valve position switches (ZSO/ZSC-10, ZSO/ZSC-15) are checked against
// the command. Every check here is a REPORT (health bits for telemetry and
// the log). None of them aborts: new abort limits need team sign-off.
#pragma once

#include <cstdint>

#include "can_bus.h"
#include "servo_pwm.h"
#include "helios/io.h"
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
    // All valves are 24 V solenoids on low-side drivers (HEL1-ELEC-002 §6.4)
    // unless set to Servo here.
    ValveDrive valve[out::COUNT];
    uint16_t valveTravelMs = 1000;  // PLACEHOLDER: main valve open/close time

    ActuatorConfig() {
        vesc[0].controllerId = 10;  // VESC 1, LOX pump, CAN1
        vesc[1].controllerId = 11;  // VESC 2, fuel pump, CAN2
    }
};

// Health bits (ActuatorHealth::flags).
namespace act {
enum : uint16_t {
    Vesc1Offline = 1u << 0,
    Vesc2Offline = 1u << 1,
    Vesc1Fault = 1u << 2,
    Vesc2Fault = 1u << 3,
    Tvc1Fault = 1u << 4,       // feedback off the command
    Tvc2Fault = 1u << 5,
    Tvc1NoFeedback = 1u << 6,
    Tvc2NoFeedback = 1u << 7,
    LoxMainMismatch = 1u << 8, // ZSO/ZSC-10 disagree with V10 command
    FuelMainMismatch = 1u << 9,
    CanTxDropped = 1u << 10,
};
}  // namespace act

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
    Actuators(CanBus& can1, CanBus& can2, PwmOut& pwm, OutputPort& port,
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
};

}  // namespace fw
}  // namespace helios

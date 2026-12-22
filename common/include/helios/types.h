// HELIOS 1 — shared enums: sequencer states, commands, events.
//
// States follow HEL1-ELEC-001 Rev A §8 (kept valid by HEL1-ELEC-002 Rev C.5).
#pragma once

#include <cstdint>

namespace helios {

enum class State : uint8_t {
    Safe = 0,     // S0  everything off, vents open
    Armed,        // S1  pre-charge, contactors closed, beacon on
    Pressurize,   // S2  vents closed, He on, wait for 3.5–4.0 bar
    Chilldown,    // S3  LOX bleed open until pump inlet is cold
    Ready,        // S4  hold, waiting for FIRE
    Terminal,     // S5  T-10 s automatic count
    Ignition,     // S6  spark on, wait for igniter confirm
    Start,        // S7  mains open, pumps ramp up
    Mainstage,    // S8  all redlines active
    Shutdown,     // S9  pumps down, LOX main first
    Purge,        // S10 timed purge (no purge valve wired yet, TBD S3)
    Safing,       // S11 back to a safe state, wait for operator SAFE
    COUNT
};

const char* stateName(State s);

// "Hot" states: propellant may be flowing. An abort here runs the
// controlled shutdown (HOT ABORT) instead of going straight to SAFING.
inline bool isHot(State s) {
    return s == State::Start || s == State::Mainstage;
}

enum class AbortReason : uint8_t {
    None = 0,
    Operator,
    HeartbeatLost,
    Redline,
    NoHealthySensor,
    PrechargeFailed,
    ContactorFailed,
    PressurizeTimeout,
    ChilldownTimeout,
    FireCheckFailed,
    IgniterNoConfirm,
    StartPcLow,
    SafetyChainOpen,
    ArmKeyOff,
    ValvesSwitchOff,
    IgniterSwitchOff,
    OutputStageLost,  // A20 (I2C) not answering or watchdog latched: every output off in hardware
    SdLogLost,        // protocol v9: the SD log stopped before ignition (ARMED .. TERMINAL): cold abort
    VescFault,        // protocol v10: a pump controller reports a fault code (or is offline) from TERMINAL on
                      // (cold abort in TERMINAL / IGNITION, hot abort in START / MAINSTAGE)
};
// The last AbortReason, for loops over all of them.
constexpr AbortReason kLastAbortReason = AbortReason::VescFault;

const char* abortReasonText(AbortReason r);

enum class Cmd : uint8_t {
    Arm = 1,
    Pressurize = 2,
    Fire = 3,
    Abort = 4,
    Safe = 5,        // SAFING -> SAFE, or ARMED -> SAFE (disarm)
    SetStage = 6,    // arg = burn time in seconds: 1, 3, 5 or 10
    SetOutput = 7,   // arg = (output << 1) | on. SAFE only, checkout.
    Hold = 8,        // TERMINAL -> READY (stop the count, keep chill)
    // 100, 101: were the v0.8 simulator's SIM SWITCH / SIM FAULT. Reserved;
    // the PCU answers Unknown.
};

const char* cmdName(Cmd c);

enum class AckResult : uint8_t {
    Ok = 0,
    WrongState,   // not allowed in this state
    Interlock,    // a switch or a check is not green
    BadArgument,
    Unknown,
    NoLimits,     // ARM: no valid limits file on the SD card
    NoLog,        // protocol v9. ARM: the SD log is not being written
    NotOwner,     // protocol v11. ARMED .. PURGE: another console ARMED this test
                  // (only its commands run; ABORT runs from any console)
    StaleToken,   // protocol v12. An old command (played back, or sent before the
                  // PCU ran another one): not run. Send it again.
};

const char* ackResultText(AckResult r);

enum class EventCode : uint8_t {
    StateChanged = 1,     // arg = new state
    Aborted = 2,          // arg = AbortReason, channel = channel or 0xFF
    CommandRejected = 3,  // arg = Cmd, value = AckResult
    SensorFault = 4,      // channel, arg = ChannelStatus
    SensorRecovered = 5,  // channel
    PairDisagree = 6,     // redundant sensors apart (vote.warn_ms): channel = first member, arg = group (grp::)
    PrechargeDone = 7,    // arg = channel 1 or 2
    HeartbeatLost = 8,
    HeartbeatBack = 9,
    StageSet = 10,        // arg = seconds
    OutputSet = 11,       // arg = output, value = 0/1
    LimitBypassed = 12,   // channel = sensor whose limit is OFF (limits file), at boot and at each ARM
    FlowMismatch = 13,    // FT-14 (calculated) and the LT-06 fall apart by more than ft14.check_pct for a window;
                          // value = flow from the level [L/s]. Warning only
    ManualOff = 14,       // SAFE: the PCU switched manual check-out outputs off by itself;
                          // arg = output bits (out::), value = ManualOffReason
};

// Why the PCU switched manual check-out outputs off (EventCode::ManualOff).
enum class ManualOffReason : uint8_t {
    Abort = 1,       // operator ABORT in SAFE
    LinkLost = 2,    // no heartbeat from the console (link.heartbeat_timeout_ms)
    TimeLimit = 3,   // on for Sequencer::kManualMaxMs without a new ON
};
const char* manualOffReasonText(ManualOffReason r);

// Bits of Telemetry::checks: the go/no-go list shown before FIRE.
namespace check {
enum : uint16_t {
    SafeChain = 1u << 0,
    ArmKey = 1u << 1,
    ValvesSw = 1u << 2,
    IgniterSw = 1u << 3,
    Precharge = 1u << 4,
    TanksInBand = 1u << 5,
    LoxChilled = 1u << 6,
    SensorsOk = 1u << 7,
    Link = 1u << 8,
    PumpsStopped = 1u << 9,
    TvcInPosition = 1u << 10,  // both TVC servos at their hold angle
    SdLog = 1u << 11,          // protocol v9: the SD log is being written
    VescOk = 1u << 12,         // protocol v10: both pump controllers on CAN, neither reports a fault code
};
constexpr uint16_t kAllForFire = SafeChain | ArmKey | ValvesSw | IgniterSw | Precharge |
                                 TanksInBand | LoxChilled | SensorsOk | Link | PumpsStopped |
                                 TvcInPosition | SdLog | VescOk;
}  // namespace check

// Bits of Telemetry::flags.
namespace flag {
enum : uint16_t {  // NOLINT(performance-enum-size): Telemetry::flags is 16 bits
    // bit 0: was SIM (v0.8 simulator). Reserved, always 0.
    LinkAlive = 1u << 1,      // PCU hears the ground station heartbeat
    ConfigLocked = 1u << 2,   // stage and limits frozen (not SAFE)
    PairWarning = 1u << 3,    // redundant sensors disagree (Telemetry::groupWarn: which groups)
    CountdownActive = 1u << 4,
    SdOk = 1u << 5,           // SD card mounted and the log is being written
    LimitsOk = 1u << 6,       // limits usable: ARM allowed (see Telemetry::limits*)
    LimitBypass = 1u << 7,    // at least one abort limit is switched off by the limits file
    ContactorStuck = 1u << 8, // K1 or K2 reads closed while the PCU holds it open (welded): ARM refused
};
}  // namespace flag

// Bits of Telemetry::actHealth: actuator problems the PCU sees (firmware
// drivers/actuators.cpp, drivers/io_stage.cpp). They are REPORTS, except:
// - OutputsLost and WdtLatched: with the output stage gone (or cut off by the
//   tripped watchdog latch) the PCU cannot work any valve, so it drops DO_EN
//   (every output off in hardware) and aborts (AbortReason::OutputStageLost).
// - Vesc1Offline .. Vesc2Fault: FIRE blocked, and an abort from TERMINAL to
//   MAINSTAGE (AbortReason::VescFault).
namespace act {
enum : uint16_t {
    Vesc1Offline = 1u << 0,     // no STATUS frame from VESC 1 for 100 ms
    Vesc2Offline = 1u << 1,
    Vesc1Fault = 1u << 2,       // VESC 1 reports a fault code (Telemetry::vescFault[0])
    Vesc2Fault = 1u << 3,
    Tvc1Fault = 1u << 4,        // feedback off the command
    Tvc2Fault = 1u << 5,
    Tvc1NoFeedback = 1u << 6,
    Tvc2NoFeedback = 1u << 7,
    LoxMainMismatch = 1u << 8,  // ZSO/ZSC-10 disagree with the V10 command
    FuelMainMismatch = 1u << 9, // ZSO/ZSC-15 disagree with the V15 command
    CanTxDropped = 1u << 10,    // a CAN frame to a VESC could not be queued in the last second
    OutputsLost = 1u << 11,     // A20 output expander not answering: DO_EN dropped
    InputsLost = 1u << 12,      // A21 input expander not answering: inputs read as off
    OutputOpenLoad = 1u << 13,  // an output is on but draws no current (coil open, wire off)
    OutputFault = 1u << 14,     // an output's switch reports a fault (short, overload, overtemp)
    WdtLatched = 1u << 15,      // U3 timed out once: U9 holds DO_EN_HW low until S2 or power-off
};
constexpr int kBits = 16;

// The outputs can act: A20 answers and the watchdog latch is armed.
constexpr bool outputStageUsable(uint16_t actHealth) {
    return (actHealth & (OutputsLost | WdtLatched)) == 0;
}
}  // namespace act

// Short text for one act:: bit, e.g. "VESC 1 offline".
const char* actuatorBitText(uint16_t bit);
// Not a VESC code: the VESC is on CAN but does not answer the fault poll, so
// its fault code is not known (Telemetry::vescFault, Sequencer::setVescFault).
constexpr uint8_t kVescFaultUnknown = 255;
// VESC mc_fault_code as text, e.g. 5 -> "FET over temperature".
const char* vescFaultText(uint8_t code);

}  // namespace helios

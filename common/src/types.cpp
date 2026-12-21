#include "helios/types.h"

namespace helios {

const char* stateName(State s) {
    switch (s) {
        case State::Safe: return "SAFE";
        case State::Armed: return "ARMED";
        case State::Pressurize: return "PRESSURIZE";
        case State::Chilldown: return "LOX CHILL-DOWN";
        case State::Ready: return "READY / HOLD";
        case State::Terminal: return "TERMINAL COUNT";
        case State::Ignition: return "IGNITION";
        case State::Start: return "START";
        case State::Mainstage: return "MAINSTAGE";
        case State::Shutdown: return "SHUTDOWN";
        case State::Purge: return "PURGE";
        case State::Safing: return "SAFING";
        case State::COUNT: break;
    }
    return "?";
}

// No numbers here: the times and limits come from the limits file.
const char* abortReasonText(AbortReason r) {
    switch (r) {
        case AbortReason::None: return "none";
        case AbortReason::Operator: return "operator pressed ABORT";
        case AbortReason::HeartbeatLost: return "no heartbeat from the ground station (link time-out)";
        case AbortReason::Redline: return "a sensor crossed its limit";
        case AbortReason::NoHealthySensor: return "no healthy sensor left for an abort channel";
        case AbortReason::PrechargeFailed: return "pre-charge failed (bus voltage too low at the time-out)";
        case AbortReason::ContactorFailed: return "battery contactor failed (did not close, opened, or stuck closed)";
        case AbortReason::PressurizeTimeout: return "tanks did not reach pressure in time";
        case AbortReason::ChilldownTimeout: return "LOX pump not cold in time";
        case AbortReason::FireCheckFailed: return "a go/no-go check went red during the count";
        case AbortReason::IgniterNoConfirm: return "igniter current not seen in time";
        case AbortReason::StartPcLow: return "chamber pressure too low during start";
        case AbortReason::SafetyChainOpen: return "E-stop pressed or safety chain open";
        case AbortReason::ArmKeyOff: return "ARM key turned off";
        case AbortReason::ValvesSwitchOff: return "VALVES switch turned off";
        case AbortReason::IgniterSwitchOff: return "IGNITER switch turned off";
        case AbortReason::OutputStageLost: return "valve output stage (A20) lost or watchdog latched: every output switched off";
        case AbortReason::SdLogLost: return "SD card log stopped before ignition";
        case AbortReason::VescFault: return "pump controller (VESC) fault or offline";
    }
    return "?";
}

const char* manualOffReasonText(ManualOffReason r) {
    switch (r) {
        case ManualOffReason::Abort: return "operator pressed ABORT";
        case ManualOffReason::LinkLost: return "no heartbeat from the ground station";
        case ManualOffReason::TimeLimit: return "on for 60 s: switched off by itself";
    }
    return "?";
}

const char* cmdName(Cmd c) {
    switch (c) {
        case Cmd::Arm: return "ARM";
        case Cmd::Pressurize: return "PRESSURIZE";
        case Cmd::Fire: return "FIRE";
        case Cmd::Abort: return "ABORT";
        case Cmd::Safe: return "SAFE";
        case Cmd::SetStage: return "SET STAGE";
        case Cmd::SetOutput: return "SET OUTPUT";
        case Cmd::Hold: return "HOLD";
    }
    return "?";
}

const char* ackResultText(AckResult r) {
    switch (r) {
        case AckResult::Ok: return "accepted";
        case AckResult::WrongState: return "not allowed in this state";
        case AckResult::Interlock: return "blocked: a switch or check is not green";
        case AckResult::BadArgument: return "bad argument";
        case AckResult::Unknown: return "unknown command";
        case AckResult::NoLimits: return "blocked: no valid limits file on the SD card";
        case AckResult::NoLog: return "blocked: the SD card log is not being written";
        case AckResult::NotOwner: return "refused: another console ARMED this test (ABORT works from any console)";
        case AckResult::StaleToken:
            return "refused: an old command (the PCU ran another command since, or restarted); press it again";
    }
    return "?";
}

const char* actuatorBitText(uint16_t b) {
    switch (b) {
        case act::Vesc1Offline: return "VESC 1 (LOX pump) offline";
        case act::Vesc2Offline: return "VESC 2 (fuel pump) offline";
        case act::Vesc1Fault: return "VESC 1 (LOX pump) fault";
        case act::Vesc2Fault: return "VESC 2 (fuel pump) fault";
        case act::Tvc1Fault: return "TVC servo 1 off its command";
        case act::Tvc2Fault: return "TVC servo 2 off its command";
        case act::Tvc1NoFeedback: return "TVC servo 1 no feedback";
        case act::Tvc2NoFeedback: return "TVC servo 2 no feedback";
        case act::LoxMainMismatch: return "LOX main valve switches disagree with command";
        case act::FuelMainMismatch: return "fuel main valve switches disagree with command";
        case act::CanTxDropped: return "CAN frame to a VESC dropped";
        case act::OutputsLost: return "output stage (A20) not answering: all outputs off";
        case act::InputsLost: return "input stage (A21) not answering: inputs read as off";
        case act::OutputOpenLoad: return "an output is on but draws no current (open coil)";
        case act::OutputFault: return "an output switch reports a fault (short or overload)";
        case act::WdtLatched: return "watchdog latched (U9): all outputs off until WDT RESET (S2) or power-off";
        default: break;
    }
    return "?";
}

// VESC firmware mc_fault_code (vedderb/bldc, datatypes.h).
const char* vescFaultText(uint8_t code) {
    switch (code) {
        case 0: return "none";
        case 1: return "over voltage";
        case 2: return "under voltage";
        case 3: return "DRV (gate driver)";
        case 4: return "absolute over current";
        case 5: return "FET over temperature";
        case 6: return "motor over temperature";
        case 7: return "gate driver over voltage";
        case 8: return "gate driver under voltage";
        case 9: return "MCU under voltage";
        case 10: return "booted from watchdog reset";
        case 11: return "encoder SPI";
        case 17: return "unbalanced currents";
        case 18: return "BRK input";
        case kVescFaultUnknown: return "fault code not known: the VESC does not answer the fault poll";
        default: return "other VESC fault";
    }
}

}  // namespace helios

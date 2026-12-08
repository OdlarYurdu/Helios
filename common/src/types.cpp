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
        case AbortReason::ContactorFailed: return "contactor did not confirm closed";
        case AbortReason::PressurizeTimeout: return "tanks did not reach pressure in time";
        case AbortReason::ChilldownTimeout: return "LOX pump not cold in time";
        case AbortReason::FireCheckFailed: return "a go/no-go check went red during the count";
        case AbortReason::IgniterNoConfirm: return "igniter current not seen in time";
        case AbortReason::StartPcLow: return "chamber pressure too low during start";
        case AbortReason::SafetyChainOpen: return "E-stop pressed or safety chain open";
        case AbortReason::ArmKeyOff: return "ARM key turned off";
        case AbortReason::ValvesSwitchOff: return "VALVES switch turned off";
        case AbortReason::IgniterSwitchOff: return "IGNITER switch turned off";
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
        case Cmd::SimSwitch: return "SIM SWITCH";
        case Cmd::SimFault: return "SIM FAULT";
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
    }
    return "?";
}

}  // namespace helios

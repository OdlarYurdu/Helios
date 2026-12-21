// HELIOS 1 firmware — VESC 75/300 over CAN (both VESCs on CAN1, through
// CanHub: each driver keeps the frames of its own controller id).
//
// Protocol: VESC firmware (vedderb/bldc, comm/comm_can.c). Extended 29-bit
// ids, id = (packet << 8) | controller id, payload big-endian.
//   PCU -> VESC   SET_RPM (3)      int32 ERPM
//                 SET_CURRENT (1)  int32 mA (0 = let the motor coast)
//                 PROCESS_SHORT_BUFFER (8) + COMM_GET_VALUES_SELECTIVE (50),
//                 mask bit 15 = fault code. The VESC answers with a
//                 PROCESS_SHORT_BUFFER frame addressed to our id.
//   VESC -> PCU   STATUS   (9)  int32 ERPM, int16 motor A x10, int16 duty x1000
//                 STATUS_4 (16) int16 FET °C x10, int16 motor °C x10,
//                                int16 input A x10, int16 pid pos x50
//                 STATUS_5 (27) int32 tacho, int16 input V x10
//
// VESC Tool settings this driver expects (App Settings -> General):
//   CAN baud 500k, controller id = VescConfig::controllerId,
//   CAN status message rate >= 50 Hz with STATUS 1, 4 and 5 on,
//   "Timeout" 100 ms (motor releases if the Teensy goes quiet).
//
// The driver only reports VESC faults and lost frames (act:: bits, fault
// codes); the sequencer decides: since protocol v10 a fault code, and a VESC
// offline, blocks FIRE and aborts from TERMINAL on (Sequencer::setVescFault,
// setVescOffline). Pump speed redlines use ST-12 / ST-19 (pulse inputs).
#pragma once

#include <cstdint>

#include "can_bus.h"

namespace helios {
namespace fw {

namespace vesc {
enum Packet : uint8_t {
    SetDuty = 0,
    SetCurrent = 1,
    SetCurrentBrake = 2,
    SetRpm = 3,
    ProcessShortBuffer = 8,
    Status1 = 9,
    Status4 = 16,
    Status5 = 27,
};
constexpr uint8_t kCommGetValuesSelective = 50;
constexpr uint32_t kMaskFault = 1u << 15;

inline uint32_t canId(uint8_t packet, uint8_t controllerId) {
    return (static_cast<uint32_t>(packet) << 8) | controllerId;
}
inline uint8_t packetOf(uint32_t id) { return static_cast<uint8_t>((id >> 8) & 0xFF); }
inline uint8_t controllerOf(uint32_t id) { return static_cast<uint8_t>(id & 0xFF); }

CanFrame setRpm(uint8_t controllerId, int32_t erpm);
CanFrame setCurrent(uint8_t controllerId, float amps);
CanFrame pollFault(uint8_t controllerId, uint8_t ourId);

const char* faultText(uint8_t code);
}  // namespace vesc

struct VescConfig {
    uint8_t controllerId = 1;       // set the same id in VESC Tool
    uint8_t ourId = 100;            // PCU id for this driver's replies (100, 101): one per VESC on the bus
    // Motor pole pairs: ERPM = rpm x pole pairs. PLACEHOLDER: owed by the
    // pump team (motor not chosen yet).
    uint8_t polePairs = 1;
    uint16_t commandPeriodMs = 10;  // 100 Hz set point stream
    uint16_t statusTimeoutMs = 100; // no STATUS frame this long -> offline
    uint16_t faultPollMs = 100;
    uint16_t faultReplyMs = 1000;   // online but no answer to the fault poll this long -> kVescFaultUnknown
    // Below this the motor is released (SET_CURRENT 0) instead of being
    // held at a low speed by the VESC speed loop. Same as pumpsStoppedKrpm.
    float releaseBelowKrpm = 1.0f;
    float maxKrpm = 28.0f;          // set point clamp (limits file: pump.max_krpm)
};

struct VescStatus {
    bool online = false;        // STATUS frame within statusTimeoutMs
    bool everHeard = false;
    float krpm = 0;             // mechanical, from ERPM / pole pairs
    float motorCurrentA = 0;
    float inputCurrentA = 0;
    float duty = 0;
    float tempFetC = 0;
    float tempMotorC = 0;
    float inputVoltageV = 0;
    uint8_t fault = 0;          // VESC mc_fault_code, 0 = none, kVescFaultUnknown = the poll is not answered
    uint32_t lastStatusMs = 0;
    // STATUS 4 (temperatures, input current) and STATUS 5 (input voltage)
    // each fresh within statusTimeoutMs. VESC Tool chooses which STATUS
    // frames are sent: STATUS 1 alone keeps `online` but not these, and
    // the FET temperature / bus voltage channels then read Stale.
    bool tempOk = false;
    bool voltageOk = false;
    uint32_t lastStatus4Ms = 0;
    uint32_t lastStatus5Ms = 0;
    uint32_t framesRx = 0;
    uint32_t txDropped = 0;     // TX queue was full
    float commandKrpm = 0;      // last set point sent
};

class VescDriver {
public:
    VescDriver(CanBus& bus, const VescConfig& cfg = VescConfig{}) : bus_(bus), cfg_(cfg) {}

    // Set point from the sequencer, krpm (mechanical). Sent on the next
    // update(); call every loop.
    void setCommandKrpm(float krpm) { cmdKrpm_ = krpm; }

    // Read all waiting frames, send the set point and the fault poll when due.
    void update(uint32_t nowMs);

    const VescStatus& status() const { return st_; }
    const VescConfig& config() const { return cfg_; }

    // Decodes one received frame. Public for tests. false = not for us.
    bool handle(const CanFrame& f, uint32_t nowMs);

private:
    void send(const CanFrame& f);

    CanBus& bus_;
    VescConfig cfg_;
    VescStatus st_;
    float cmdKrpm_ = 0;
    bool sentOnce_ = false;
    uint32_t lastCmdMs_ = 0;
    uint32_t lastPollMs_ = 0;
    bool polledOnce_ = false;
    uint32_t lastReplyMs_ = 0;  // last answer to the fault poll, or when the VESC came online
};

}  // namespace fw
}  // namespace helios

#include "vesc_can.h"

#include <cmath>

#include "helios/types.h"

namespace helios {
namespace fw {

namespace {

void putI32(uint8_t* b, int32_t v) {
    const uint32_t u = static_cast<uint32_t>(v);
    b[0] = static_cast<uint8_t>(u >> 24);
    b[1] = static_cast<uint8_t>(u >> 16);
    b[2] = static_cast<uint8_t>(u >> 8);
    b[3] = static_cast<uint8_t>(u);
}

void putU32(uint8_t* b, uint32_t u) { putI32(b, static_cast<int32_t>(u)); }

int32_t getI32(const uint8_t* b) {
    const uint32_t u = (static_cast<uint32_t>(b[0]) << 24) | (static_cast<uint32_t>(b[1]) << 16) |
                       (static_cast<uint32_t>(b[2]) << 8) | static_cast<uint32_t>(b[3]);
    return static_cast<int32_t>(u);
}

uint32_t getU32(const uint8_t* b) { return static_cast<uint32_t>(getI32(b)); }

int16_t getI16(const uint8_t* b) {
    return static_cast<int16_t>((static_cast<uint16_t>(b[0]) << 8) | b[1]);
}

int32_t roundToI32(float x) {
    if (!(x == x)) return 0;  // NaN
    if (x > 2.0e9f) return 2000000000;
    if (x < -2.0e9f) return -2000000000;
    return static_cast<int32_t>(std::lround(x));
}

}  // namespace

namespace vesc {

CanFrame setRpm(uint8_t controllerId, int32_t erpm) {
    CanFrame f;
    f.id = canId(SetRpm, controllerId);
    f.len = 4;
    putI32(f.data, erpm);
    return f;
}

CanFrame setCurrent(uint8_t controllerId, float amps) {
    CanFrame f;
    f.id = canId(SetCurrent, controllerId);
    f.len = 4;
    putI32(f.data, roundToI32(amps * 1000.0f));
    return f;
}

CanFrame pollFault(uint8_t controllerId, uint8_t ourId) {
    // [sender id][send mode 0 = process and reply][COMM_GET_VALUES_SELECTIVE][mask]
    CanFrame f;
    f.id = canId(ProcessShortBuffer, controllerId);
    f.len = 7;
    f.data[0] = ourId;
    f.data[1] = 0;
    f.data[2] = kCommGetValuesSelective;
    putU32(f.data + 3, kMaskFault);
    return f;
}

const char* faultText(uint8_t code) { return vescFaultText(code); }

}  // namespace vesc

bool VescDriver::handle(const CanFrame& f, uint32_t nowMs) {
    if (!f.extended) return false;
    const uint8_t packet = vesc::packetOf(f.id);
    const uint8_t id = vesc::controllerOf(f.id);
    const float pp = cfg_.polePairs ? static_cast<float>(cfg_.polePairs) : 1.0f;

    switch (packet) {
        case vesc::Status1:
            if (id != cfg_.controllerId || f.len < 8) return false;
            st_.krpm = static_cast<float>(getI32(f.data)) / pp / 1000.0f;
            st_.motorCurrentA = getI16(f.data + 4) / 10.0f;
            st_.duty = getI16(f.data + 6) / 1000.0f;
            st_.lastStatusMs = nowMs;
            if (!st_.online) {  // just came online: give it faultReplyMs to answer
                lastReplyMs_ = nowMs;
                if (st_.fault == kVescFaultUnknown) st_.fault = 0;
            }
            st_.everHeard = true;
            st_.online = true;
            break;
        case vesc::Status4:
            if (id != cfg_.controllerId || f.len < 8) return false;
            st_.tempFetC = getI16(f.data) / 10.0f;
            st_.tempMotorC = getI16(f.data + 2) / 10.0f;
            st_.inputCurrentA = getI16(f.data + 4) / 10.0f;
            st_.lastStatus4Ms = nowMs;
            st_.tempOk = true;
            break;
        case vesc::Status5:
            if (id != cfg_.controllerId || f.len < 6) return false;
            st_.inputVoltageV = getI16(f.data + 4) / 10.0f;
            st_.lastStatus5Ms = nowMs;
            st_.voltageOk = true;
            break;
        case vesc::ProcessShortBuffer:
            // Reply to our fault poll: addressed to us, sent by the VESC.
            if (id != cfg_.ourId || f.len < 8) return false;
            if (f.data[0] != cfg_.controllerId || f.data[2] != vesc::kCommGetValuesSelective) return false;
            if (getU32(f.data + 3) != vesc::kMaskFault) return false;
            st_.fault = f.data[7];
            lastReplyMs_ = nowMs;
            break;
        default:
            return false;
    }
    ++st_.framesRx;
    return true;
}

void VescDriver::send(const CanFrame& f) {
    if (!bus_.write(f)) ++st_.txDropped;
}

void VescDriver::update(uint32_t nowMs) {
    CanFrame f;
    for (int i = 0; i < 32 && bus_.read(f); ++i) handle(f, nowMs);

    if (st_.online && nowMs - st_.lastStatusMs > cfg_.statusTimeoutMs) st_.online = false;
    // STATUS frames but no answer to the fault poll (an old VESC firmware, a
    // wrong reply id): a fault would never be seen, so say it is not known.
    if (st_.online && nowMs - lastReplyMs_ > cfg_.faultReplyMs) st_.fault = kVescFaultUnknown;
    if (st_.tempOk && nowMs - st_.lastStatus4Ms > cfg_.statusTimeoutMs) st_.tempOk = false;
    if (st_.voltageOk && nowMs - st_.lastStatus5Ms > cfg_.statusTimeoutMs) st_.voltageOk = false;

    if (!sentOnce_ || nowMs - lastCmdMs_ >= cfg_.commandPeriodMs) {
        float k = cmdKrpm_;
        if (!(k == k) || k < cfg_.releaseBelowKrpm) {
            send(vesc::setCurrent(cfg_.controllerId, 0.0f));
            st_.commandKrpm = 0;
        } else {
            if (k > cfg_.maxKrpm) k = cfg_.maxKrpm;
            send(vesc::setRpm(cfg_.controllerId, roundToI32(k * 1000.0f * static_cast<float>(cfg_.polePairs))));
            st_.commandKrpm = k;
        }
        lastCmdMs_ = nowMs;
        sentOnce_ = true;
    }

    if (!polledOnce_ || nowMs - lastPollMs_ >= cfg_.faultPollMs) {
        send(vesc::pollFault(cfg_.controllerId, cfg_.ourId));
        lastPollMs_ = nowMs;
        polledOnce_ = true;
    }
}

}  // namespace fw
}  // namespace helios

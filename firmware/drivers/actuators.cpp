#include "actuators.h"

#include "helios/channels.h"
#include "helios/redlines.h"

namespace helios {
namespace fw {

ActuatorCommand ActuatorCommand::from(const Sequencer& s) {
    ActuatorCommand c;
    c.state = s.state();
    c.outputs = s.outputs();
    for (int i = 0; i < 2; ++i) {
        c.pumpKrpm[i] = s.pumpCommandKrpm(i);
        c.tvcDeg[i] = s.tvcCommandDeg(i);
    }
    return c;
}

ActuatorConfig actuatorConfigFrom(const Limits& l) {
    ActuatorConfig a;
    const SequencerConfig& s = l.cfg;
    for (int i = 0; i < 2; ++i) {
        a.vesc[i].controllerId = static_cast<uint8_t>(s.vescCanId[i]);
        a.vesc[i].ourId = static_cast<uint8_t>(100 + i);
        a.vesc[i].polePairs = static_cast<uint8_t>(s.pumpPolePairs);
        a.vesc[i].maxKrpm = s.pumpMaxKrpm;
        a.vesc[i].releaseBelowKrpm = s.pumpsStoppedKrpm;
        a.tvc[i].centerUs = static_cast<uint16_t>(s.tvcCenterUs[i]);
        a.tvc[i].usPerDeg = s.tvcUsPerDeg[i] < 0 ? -s.tvcUsPerDeg[i] : s.tvcUsPerDeg[i];
        a.tvc[i].invert = s.tvcUsPerDeg[i] < 0;
    }
    return a;
}

Actuators::Actuators(CanBus& vesc1Bus, CanBus& vesc2Bus, PwmOut& pwm, OutputPort& port, const ActuatorConfig& cfg)
    : cfg_(cfg),
      vesc_{VescDriver(vesc1Bus, cfg.vesc[0]), VescDriver(vesc2Bus, cfg.vesc[1])},
      tvc_{ServoDriver(pwm, cfg.tvcPwmChannel[0], cfg.tvc[0]), ServoDriver(pwm, cfg.tvcPwmChannel[1], cfg.tvc[1])},
      pwm_(pwm),
      port_(port) {}

bool Actuators::mainMismatch(uint32_t nowMs, uint8_t output, uint8_t zso, uint8_t zsc, uint16_t inputs) const {
    if (nowMs - changedAt_[output] < cfg_.valveTravelMs) return false;  // still moving
    const bool cmdOpen = (lastOutputs_ & bit(output)) != 0;
    const bool isOpen = (inputs & bit(zso)) != 0;
    const bool isClosed = (inputs & bit(zsc)) != 0;
    return cmdOpen ? !(isOpen && !isClosed) : !(isClosed && !isOpen);
}

void Actuators::driveValves(uint32_t nowMs, const ActuatorCommand& cmd) {
    const uint16_t outputs = cmd.outputs;
    if (!started_) {
        for (auto& t : changedAt_) t = nowMs;
        lastOutputs_ = outputs;
        started_ = true;
    }
    const uint16_t changed = static_cast<uint16_t>(outputs ^ lastOutputs_);
    uint16_t gpio = 0;
    for (uint8_t i = 0; i < out::COUNT; ++i) {
        if (changed & bit(i)) changedAt_[i] = nowMs;
        const ValveDrive& v = cfg_.valve[i];
        const bool on = (outputs & bit(i)) != 0;
        if (v.kind == ValveDrive::Servo) {
            // A servo valve is limp in SAFE, like the TVC servos.
            if (cmd.state == State::Safe && !on) {
                pwm_.disable(v.pwmChannel);
            } else {
                pwm_.setPulseUs(v.pwmChannel, on ? v.onUs : v.offUs);
            }
        } else if (on) {
            gpio = static_cast<uint16_t>(gpio | bit(i));
        }
    }
    lastOutputs_ = outputs;
    port_.write(gpio);
    written_ = gpio;
}

void Actuators::update(uint32_t nowMs, const ActuatorCommand& cmd, const Snapshot& snap) {
    // Valves first: shutdown closes the LOX main at once.
    driveValves(nowMs, cmd);

    uint16_t h = 0;
    const bool safe = cmd.state == State::Safe;
    for (int i = 0; i < 2; ++i) {
        vesc_[i].setCommandKrpm(safe ? 0.0f : cmd.pumpKrpm[i]);
        vesc_[i].update(nowMs);
        const VescStatus& st = vesc_[i].status();
        if (!st.online) h = static_cast<uint16_t>(h | (i ? act::Vesc2Offline : act::Vesc1Offline));
        if (st.fault) h = static_cast<uint16_t>(h | (i ? act::Vesc2Fault : act::Vesc1Fault));
        if (st.txDropped != dropsSeen_[i]) {
            dropsSeen_[i] = st.txDropped;
            dropAt_[i] = nowMs;
            dropping_[i] = true;
        } else if (dropping_[i] && nowMs - dropAt_[i] >= kDropShownMs) {
            dropping_[i] = false;  // the bus takes frames again
        }
        if (dropping_[i]) h |= act::CanTxDropped;
    }

    const uint8_t fbCh[2] = {ch::ZT40_1, ch::ZT40_2};
    for (int i = 0; i < 2; ++i) {
        const Reading r = readChannel(snap.value, snap.status, fbCh[i]);
        tvc_[i].update(nowMs, !safe, cmd.tvcDeg[i], r.valid, r.value);
        if (tvc_[i].fault()) h = static_cast<uint16_t>(h | (i ? act::Tvc2Fault : act::Tvc1Fault));
        if (tvc_[i].feedbackMissing()) h = static_cast<uint16_t>(h | (i ? act::Tvc2NoFeedback : act::Tvc1NoFeedback));
    }

    if (mainMismatch(nowMs, out::V10_LOX_MAIN, in::ZSO10_LOX_MAIN_OPEN, in::ZSC10_LOX_MAIN_CLOSED, snap.inputs))
        h |= act::LoxMainMismatch;
    if (mainMismatch(nowMs, out::V15_FUEL_MAIN, in::ZSO15_FUEL_MAIN_OPEN, in::ZSC15_FUEL_MAIN_CLOSED, snap.inputs))
        h |= act::FuelMainMismatch;

    health_ = static_cast<uint16_t>(h | port_.health());
}

}  // namespace fw
}  // namespace helios

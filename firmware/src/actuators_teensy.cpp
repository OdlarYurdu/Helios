// helios headers first: Arduino.h defines a bit() macro (see the header).
#include "actuators.h"
#include "actuators_teensy.h"

#include <Arduino.h>
#include <FlexCAN_T4.h>
#include <Servo.h>

#include "pins.h"

namespace helios::fw {
namespace {

// One isolated CAN bus per VESC, 500 kbit/s (VESC default).
template <CAN_DEV_TABLE Bus>
class TeensyCan : public CanBus {
public:
    void begin() {
        can_.begin();
        can_.setBaudRate(500000);
        can_.setMaxMB(16);
        can_.enableFIFO();
    }
    bool write(const CanFrame& f) override {
        CAN_message_t m;
        m.id = f.id;
        m.flags.extended = f.extended;
        m.len = f.len > 8 ? 8 : f.len;
        for (uint8_t i = 0; i < m.len; ++i) m.buf[i] = f.data[i];
        return can_.write(m) == 1;
    }
    bool read(CanFrame& f) override {
        CAN_message_t m;
        if (!can_.read(m)) return false;
        f.id = m.id;
        f.extended = m.flags.extended;
        f.len = m.len > 8 ? 8 : m.len;
        for (uint8_t i = 0; i < f.len; ++i) f.data[i] = m.buf[i];
        return true;
    }

private:
    FlexCAN_T4<Bus, RX_SIZE_256, TX_SIZE_16> can_;
};

class TeensyServos : public PwmOut {
public:
    void setPulseUs(uint8_t ch, uint16_t us) override {
        if (ch >= pins::kServoCount) return;
        if (!servo_[ch].attached()) servo_[ch].attach(pins::kServoPwm[ch], 900, 2100);
        servo_[ch].writeMicroseconds(us);
    }
    void disable(uint8_t ch) override {
        if (ch >= pins::kServoCount) return;
        if (servo_[ch].attached()) servo_[ch].detach();
        pinMode(pins::kServoPwm[ch], OUTPUT);
        digitalWriteFast(pins::kServoPwm[ch], LOW);
    }

private:
    Servo servo_[pins::kServoCount];
};

// 2 x TPIC6B595 in a chain: bit 15 first, latched together. /G is pulled up
// on the board, so all valves stay off until the first write.
class ShiftRegisterPort : public OutputPort {
public:
    void begin() {
        pinMode(pins::kValveSer, OUTPUT);
        pinMode(pins::kValveSrck, OUTPUT);
        pinMode(pins::kValveRck, OUTPUT);
        pinMode(pins::kValveG, OUTPUT);
        digitalWriteFast(pins::kValveG, HIGH);  // outputs off
        shift(0);
        digitalWriteFast(pins::kValveG, LOW);   // enable, all still off
        last_ = 0;
    }
    void write(uint16_t bits) override {
        if (bits == last_) return;
        shift(bits);
        last_ = bits;
    }

private:
    static void shift(uint16_t bits) {
        for (int i = 15; i >= 0; --i) {
            digitalWriteFast(pins::kValveSer, (bits >> i) & 1u);
            delayNanoseconds(50);
            digitalWriteFast(pins::kValveSrck, HIGH);
            delayNanoseconds(50);
            digitalWriteFast(pins::kValveSrck, LOW);
        }
        digitalWriteFast(pins::kValveRck, HIGH);
        delayNanoseconds(50);
        digitalWriteFast(pins::kValveRck, LOW);
    }
    uint16_t last_ = 0xFFFF;
};

TeensyCan<CAN1> g_can1;
TeensyCan<CAN2> g_can2;
TeensyServos g_servos;
ShiftRegisterPort g_valves;
Actuators* g_act = nullptr;

}  // namespace

void actuatorsBegin() {
    g_valves.begin();
    g_can1.begin();
    g_can2.begin();
    static Actuators act(g_can1, g_can2, g_servos, g_valves);
    g_act = &act;
}

void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap) {
    if (g_act) g_act->update(nowMs, ActuatorCommand::from(seq), snap);
}

const Actuators& actuators() { return *g_act; }

}  // namespace helios::fw

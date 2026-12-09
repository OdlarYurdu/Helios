// helios headers first: Arduino.h defines a bit() macro (see the header).
#include "actuators.h"
#include "actuators_teensy.h"
#include "local_io.h"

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

// Discrete I/O through one bit-banged shift chain with a shared clock:
//   outputs: 2 x TPIC6B595 (SER in, RCK latch, /G enable, pulled up on the
//            board so every output is off from power-on until begin()),
//   inputs:  2 x 74HC165 (PL load, Q7 out), behind 24 V optocouplers.
// One exchange() loads the inputs, clocks 16 bits each way (bit 15 first)
// and latches the outputs: about 5 µs.
class ShiftChain : public OutputPort {
public:
    void begin() {
        pinMode(pins::kIoClk, OUTPUT);
        pinMode(pins::kIoSer, OUTPUT);
        pinMode(pins::kIoRck, OUTPUT);
        pinMode(pins::kIoPl, OUTPUT);
        pinMode(pins::kIoG, OUTPUT);
        pinMode(pins::kIoQ7, INPUT);
        digitalWriteFast(pins::kIoG, HIGH);  // outputs off
        digitalWriteFast(pins::kIoPl, HIGH);
        exchange(0);
        digitalWriteFast(pins::kIoG, LOW);   // enable, all still off
    }
    void write(uint16_t bits) override {
        if (bits != out_) exchange(bits);
    }
    // Re-latches the current outputs and returns the raw input bits.
    uint16_t readInputs() { return exchange(out_); }

private:
    uint16_t exchange(uint16_t outBits) {
        digitalWriteFast(pins::kIoPl, LOW);  // load the inputs
        delayNanoseconds(100);
        digitalWriteFast(pins::kIoPl, HIGH);
        uint16_t in = 0;
        for (int i = 15; i >= 0; --i) {
            in = static_cast<uint16_t>((in << 1) | (digitalReadFast(pins::kIoQ7) ? 1u : 0u));
            digitalWriteFast(pins::kIoSer, (outBits >> i) & 1u);
            delayNanoseconds(50);
            digitalWriteFast(pins::kIoClk, HIGH);
            delayNanoseconds(50);
            digitalWriteFast(pins::kIoClk, LOW);
        }
        digitalWriteFast(pins::kIoRck, HIGH);
        delayNanoseconds(50);
        digitalWriteFast(pins::kIoRck, LOW);
        out_ = outBits;
        return in;
    }
    uint16_t out_ = 0;
};

// Pulse inputs: one interrupt per rising edge.
volatile PulseSample g_hsIsr[LocalIoConfig::kPulseCount];
volatile uint32_t g_hsLastUs[LocalIoConfig::kPulseCount];

template <int N>
void onPulse() {
    const uint32_t us = micros();
    if (g_hsIsr[N].edges) g_hsIsr[N].lastPeriodUs = us - g_hsLastUs[N];
    g_hsLastUs[N] = us;
    g_hsIsr[N].lastEdgeMs = millis();
    g_hsIsr[N].edges = g_hsIsr[N].edges + 1;
}

TeensyCan<CAN1> g_can1;
TeensyCan<CAN2> g_can2;
TeensyServos g_servos;
ShiftChain g_io;
Actuators* g_act = nullptr;
LocalInputs* g_local = nullptr;
uint16_t g_adc[LocalIoConfig::kAdcCount] = {};
uint8_t g_adcNext = 0;

}  // namespace

void actuatorsBegin() {
    g_io.begin();
    g_can1.begin();
    g_can2.begin();

    analogReadResolution(12);
    analogReadAveraging(4);
    static_assert(pins::kPulsePinned == 3, "attach one interrupt per pulse pin below");
    for (uint8_t i = 0; i < pins::kPulsePinned; ++i) pinMode(pins::kPulseIn[i], INPUT);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[0]), onPulse<0>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[1]), onPulse<1>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[2]), onPulse<2>, RISING);
}

void actuatorsConfigure(const Limits& limits) {
    if (g_act) return;  // once: the limits are locked after boot
    static Actuators act(g_can1, g_can2, g_servos, g_io, actuatorConfigFrom(limits));
    LocalIoConfig cfg = localIoConfigFrom(limits);
    cfg.pulseWired = static_cast<uint8_t>((1u << pins::kPulsePinned) - 1u);  // HS3..HS5: stage 2
    static LocalInputs local(cfg);
    g_local = &local;
    g_act = &act;
}

void actuatorsFill(Snapshot& snap, uint32_t nowMs) {
    // One ADC channel per millisecond (each one every 6 ms): analogRead blocks.
    g_adc[g_adcNext] = static_cast<uint16_t>(analogRead(pins::kAnalogIn[g_adcNext]));
    g_adcNext = static_cast<uint8_t>((g_adcNext + 1) % LocalIoConfig::kAdcCount);

    PulseSample hs[LocalIoConfig::kPulseCount];
    noInterrupts();
    for (uint8_t i = 0; i < LocalIoConfig::kPulseCount; ++i) {
        hs[i].lastPeriodUs = g_hsIsr[i].lastPeriodUs;
        hs[i].lastEdgeMs = g_hsIsr[i].lastEdgeMs;
        hs[i].edges = g_hsIsr[i].edges;
    }
    interrupts();

    const uint16_t inputs = g_io.readInputs();
    if (g_act && g_local) g_local->fill(snap, nowMs, inputs, g_adc, hs, g_act->vesc(0), g_act->vesc(1));
}

void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap) {
    if (g_act) g_act->update(nowMs, ActuatorCommand::from(seq), snap);
}

void actuatorsApplyCommand(uint32_t nowMs, const ActuatorCommand& cmd, const Snapshot& snap) {
    if (g_act) g_act->update(nowMs, cmd, snap);
}

void actuatorsHealth(uint16_t& bits, uint8_t vescFault[2]) {
    bits = g_act ? g_act->health() : 0;
    vescFault[0] = g_act ? g_act->vesc(0).fault : 0;
    vescFault[1] = g_act ? g_act->vesc(1).fault : 0;
}

const Actuators& actuators() { return *g_act; }

}  // namespace helios::fw

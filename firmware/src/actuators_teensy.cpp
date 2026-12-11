// helios headers first: Arduino.h defines a bit() macro (see the header).
#include "actuators.h"
#include "actuators_teensy.h"
#include "can_hub.h"
#include "io_stage.h"
#include "local_io.h"

#include <Arduino.h>
#include <FlexCAN_T4.h>
#include <Servo.h>
#include <Wire.h>

#include "pins.h"

namespace helios::fw {
namespace {

// CAN1, 500 kbit/s (VESC default): both VESCs, through an isolated
// transceiver (U2). CAN2 is reserved.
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

// Wire on pins 18/19 at 400 kHz. A transfer that is not acknowledged returns
// false (counted by the stages).
class TeensyI2c : public I2cBus {
public:
    void begin() {
        Wire.begin();
        Wire.setClock(400000);
    }
    bool write(uint8_t addr, const uint8_t* d, size_t n) override {
        Wire.beginTransmission(addr);
        Wire.write(d, n);
        return Wire.endTransmission() == 0;
    }
    bool writeRead(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t n) override {
        Wire.beginTransmission(addr);
        Wire.write(tx, ntx);
        if (Wire.endTransmission(false) != 0) return false;
        if (Wire.requestFrom(addr, static_cast<uint8_t>(n)) != n) return false;
        for (size_t i = 0; i < n; ++i) rx[i] = static_cast<uint8_t>(Wire.read());
        return true;
    }
};

class PinOut : public DigitalOut {
public:
    explicit PinOut(uint8_t pin) : pin_(pin) {}
    void write(bool high) override { digitalWriteFast(pin_, high ? HIGH : LOW); }

private:
    uint8_t pin_;
};

class PinIn : public DigitalIn {
public:
    explicit PinIn(uint8_t pin) : pin_(pin) {}
    bool read() const override { return digitalReadFast(pin_); }

private:
    uint8_t pin_;
};

// Pulse inputs: one interrupt per rising edge.
volatile PulseSample g_hsIsr[LocalIoConfig::kPulseCount];
volatile uint32_t g_hsLastUs[LocalIoConfig::kPulseCount];

template <int N>
void onPulse() {
    const uint32_t us = micros();
    if (g_hsIsr[N].edges) {
        const uint32_t p = us - g_hsLastUs[N];
        g_hsIsr[N].lastPeriodUs = p;
        g_hsIsr[N].periodUs[(g_hsIsr[N].edges - 1) % PulseSample::kHistory] = p;
    }
    g_hsLastUs[N] = us;
    g_hsIsr[N].lastEdgeMs = millis();
    g_hsIsr[N].edges = g_hsIsr[N].edges + 1;
}

TeensyCan<CAN1> g_can1;
CanHub g_hub(g_can1);
TeensyServos g_servos;
TeensyI2c g_i2c;
PinOut g_doEn(pins::kDoEn);
PinIn g_dioInt(pins::kDioInt);
OutputStage* g_out = nullptr;
InputStage g_in(g_i2c, &g_dioInt);
Actuators* g_act = nullptr;
LocalInputs* g_local = nullptr;
uint16_t g_adc[LocalIoConfig::kAdcCount] = {};
uint8_t g_adcNext = 0;
bool g_wdtLatched = false;

}  // namespace

void actuatorsBegin() {
    // DO_EN low first (it also has a pull-down): every output off in hardware.
    pinMode(pins::kDoEn, OUTPUT);
    digitalWriteFast(pins::kDoEn, LOW);
    for (uint8_t p : pins::kServoPwm) {
        pinMode(p, OUTPUT);
        digitalWriteFast(p, LOW);
    }
    pinMode(pins::kDioInt, INPUT_PULLUP);
    g_i2c.begin();
    g_in.begin(millis());
    g_can1.begin();

    analogReadResolution(12);
    analogReadAveraging(4);
    static_assert(pins::kPulsePinned == LocalIoConfig::kPulseCount, "one interrupt per pulse pin below");
    for (uint8_t i = 0; i < pins::kPulsePinned; ++i) pinMode(pins::kPulseIn[i], INPUT);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[0]), onPulse<0>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[1]), onPulse<1>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[2]), onPulse<2>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[3]), onPulse<3>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[4]), onPulse<4>, RISING);
    attachInterrupt(digitalPinToInterrupt(pins::kPulseIn[5]), onPulse<5>, RISING);
}

void actuatorsConfigure(const Limits& limits) {
    if (g_act) return;  // once: the limits are locked after boot
    // Not begin() here: DO_EN high also switches U3 on (SET1 = DO_EN), and the
    // kicking only starts with loop(). The first service() sets A20 up, every
    // output off, then raises DO_EN (after retryMs, from loop()).
    static OutputStage out(g_i2c, g_doEn, outputStageConfigFrom(limits));
    g_out = &out;
    static Actuators act(g_hub.port(0), g_hub.port(1), g_servos, out, actuatorConfigFrom(limits));
    static LocalInputs local(localIoConfigFrom(limits));
    g_local = &local;
    g_act = &act;
}

void actuatorsFill(Snapshot& snap, uint32_t nowMs) {
    // One NTC per millisecond (each every 4 ms): analogRead blocks ~10 µs.
    g_adc[g_adcNext] = static_cast<uint16_t>(analogRead(pins::kNtcIn[g_adcNext]));
    g_adcNext = static_cast<uint8_t>((g_adcNext + 1) % LocalIoConfig::kAdcCount);

    PulseSample hs[LocalIoConfig::kPulseCount];
    noInterrupts();
    for (uint8_t i = 0; i < LocalIoConfig::kPulseCount; ++i) {
        hs[i].lastPeriodUs = g_hsIsr[i].lastPeriodUs;
        hs[i].lastEdgeMs = g_hsIsr[i].lastEdgeMs;
        hs[i].edges = g_hsIsr[i].edges;
        for (uint8_t k = 0; k < PulseSample::kHistory; ++k) hs[i].periodUs[k] = g_hsIsr[i].periodUs[k];
    }
    interrupts();

    const uint16_t inputs = g_in.read(nowMs);
    // U9 latch tripped (WDT_OK low): keep DO_EN low until S2 re-arms it.
    // While A21 is lost it is unknown: InputsLost is reported instead.
    g_wdtLatched = !g_in.lost() && !(inputs & bit(in::WDT_OK));
    if (g_out) {
        g_out->hold(g_wdtLatched);
        // Open-load check only where the 24 V supply is on (E-stop chain and
        // the VALVES / IGNITER / ARM switches); A21 lost: no supply known.
        g_out->setSupplied(g_in.lost() ? 0 : poweredOutputs(0xFFFF, inputs));
    }
    if (g_act && g_local) g_local->fill(snap, nowMs, inputs, g_adc, hs, g_act->vesc(0), g_act->vesc(1));
}

void actuatorsApply(uint32_t nowMs, const Sequencer& seq, const Snapshot& snap) {
    if (!g_act) return;
    g_act->update(nowMs, ActuatorCommand::from(seq), snap);
    g_out->service(nowMs);  // the outputs reach A20 in the same loop
}

void actuatorsApplyCommand(uint32_t nowMs, const ActuatorCommand& cmd, const Snapshot& snap) {
    if (!g_act) return;
    g_act->update(nowMs, cmd, snap);
    g_out->service(nowMs);
}

void actuatorsHealth(uint16_t& bits, uint8_t vescFault[2]) {
    bits = g_act ? g_act->health() : act::OutputsLost;
    if (g_out) bits = static_cast<uint16_t>(bits | g_out->health());  // also between update() calls
    if (g_in.lost()) bits |= act::InputsLost;
    if (g_wdtLatched) bits |= act::WdtLatched;
    vescFault[0] = g_act ? g_act->vesc(0).fault : 0;
    vescFault[1] = g_act ? g_act->vesc(1).fault : 0;
}

const Actuators& actuators() { return *g_act; }

}  // namespace helios::fw

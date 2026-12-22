// helios headers first: Arduino.h defines a bit() macro (see the header).
#include "actuators.h"
#include "actuators_teensy.h"
#include "can_hub.h"
#include "io_stage.h"
#include "local_io.h"
#include "lpi2c_master.h"

#include <Arduino.h>

#include <cstdio>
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
        // Not can_.read(): it looks in the FIFO only every other time, at
        // random, so "nothing" does not mean empty and frames pile up.
        if (can_.readFIFO(m) != 1) return false;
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

// LPI2C1 on pins 18/19 at 400 kHz. Wire sets up the clock, the pins and the
// timing; the transfers are Lpi2cMaster's (drivers/lpi2c_master.h), which
// give up after 1.5 ms where Wire waited up to 66 ms (past the watchdog).
static_assert(lpi2c::kMsrBbf == LPI2C_MSR_BBF && lpi2c::kMsrMbf == LPI2C_MSR_MBF &&
                  lpi2c::kMsrPltf == LPI2C_MSR_PLTF && lpi2c::kMsrFef == LPI2C_MSR_FEF &&
                  lpi2c::kMsrAlf == LPI2C_MSR_ALF && lpi2c::kMsrNdf == LPI2C_MSR_NDF &&
                  lpi2c::kMsrSdf == LPI2C_MSR_SDF,
              "LPI2C status bits as in imxrt.h");
static_assert(lpi2c::kCmdTransmit == LPI2C_MTDR_CMD_TRANSMIT && lpi2c::kCmdReceive == LPI2C_MTDR_CMD_RECEIVE &&
                  lpi2c::kCmdStop == LPI2C_MTDR_CMD_STOP && lpi2c::kCmdStart == LPI2C_MTDR_CMD_START,
              "LPI2C commands as in imxrt.h");

class TeensyLpi2c1 final : public Lpi2cPort {
public:
    void begin() {
        Wire.begin();  // LPI2C clock, pins 18/19 to the LPI2C1, master reset
        Wire.setClock(400000);
    }
    uint32_t status() override { return LPI2C1_MSR; }
    void clearStatus(uint32_t bits) override { LPI2C1_MSR = bits; }
    uint32_t txCount() override { return LPI2C1_MFSR & 0x7u; }
    uint32_t rxCount() override { return (LPI2C1_MFSR >> 16) & 0x7u; }
    void push(uint32_t command) override { LPI2C1_MTDR = command; }
    uint8_t pop() override { return static_cast<uint8_t>(LPI2C1_MRDR & 0xFFu); }
    void flushFifos() override { LPI2C1_MCR |= LPI2C_MCR_RTF | LPI2C_MCR_RRF; }
    uint32_t micros() override { return ::micros(); }
    // A slave that lost a clock in the middle of a byte holds SDA low until
    // it gets the rest: up to 9 SCL pulses on GPIO (2k2 pull-ups on the
    // board), then a STOP, then the pins back to the LPI2C. About 120 µs.
    void recover() override {
        LPI2C1_MCR = LPI2C_MCR_RST;  // master logic and registers reset
        LPI2C1_MCR = 0;
        constexpr uint8_t sda = pins::kI2cSda, scl = pins::kI2cScl;
        pinMode(sda, INPUT);
        pinMode(scl, OUTPUT_OPENDRAIN);
        digitalWriteFast(scl, HIGH);
        delayMicroseconds(5);
        for (int i = 0; i < 9 && !digitalReadFast(sda); ++i) {
            digitalWriteFast(scl, LOW);
            delayMicroseconds(5);
            digitalWriteFast(scl, HIGH);
            delayMicroseconds(5);
        }
        digitalWriteFast(scl, LOW);  // STOP: SDA low, SCL high, SDA high
        delayMicroseconds(5);
        pinMode(sda, OUTPUT_OPENDRAIN);
        digitalWriteFast(sda, LOW);
        delayMicroseconds(5);
        digitalWriteFast(scl, HIGH);
        delayMicroseconds(5);
        digitalWriteFast(sda, HIGH);
        delayMicroseconds(5);
        begin();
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

// Pulse inputs: one interrupt per rising edge (noise filter and runs in
// PulseSample::edge). loop() copies them with interrupts off.
PulseSample g_hsIsr[LocalIoConfig::kPulseCount];

template <int N>
void onPulse() {
    g_hsIsr[N].edge(micros(), millis());
}

TeensyCan<CAN1> g_can1;
CanHub g_hub(g_can1);
TeensyServos g_servos;
TeensyLpi2c1 g_lpi2c1;
Lpi2cMaster g_i2c(g_lpi2c1);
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
    g_lpi2c1.begin();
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
    for (uint8_t i = 0; i < LocalIoConfig::kPulseCount; ++i) hs[i] = g_hsIsr[i];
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

bool actuatorsI2cReport(uint32_t nowMs, char* out, size_t cap) {
    static uint32_t lastMs = 0, lastFailures = 0, lastNacks = 0, lastCanDropped = 0;
    static bool started = false;
    static bool senseLost[2] = {false, false};
    if (!started) {
        started = true;
        lastMs = nowMs;
    }
    for (int i = 0; g_out && i < 2; ++i) {
        if (g_out->senseLost(i) == senseLost[i]) continue;
        senseLost[i] = !senseLost[i];
        std::snprintf(out, cap, "A20: current read-back of OUT%d-%d %s", 8 * i, 8 * i + 7,
                      senseLost[i] ? "lost (ADS7828): no open-load or fault report" : "back");
        return true;
    }
    if (g_hub.dropped() != lastCanDropped) {
        std::snprintf(out, cap, "can: %lu received VESC frames lost (queue full)",
                      static_cast<unsigned long>(g_hub.dropped() - lastCanDropped));
        lastCanDropped = g_hub.dropped();
        return true;
    }
    if (nowMs - lastMs < 10000) return false;
    lastMs = nowMs;
    const uint32_t worst = g_i2c.takeWorstUs();
    const uint32_t f = g_i2c.failures() - lastFailures, n = g_i2c.nacks() - lastNacks;
    lastFailures = g_i2c.failures();
    lastNacks = g_i2c.nacks();
    if (f == 0 && n == 0) return false;
    std::snprintf(out, cap, "i2c: %lu bus errors or time-outs (bus reset each), %lu NACKs, longest transfer %lu us in 10 s",
                  static_cast<unsigned long>(f), static_cast<unsigned long>(n), static_cast<unsigned long>(worst));
    return true;
}

}  // namespace helios::fw

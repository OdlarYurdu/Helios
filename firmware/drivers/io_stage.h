// HELIOS 1 PCU — the 24 V output stage (A20) and input stage (A21), both on
// I2C (Teensy pins 18/19, 400 kHz). Wiring schematic Rev B.4, sheets IO_OUT,
// IO_IN and PCU:
//
//   A20  TCA9555 0x20: P0.0..P1.7 = OUT0..OUT15 -> 74HCT541 buffers (their
//        /OE from DO_EN_HW: DO_EN from the Teensy AND the U9 watchdog latch) ->
//        16 high-side switches with current sense.
//        IS of each switch -> 1.2k to 0V (5V6 zener, 10k + BAT54S clamp)
//        -> ADS7828 0x48 (OUT0..7) and 0x49 (OUT8..15), 12 bit, internal
//        2.5 V reference. A switch fault drives IS to the clamp: full scale.
//   A21  TCA9555 0x21: P0.0..P1.1 = IN0..IN9 (ISO1212, 24 V inputs),
//        P1.2 = IN10 WDT_OK (3.3 V, U9 latch Q), INT -> DIO_INT (pin 24,
//        low when an input changed).
//
// OutputStage keeps DO_EN low until the expander is set up with every output
// off, and drops it again when the expander stops answering (lostAfter I2C
// errors in a row) or comes back from a reset: then every output is off in
// hardware and health() reports act::OutputsLost (the sequencer aborts on
// it). It retries every retryMs and raises DO_EN once the expander is good.
// Only the expander counts for that: an ADS7828 that stops answering loses
// the current read-back of its eight outputs (senseLost()), nothing else.
// Current read-back, one channel every sensePeriodMs: an output live (sent,
// DO_EN not held, its 24 V supply on: setSupplied) for settleMs drawing less
// than openLoadA -> act::OutputOpenLoad; IS at the switch's fault level ->
// act::OutputFault.
//
// InputStage reads A21 when DIO_INT is low and at least every pollMs. When it
// stops answering every input reads off (the interlocks refuse and a
// running test aborts) and act::InputsLost is set; the sequencer takes them
// as unknown, not open, for the contactors and pumps (setInputStageOk).
//
// No Arduino, no heap: the host tests drive it through a fake bus.
#pragma once

#include <cstdint>

#include "hal.h"
#include "helios/limits.h"
#include "i2c_bus.h"
#include "servo_pwm.h"

namespace helios {
namespace fw {

class Tca9555 {
public:
    enum Reg : uint8_t { In0 = 0, Out0 = 2, Pol0 = 4, Cfg0 = 6 };
    Tca9555(I2cBus& bus, uint8_t addr) : bus_(bus), addr_(addr) {}
    // inputMask bit = 1: that pin is an input.
    bool configure(uint16_t inputMask);
    bool readConfig(uint16_t& v) { return read16(Cfg0, v); }
    bool writeOutputs(uint16_t v) { return write16(Out0, v); }
    bool readOutputs(uint16_t& v) { return read16(Out0, v); }
    bool readInputs(uint16_t& v) { return read16(In0, v); }
    uint8_t address() const { return addr_; }

private:
    bool write16(uint8_t reg, uint16_t v);
    bool read16(uint8_t reg, uint16_t& v);
    I2cBus& bus_;
    uint8_t addr_;
};

class Ads7828 {
public:
    static constexpr float kRefV = 2.5f;
    Ads7828(I2cBus& bus, uint8_t addr) : bus_(bus), addr_(addr) {}
    // Single-ended input ch (0..7), internal reference and ADC on.
    static uint8_t command(uint8_t ch);
    bool read(uint8_t ch, uint16_t& code);
    static float volts(uint16_t code) { return static_cast<float>(code) * kRefV / 4096.0f; }

private:
    I2cBus& bus_;
    uint8_t addr_;
};

struct OutputStageConfig {
    uint8_t expander = 0x20;
    uint8_t sense[2] = {0x48, 0x49};
    float isAmpsPerVolt = 1.25f;   // load A per IS volt (k_ILIS 1500 typ / 1.2 kOhm). PLACEHOLDER: measure
    float openLoadA = 0.020f;      // on, but less than this -> open load
    float isFaultV = 2.4f;         // IS at or above this -> switch fault (fault current, clamped)
    uint16_t settleMs = 200;       // after switching on, before the open-load check
    uint16_t senseMask = 0xFFFF;   // outputs whose current is checked (spare ones: clear)
    uint8_t lostAfter = 3;         // I2C errors in a row -> lost
    uint16_t retryMs = 100;
    uint16_t verifyMs = 50;        // read the expander back this often
    uint16_t sensePeriodMs = 2;    // one current channel this often (16 -> 32 ms round)
};

// io.* keys of the limits file.
OutputStageConfig outputStageConfigFrom(const Limits& l);

class OutputStage : public OutputPort {
public:
    OutputStage(I2cBus& bus, DigitalOut& doEn, const OutputStageConfig& cfg = OutputStageConfig{});

    // Every output off, expander set up, then DO_EN high. false: still lost
    // (retried by service()).
    bool begin(uint32_t nowMs);
    // The wanted outputs; sent by the next service().
    void write(uint16_t bits) override { wanted_ = bits; }
    // Call once per loop, right after write().
    void service(uint32_t nowMs);
    // Hold DO_EN low while h (the U9 watchdog latch has tripped): the
    // outputs are off in hardware anyway, and DO_EN low also switches U3 off
    // (SET1 = DO_EN), so no more timeouts. Released: DO_EN high again
    // (unless lost) with the outputs the sequencer wants now.
    void hold(bool h);
    bool held() const { return held_; }
    // Outputs whose 24 V supply is on now: helios::poweredOutputs() of the
    // inputs (E-stop chain, VALVES / IGNITER / ARM switches). An output only
    // draws current with DO_EN high and its supply on, so the open-load check
    // looks at those alone (and starts its settle time when they come on).
    // All by default.
    void setSupplied(uint16_t mask) { supplied_ = mask; }
    // Outputs that can draw current now: sent, supplied, not held.
    uint16_t live() const { return live_; }

    uint16_t health() const override;
    bool lost() const { return lost_; }
    uint16_t sent() const { return sent_; }
    uint16_t openLoad() const { return open_; }
    uint16_t faults() const { return fault_; }
    float currentA(int out) const { return amps_[out & 15]; }
    uint32_t i2cErrors() const { return errors_; }
    // ADS7828 0 (OUT0..7) or 1 (OUT8..15) not answering: no open-load or
    // switch-fault report for those outputs. The outputs themselves work.
    bool senseLost(int chip) const { return sense_[chip & 1].lost; }

private:
    struct SenseChip {
        bool lost = false;
        uint8_t errRun = 0;
        uint32_t triedMs = 0;
    };
    bool ok(bool good, uint32_t nowMs);
    void sense(uint32_t nowMs);

    Tca9555 tca_;
    Ads7828 adc_[2];
    DigitalOut& doEn_;
    OutputStageConfig cfg_;
    uint16_t wanted_ = 0;
    uint16_t sent_ = 0;
    uint16_t supplied_ = 0xFFFF;
    uint16_t live_ = 0;
    bool lost_ = true;
    bool held_ = false;
    uint8_t errRun_ = 0;       // expander errors in a row
    bool verifyNow_ = false;   // an ADS7828 did not answer: ask the expander at once
    SenseChip sense_[2];
    uint32_t errors_ = 0;
    uint32_t lastRetryMs_ = 0;
    uint32_t lastVerifyMs_ = 0;
    uint32_t lastSenseMs_ = 0;
    uint8_t nextSense_ = 0;
    uint32_t onSince_[16] = {};
    float amps_[16] = {};
    uint16_t open_ = 0;
    uint16_t fault_ = 0;
};

class InputStage {
public:
    InputStage(I2cBus& bus, DigitalIn* irq, uint8_t addr = 0x21, uint16_t pollMs = 10)
        : tca_(bus, addr), irq_(irq), pollMs_(pollMs) {}

    bool begin(uint32_t nowMs);
    // The 16 raw input bits (in:: order); 0 while lost.
    uint16_t read(uint32_t nowMs);
    bool lost() const { return lost_; }
    uint32_t i2cErrors() const { return errors_; }

private:
    Tca9555 tca_;
    DigitalIn* irq_;
    uint16_t pollMs_;
    uint16_t bits_ = 0;
    bool lost_ = true;
    uint8_t errRun_ = 0;
    uint32_t errors_ = 0;
    uint32_t lastReadMs_ = 0;
};

}  // namespace fw
}  // namespace helios

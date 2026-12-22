// HELIOS 1 PCU — sensor glue for the Teensy 4.1 (wiring schematic Rev B.4):
//   SPI1 + decoders U5/U6: AFE-S1..S5 (ADS131M08, DMA bursts on DRDY_S /
//        DRDY_S2), 3 ADS1220, 7 MAX31865, 8 MAX31856 (blocking, between
//        bursts)
//   SPI0: AD7606 (DMA on BUSY, conversions paced by a PWM on FAST_CONVST)
//
// The helios headers come before <Arduino.h>: Teensy's wiring.h defines a
// bit() macro that clashes with helios::bit() in io.h.
#include "sensors_teensy.h"

#include "ad7606.h"
#include "adc_scheduler.h"
#include "ads1220.h"
#include "pins.h"
#include "sensor_frontend.h"

#include <Arduino.h>

#include <cstdio>

#include <EventResponder.h>
#include <SPI.h>

namespace helios::fw {

namespace {

// ADS131M08: SPI mode 1, up to 25 MHz. MAX31865 / MAX31856 / ADS1220: mode 1,
// up to 4-5 MHz. AD7606 serial: SCLK idles high, CS falling puts the MSB on
// DOUTA and each SCLK rising edge the next bit, so the master reads on the
// falling edge: SPI_MODE2 (CPOL 1, CPHA 0; as the Linux adi,ad7606 binding:
// spi-cpol only). Up to ~17 MHz at VDRIVE 3.3 V. CHECK ON THE BENCH: values
// off by a factor of 2 or with the sign wrong mean a lost or extra bit.
const SPISettings kAdcSpi(20000000, MSBFIRST, SPI_MODE1);
const SPISettings kSlowSpi(4000000, MSBFIRST, SPI_MODE1);
const SPISettings kFastSpi(15000000, MSBFIRST, SPI_MODE2);
constexpr uint32_t kDynRateHz = 20000;  // FrontendConfig::dynRateHz

// ---- chip select through the decoders ------------------------------------------
// Address first, then the enable: the decoder never sees a half-set address
// while enabled. Both enables are high (nothing selected) between transfers.
inline void select(uint8_t enPin, uint8_t y) {
    for (int b = 0; b < 4; ++b) digitalWriteFast(pins::kCsAddr[b], (y >> b) & 1u ? HIGH : LOW);
    digitalWriteFast(enPin, LOW);
}
inline void deselect() {
    digitalWriteFast(pins::kCsEnS, HIGH);
    digitalWriteFast(pins::kCsEnT, HIGH);
}

// One device behind a decoder, blocking.
class DecodedDevice : public SpiDevice {
public:
    DecodedDevice(const SPISettings& s, uint8_t enPin, uint8_t y) : settings_(s), en_(enPin), y_(y) {}
    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        SPI1.beginTransaction(settings_);
        select(en_, y_);
        SPI1.transfer(tx, rx, n);
        deselect();
        SPI1.endTransaction();
    }

private:
    SPISettings settings_;
    uint8_t en_, y_;
};

class TeensyIn : public DigitalIn {
public:
    explicit TeensyIn(uint8_t pin) : pin_(pin) {}
    void begin() { pinMode(pin_, INPUT); }
    bool read() const override { return digitalReadFast(pin_); }

private:
    uint8_t pin_;
};

class TeensyOut : public DigitalOut {
public:
    explicit TeensyOut(uint8_t pin) : pin_(pin) {}
    void begin(bool level) {
        pinMode(pin_, OUTPUT);
        digitalWriteFast(pin_, level ? HIGH : LOW);
    }
    void write(bool high) override { digitalWriteFast(pin_, high ? HIGH : LOW); }

private:
    uint8_t pin_;
};

// AFE frames on SPI1 by DMA. start() runs from an interrupt (DRDY, the
// previous DMA-done, or loop() when it releases the bus); the DMA-done event
// deselects and hands over to the scheduler.
class AfeAsyncSpi : public AsyncSpiBus {
public:
    void begin(void (*done)(EventResponderRef)) { event_.attachImmediate(done); }
    void start(uint8_t chip, const uint8_t* tx, uint8_t* rx, size_t n) override {
        SPI1.beginTransaction(kAdcSpi);
        select(pins::kCsEnS, pins::kAfeY[chip < 5 ? chip : 0]);
        SPI1.transfer(tx, rx, n, event_);
    }
    void finish() {
        deselect();
        SPI1.endTransaction();
    }
    uint32_t micros() const override { return ::micros(); }

private:
    EventResponder event_;
};

// AD7606 on SPI0 by DMA.
class DynAsyncSpi : public AsyncSpiBus {
public:
    void begin(void (*done)(EventResponderRef)) { event_.attachImmediate(done); }
    void start(uint8_t, const uint8_t* tx, uint8_t* rx, size_t n) override {
        SPI.beginTransaction(kFastSpi);
        digitalWriteFast(pins::kFastCs, LOW);
        SPI.transfer(tx, rx, n, event_);
    }
    void finish() {
        digitalWriteFast(pins::kFastCs, HIGH);
        SPI.endTransaction();
    }
    uint32_t micros() const override { return ::micros(); }

private:
    EventResponder event_;
};

class TeensyClock : public Clock {
public:
    uint32_t micros() const override { return ::micros(); }
    void delayMicros(uint32_t us) override { delayMicroseconds(us); }
};

AfeAsyncSpi g_afeAsync;
AdcScheduler g_scheduler(g_afeAsync);
DynAsyncSpi g_dynAsync;
Ad7606 g_dyn(g_dynAsync);

// AFE boards (blocking: used while the scheduler is stopped, to set them up).
DecodedDevice g_afeSpi[kAdcCount] = {
    {kAdcSpi, pins::kCsEnS, pins::kAfeY[0]}, {kAdcSpi, pins::kCsEnS, pins::kAfeY[1]},
    {kAdcSpi, pins::kCsEnS, pins::kAfeY[2]}, {kAdcSpi, pins::kCsEnS, pins::kAfeY[3]},
    {kAdcSpi, pins::kCsEnS, pins::kAfeY[4]},
};
// Slow chips: each transfer waits for a gap between bursts.
DecodedDevice g_lcRaw[kLcCount] = {
    {kSlowSpi, pins::kCsEnS, pins::kLoadCellY[0]}, {kSlowSpi, pins::kCsEnS, pins::kLoadCellY[1]},
    {kSlowSpi, pins::kCsEnS, pins::kLoadCellY[2]},
};
DecodedDevice g_rtdRaw[kRtdCount] = {
    {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 0}, {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 1},
    {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 2}, {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 3},
    {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 4}, {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 5},
    {kSlowSpi, pins::kCsEnT, pins::kRtdY0 + 6},
};
DecodedDevice g_tcRaw[kTcCount] = {
    {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 0}, {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 1},
    {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 2}, {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 3},
    {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 4}, {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 5},
    {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 6}, {kSlowSpi, pins::kCsEnT, pins::kTcY0 + 7},
};
SharedSpiDevice g_lcSpi[kLcCount] = {{g_lcRaw[0], g_scheduler}, {g_lcRaw[1], g_scheduler}, {g_lcRaw[2], g_scheduler}};
SharedSpiDevice g_rtdSpi[kRtdCount] = {{g_rtdRaw[0], g_scheduler}, {g_rtdRaw[1], g_scheduler},
                                       {g_rtdRaw[2], g_scheduler}, {g_rtdRaw[3], g_scheduler},
                                       {g_rtdRaw[4], g_scheduler}, {g_rtdRaw[5], g_scheduler},
                                       {g_rtdRaw[6], g_scheduler}};
SharedSpiDevice g_tcSpi[kTcCount] = {{g_tcRaw[0], g_scheduler}, {g_tcRaw[1], g_scheduler}, {g_tcRaw[2], g_scheduler},
                                     {g_tcRaw[3], g_scheduler}, {g_tcRaw[4], g_scheduler}, {g_tcRaw[5], g_scheduler},
                                     {g_tcRaw[6], g_scheduler}, {g_tcRaw[7], g_scheduler}};

// All five convert together: S1 and S3..S5 use DRDY_S, S2 its own line.
TeensyIn g_drdyS(pins::kDrdyS);
TeensyIn g_drdyS2(pins::kDrdyS2);
TeensyOut g_sync(pins::kAdcSync);
TeensyOut g_fastReset(pins::kFastReset);
TeensyClock g_clock;

Ads131m08 g_adc[kAdcCount] = {{g_afeSpi[0], g_drdyS}, {g_afeSpi[1], g_drdyS2}, {g_afeSpi[2], g_drdyS},
                              {g_afeSpi[3], g_drdyS}, {g_afeSpi[4], g_drdyS}};
Ads1220 g_lc[kLcCount] = {Ads1220(g_lcSpi[0], g_clock), Ads1220(g_lcSpi[1], g_clock), Ads1220(g_lcSpi[2], g_clock)};
Max31865 g_rtd[kRtdCount] = {Max31865(g_rtdSpi[0]), Max31865(g_rtdSpi[1]), Max31865(g_rtdSpi[2]),
                             Max31865(g_rtdSpi[3]), Max31865(g_rtdSpi[4]), Max31865(g_rtdSpi[5]),
                             Max31865(g_rtdSpi[6])};
Max31856 g_tc[kTcCount] = {Max31856(g_tcSpi[0]), Max31856(g_tcSpi[1]), Max31856(g_tcSpi[2]), Max31856(g_tcSpi[3]),
                           Max31856(g_tcSpi[4]), Max31856(g_tcSpi[5]), Max31856(g_tcSpi[6]), Max31856(g_tcSpi[7])};

SensorFrontend::Hardware hardware() {
    SensorFrontend::Hardware h;
    for (int i = 0; i < kAdcCount; ++i) h.adc[i] = &g_adc[i];
    for (int i = 0; i < kRtdCount; ++i) h.rtd[i] = &g_rtd[i];
    for (int i = 0; i < kTcCount; ++i) h.tc[i] = &g_tc[i];
    for (int i = 0; i < kLcCount; ++i) h.lc[i] = &g_lc[i];
    h.dyn = &g_dyn;
    h.syncReset = &g_sync;
    h.clock = &g_clock;
    h.scheduler = &g_scheduler;
    return h;
}

FrontendConfig frontendConfig() {
    FrontendConfig c;
    c.dynRateHz = kDynRateHz;
    return c;
}

SensorFrontend g_frontend(hardware(), frontendConfig());

void onAfeDmaDone(EventResponderRef) {
    g_afeAsync.finish();
    g_scheduler.onDone();
}
void onDynDmaDone(EventResponderRef) {
    g_dynAsync.finish();
    g_dyn.onDone();
}
void onDrdyS() { g_scheduler.onDrdy(micros(), 0); }
void onDrdyS2() { g_scheduler.onDrdy(micros(), 1); }
void onFastBusy() { g_dyn.onBusy(); }

}  // namespace

void sensorsBegin() {
    // Nothing selected before SPI1 starts (the enables also have pull-ups).
    for (uint8_t p : pins::kCsAddr) {
        pinMode(p, OUTPUT);
        digitalWriteFast(p, LOW);
    }
    pinMode(pins::kCsEnS, OUTPUT);
    pinMode(pins::kCsEnT, OUTPUT);
    deselect();
    pinMode(pins::kFastCs, OUTPUT);
    digitalWriteFast(pins::kFastCs, HIGH);
    pinMode(pins::kFastConvst, OUTPUT);
    digitalWriteFast(pins::kFastConvst, LOW);
    g_sync.begin(true);
    g_fastReset.begin(false);
    g_drdyS.begin();
    g_drdyS2.begin();
    pinMode(pins::kFastBusy, INPUT);

    SPI.begin();
    SPI1.setMISO(39);
    SPI1.begin();
    g_afeAsync.begin(onAfeDmaDone);
    g_dynAsync.begin(onDynDmaDone);

    // AD7606: reset, then a conversion every 1 / kDynRateHz (CONVST high
    // ~5 µs per period), BUSY falling -> DMA.
    Ad7606::reset(g_fastReset, g_clock);
    attachInterrupt(digitalPinToInterrupt(pins::kFastBusy), onFastBusy, FALLING);

    attachInterrupt(digitalPinToInterrupt(pins::kDrdyS), onDrdyS, FALLING);
    attachInterrupt(digitalPinToInterrupt(pins::kDrdyS2), onDrdyS2, FALLING);
    g_frontend.begin(millis());  // configures the chips, then starts the scheduler and the AD7606 reader

    analogWriteResolution(8);
    analogWriteFrequency(pins::kFastConvst, kDynRateHz);
    analogWrite(pins::kFastConvst, 26);  // 10 % duty
}

void sensorsConfigure(const Limits& limits) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        if (SensorFrontend::parseDaq(kChannels[c].daq).source != SensorFrontend::Source::None)  // by its Signal
            g_frontend.setCal(c, defaultCal(c, limits));
    }
}

void sensorsPoll() { g_frontend.poll(millis()); }

void sensorsRead(Snapshot& snap, uint32_t nowMs) { g_frontend.fill(snap, nowMs); }

const SensorFrontend& sensorsFrontend() { return g_frontend; }

bool sensorsReport(uint32_t nowMs, char* out, size_t cap) {
    static uint32_t lastMs = 0, lastRing = 0, lastDyn = 0;
    static bool saidStuck = false, begun = false;
    if (g_scheduler.stuck() && !saidStuck) {
        saidStuck = true;
        std::snprintf(out, cap, "SPI1 lost: a DMA interrupt never came, no AFE/RTD/TC/load cell data until a restart");
        return true;
    }
    if (!begun) {
        // Nothing takes the frames while setup() runs (SD card, Ethernet): the
        // queues overflow at every boot. That is not a slow loop.
        begun = true;
        lastMs = nowMs;
        lastRing = g_scheduler.dropped();
        lastDyn = g_dyn.dropped() + g_dyn.overruns();
        return false;
    }
    if (nowMs - lastMs < 10000) return false;
    lastMs = nowMs;
    const uint32_t ring = g_scheduler.dropped(), dyn = g_dyn.dropped() + g_dyn.overruns();
    const uint32_t r = ring - lastRing, d = dyn - lastDyn;
    lastRing = ring;
    lastDyn = dyn;
    if (r == 0 && d == 0) return false;
    std::snprintf(out, cap, "adc: %lu AFE frames and %lu AD7606 frames lost in 10 s (loop too slow)",
                  static_cast<unsigned long>(r), static_cast<unsigned long>(d));
    return true;
}

}  // namespace helios::fw

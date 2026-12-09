// HELIOS 1 PCU — sensor glue for the Teensy 4.1: SPI ports, chip selects,
// DRDY lines, the shared ADS131M08 SYNC/RESET line, and the DRDY interrupt
// + DMA path that reads the F board at 32 kSPS (AdcScheduler).
//
// The helios headers come before <Arduino.h>: Teensy's wiring.h defines a
// bit() macro that clashes with helios::bit() in io.h.
#include "sensors_teensy.h"

#include "adc_scheduler.h"
#include "pins.h"
#include "sensor_frontend.h"

#include <Arduino.h>
#include <EventResponder.h>
#include <SPI.h>

namespace helios::fw {

namespace {

// ADS131M08: SPI mode 1, up to 25 MHz. MAX31865/MAX31856: mode 1 or 3, up to 5 MHz.
const SPISettings kAdcSpi(20000000, MSBFIRST, SPI_MODE1);
const SPISettings kSlowSpi(4000000, MSBFIRST, SPI_MODE1);

class TeensySpiDevice : public SpiDevice {
public:
    TeensySpiDevice(SPIClass& bus, const SPISettings& settings, uint8_t cs)
        : bus_(bus), settings_(settings), cs_(cs) {}
    void begin() {
        pinMode(cs_, OUTPUT);
        digitalWriteFast(cs_, HIGH);
    }
    void transfer(const uint8_t* tx, uint8_t* rx, size_t n) override {
        bus_.beginTransaction(settings_);
        digitalWriteFast(cs_, LOW);
        bus_.transfer(tx, rx, n);
        digitalWriteFast(cs_, HIGH);
        bus_.endTransaction();
    }

private:
    SPIClass& bus_;
    SPISettings settings_;
    uint8_t cs_;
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

// Main SPI bus for the four ADCs, driven by DMA. start() runs from an
// interrupt (DRDY or the previous DMA-done); the DMA-done event ends the
// transaction and hands over to the scheduler.
class TeensyAsyncSpi : public AsyncSpiBus {
public:
    void begin(void (*done)(EventResponderRef)) { event_.attachImmediate(done); }
    void start(uint8_t chip, const uint8_t* tx, uint8_t* rx, size_t n) override {
        cs_ = pins::kAdcCs[chip < pins::kAdcPinned ? chip : 0];  // the scheduler only starts pinned chips
        SPI.beginTransaction(kAdcSpi);
        digitalWriteFast(cs_, LOW);
        SPI.transfer(tx, rx, n, event_);
    }
    void finish() {
        digitalWriteFast(cs_, HIGH);
        SPI.endTransaction();
    }

private:
    EventResponder event_;
    volatile uint8_t cs_ = 0;
};

class TeensyClock : public Clock {
public:
    uint32_t micros() const override { return ::micros(); }
    void delayMicros(uint32_t us) override { delayMicroseconds(us); }
};

// Stage 1: chips with a chip select on this Teensy (pins.h); the frontend
// reports the others (S5, R.6, T.6, T.7) NotFitted.
static_assert(pins::kAdcPinned == 4 && pins::kRtdPinned == 6 && pins::kTcPinned == 6,
              "update the chip arrays below with pins.h");
static_assert(pins::kAdcPinned <= kAdcCount && pins::kRtdPinned <= kRtdCount && pins::kTcPinned <= kTcCount,
              "more chip selects than channels");
TeensySpiDevice g_adcSpi[pins::kAdcPinned] = {
    {SPI, kAdcSpi, pins::kAdcCs[0]}, {SPI, kAdcSpi, pins::kAdcCs[1]},
    {SPI, kAdcSpi, pins::kAdcCs[2]}, {SPI, kAdcSpi, pins::kAdcCs[3]},
};
TeensyIn g_drdy[pins::kAdcPinned] = {TeensyIn(pins::kAdcDrdy[0]), TeensyIn(pins::kAdcDrdy[1]),
                                     TeensyIn(pins::kAdcDrdy[2]), TeensyIn(pins::kAdcDrdy[3])};
TeensySpiDevice g_rtdSpi[pins::kRtdPinned] = {
    {SPI1, kSlowSpi, pins::kRtdCs[0]}, {SPI1, kSlowSpi, pins::kRtdCs[1]},
    {SPI1, kSlowSpi, pins::kRtdCs[2]}, {SPI1, kSlowSpi, pins::kRtdCs[3]},
    {SPI1, kSlowSpi, pins::kRtdCs[4]}, {SPI1, kSlowSpi, pins::kRtdCs[5]},
};
TeensySpiDevice g_tcSpi[pins::kTcPinned] = {
    {SPI1, kSlowSpi, pins::kTcCs[0]}, {SPI1, kSlowSpi, pins::kTcCs[1]},
    {SPI1, kSlowSpi, pins::kTcCs[2]}, {SPI1, kSlowSpi, pins::kTcCs[3]},
    {SPI1, kSlowSpi, pins::kTcCs[4]}, {SPI1, kSlowSpi, pins::kTcCs[5]},
};
TeensyOut g_syncReset(pins::kAdcSyncReset);
TeensyAsyncSpi g_asyncSpi;
DigitalIn* const g_drdyPtr[AdcScheduler::kChips] = {&g_drdy[0], &g_drdy[1], &g_drdy[2], &g_drdy[3], nullptr};
static_assert(kFastAdc < pins::kAdcPinned, "the fast ADC needs a chip select");
AdcScheduler g_scheduler(g_asyncSpi, g_drdyPtr, kFastAdc);
TeensyClock g_clock;

Ads131m08 g_adc[pins::kAdcPinned] = {{g_adcSpi[0], g_drdy[0]}, {g_adcSpi[1], g_drdy[1]},
                              {g_adcSpi[2], g_drdy[2]}, {g_adcSpi[3], g_drdy[3]}};
Max31865 g_rtd[pins::kRtdPinned] = {Max31865(g_rtdSpi[0]), Max31865(g_rtdSpi[1]), Max31865(g_rtdSpi[2]),
                             Max31865(g_rtdSpi[3]), Max31865(g_rtdSpi[4]), Max31865(g_rtdSpi[5])};
Max31856 g_tc[pins::kTcPinned] = {Max31856(g_tcSpi[0]), Max31856(g_tcSpi[1]), Max31856(g_tcSpi[2]),
                           Max31856(g_tcSpi[3]), Max31856(g_tcSpi[4]), Max31856(g_tcSpi[5])};

SensorFrontend::Hardware hardware() {
    SensorFrontend::Hardware h;
    for (int i = 0; i < pins::kAdcPinned; ++i) h.adc[i] = &g_adc[i];
    for (int i = 0; i < pins::kRtdPinned; ++i) h.rtd[i] = &g_rtd[i];
    for (int i = 0; i < pins::kTcPinned; ++i) h.tc[i] = &g_tc[i];
    h.syncReset = &g_syncReset;
    h.clock = &g_clock;
    h.scheduler = &g_scheduler;
    return h;
}

SensorFrontend g_frontend(hardware());

void onAdcDmaDone(EventResponderRef) {
    g_asyncSpi.finish();
    g_scheduler.onDone();
}

void onFastDrdy() { g_scheduler.onFastDrdy(); }

}  // namespace

void sensorsBegin() {
    g_syncReset.begin(true);
    for (auto& d : g_adcSpi) d.begin();
    for (auto& d : g_drdy) d.begin();
    for (auto& d : g_rtdSpi) d.begin();
    for (auto& d : g_tcSpi) d.begin();
    SPI.begin();
    SPI1.setMISO(39);
    SPI1.begin();
    g_asyncSpi.begin(onAdcDmaDone);
    // DMA-done and DRDY interrupts must not be held up by lower-priority work.
    attachInterrupt(digitalPinToInterrupt(pins::kAdcDrdy[kFastAdc]), onFastDrdy, FALLING);
    g_frontend.begin(millis());  // configures the chips, then starts the scheduler
}

void sensorsConfigure(const Limits& limits) {
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        if (SensorFrontend::parseDaq(kChannels[c].daq).source == SensorFrontend::Source::Adc)  // by its Signal
            g_frontend.setCal(c, defaultCal(c, limits));
    }
}

void sensorsPoll() { g_frontend.poll(millis()); }

void sensorsRead(Snapshot& snap, uint32_t nowMs) { g_frontend.fill(snap, nowMs); }

const SensorFrontend& sensorsFrontend() { return g_frontend; }

}  // namespace helios::fw

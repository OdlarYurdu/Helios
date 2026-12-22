#include "plant.h"

#include <algorithm>
#include <cmath>

#include "helios/io.h"

namespace helios::sim {
namespace {

constexpr float kAtm = 1.013f;
constexpr float kRegulatorBar = 3.8f;
constexpr float kNominalFlow = 0.52f;     // L/s per side
constexpr float kTankHeadFlow = 0.08f;    // L/s with the pumps stopped
// Pump rise at the design speed (SequencerConfig::pumpDesignKrpm, 26 krpm):
// the impellers are redesigned for 26 krpm so the pressure targets stay
// (LOX out ~27 bar, fuel out ~32 bar with the tanks at 3.8 bar). At another
// speed n: rise x (n / design)^2, flow x n / design (affinity laws).
// PLACEHOLDER until the pump team sends its curves.
constexpr float kLoxRiseBar = 23.5f;
constexpr float kFuelRiseBar = 28.5f;
constexpr float kPcRiseBar = 19.0f;       // Pc above 1 atm at the design flow
constexpr float kPowerKw[2] = {3.48f, 4.23f};  // electrical, at the design speed
constexpr float kPackOhm = 0.035f;

// First-order lag: move x toward target with time constant tau (s).
void lag(float& x, float target, float tau, float dt) {
    x += (target - x) * (1.0f - std::exp(-dt / tau));
}

bool on(uint16_t outputs, uint8_t i) { return (outputs & bit(i)) != 0; }

// Flow at full pump speed, as a fraction of the design flow, when a pump gives
// `scale` times its design rise. The injector passes flow ~ sqrt(dp) and Pc
// rises with flow (Pc - 1 atm = kPcRiseBar * x), so x solves
//   dpNom * x^2 + kPcRiseBar * x - (tank + scale * rise) = 0,
// with dpNom the injector drop at the design point (x = 1 when scale = 1).
float flowAtRise(float riseBar, float scale) {
    const float dpNom = kRegulatorBar + riseBar - kPcRiseBar;
    const float c = kRegulatorBar + scale * riseBar;
    return (-kPcRiseBar + std::sqrt(kPcRiseBar * kPcRiseBar + 4.0f * dpNom * c)) / (2.0f * dpNom);
}

}  // namespace

Plant::Plant(uint32_t seed) : rng_(seed) {
    switches_ = bit(in::SAFE_CHAIN) | bit(in::ARM_KEY) | bit(in::VALVES_SW) | bit(in::IGNITER_SW);
    for (uint8_t c = 0; c < kChannelCount; ++c) ref_[c] = builtInChannel(c).reference;
}

float Plant::noise(float sd) { return sd * gauss_(rng_); }

void Plant::setSwitch(uint8_t input, bool v) {
    if (input < in::SAFE_CHAIN || input > in::IGNITER_SW) return;
    if (v) switches_ |= bit(input);
    else switches_ &= static_cast<uint16_t>(~bit(input));
}

void Plant::setFault(SimFault f, bool v) {
    const uint16_t b = static_cast<uint16_t>(1u << static_cast<uint8_t>(f));
    faults_ = v ? (faults_ | b) : (faults_ & static_cast<uint16_t>(~b));
}

void Plant::refill() {
    loxLevel_ = 92.0f;
    fuelLevel_ = 92.0f;
    heBar_ = 300.0f;
}

void Plant::step(uint32_t dtMs, uint16_t commanded, const float pumpCmd[2], const float* tvcCmd) {
    using namespace out;
    const float dt = static_cast<float>(dtMs) * 0.001f;
    const uint16_t o = helios::poweredOutputs(commanded, switches_);
    powered_ = o;

    // Valve and contactor travel (≈60 ms valves, ≈30 ms contactors).
    lag(loxMainPos_, on(o, V10_LOX_MAIN) ? 1.f : 0.f, 0.02f, dt);
    lag(fuelMainPos_, on(o, V15_FUEL_MAIN) ? 1.f : 0.f, 0.02f, dt);
    lag(k1Pos_, on(o, K1_CONTACTOR) ? 1.f : 0.f, 0.01f, dt);
    lag(k2Pos_, on(o, K2_CONTACTOR) ? 1.f : 0.f, 0.01f, dt);

    // TVC servos: powered from 24V_ARM (assumption), ~0.15 s to settle.
    if (tvcCmd) {
        tvcCmd_[0] = tvcCmd[0];
        tvcCmd_[1] = tvcCmd[1];
    }
    const bool servoPower = (switches_ & bit(in::SAFE_CHAIN)) && (switches_ & bit(in::ARM_KEY));
    for (int i = 0; i < 2; ++i) {
        const bool stuck = i == 0 && fault(SimFault::TvcServoStuck);
        if (servoPower && !stuck) lag(tvcDeg_[i], tvcCmd_[i], 0.15f, dt);
    }

    // PT-20-2 drifts high at 0.3 bar/s up to +3 bar (SimFault::PairDrift).
    if (fault(SimFault::PairDrift)) drift_ = std::min(3.0f, drift_ + 0.3f * dt);
    else drift_ = 0.0f;

    // Tanks: He through the regulator when V1 is open and the vent is shut.
    const bool heOpen = on(o, V1_HE_ISOLATION) && heBar_ > 10.0f;
    const float loxReg = fault(SimFault::LoxTankOverpressure) ? 5.6f : kRegulatorBar;
    auto tank = [&](float& p, bool ventClosed, float reg) {
        if (!ventClosed) lag(p, 0.0f, 1.5f, dt);
        else if (heOpen) lag(p, reg, 2.5f, dt);
    };
    tank(loxTank_, on(o, V4_LOX_VENT), loxReg);
    tank(fuelTank_, on(o, V6_FUEL_VENT), kRegulatorBar);
    if (heOpen && (loxTank_ < loxReg - 0.05f || fuelTank_ < kRegulatorBar - 0.05f)) {
        heBar_ -= 0.4f * dt;
    }

    // Pumps follow the controller only while their contactor is closed.
    // Overspeed fault: the pump loses its load (e.g. cavitation), so the
    // speed runs away but the head does not rise with it.
    const float overspeed = fault(SimFault::LoxPumpOverspeed) && k1Pos_ > 0.5f && pumpCmd[0] > 1.0f ? 10.0f : 0.0f;
    lag(overspeed_, overspeed, 0.12f, dt);
    const float target0 = k1Pos_ > 0.5f ? pumpCmd[0] : 0.0f;
    const float target1 = k2Pos_ > 0.5f ? pumpCmd[1] : 0.0f;
    lag(rpm_[0], target0, target0 > rpm_[0] ? 0.12f : 0.25f, dt);
    lag(rpm_[1], target1, target1 > rpm_[1] ? 0.12f : 0.25f, dt);

    // Flow: a little from tank pressure alone, the rest from the pump. An
    // empty tank gives nothing: the pump only churns helium.
    const float loxPath = on(o, V8_LOX_TANK_OUTLET) && loxLevel_ > 0.0f ? loxMainPos_ : 0.0f;
    const float fuelPath = on(o, V13_FUEL_TANK_OUTLET) && fuelLevel_ > 0.0f ? fuelMainPos_ : 0.0f;
    const float chill =
        on(o, V8_LOX_TANK_OUTLET) && on(o, V11_LOX_CHILL) && loxLevel_ > 0.0f ? 0.05f : 0.0f;
    const float loxTankHead = loxTank_ > 1.0f ? kTankHeadFlow : 0.0f;
    const float fuelTankHead = fuelTank_ > 1.0f ? kTankHeadFlow : 0.0f;
    const float rs = riseScale();
    const float loxPump = (kNominalFlow - kTankHeadFlow) * rpm_[0] / designKrpm_ * flowAtRise(kLoxRiseBar, rs);
    const float fuelPump = (kNominalFlow - kTankHeadFlow) * rpm_[1] / designKrpm_ * flowAtRise(kFuelRiseBar, rs);
    qLox_ = loxPath * (loxTankHead + loxPump) + chill;
    qFuel_ = fuelPath * (fuelTankHead + fuelPump);
    loxLevel_ = std::max(0.0f, loxLevel_ - qLox_ / tankLitres_[0] * 100.0f * dt);
    fuelLevel_ = std::max(0.0f, fuelLevel_ - qFuel_ / tankLitres_[1] * 100.0f * dt);

    // LOX side temperatures: cold while LOX flows, warms slowly otherwise.
    if (qLox_ > 0.01f) lag(loxInletC_, -183.0f, 8.0f, dt);
    else lag(loxInletC_, 15.0f, 120.0f, dt);
    if (loxPath > 0.5f && qLox_ > 0.05f) lag(loxInjC_, -178.0f, 1.0f, dt);
    else lag(loxInjC_, 15.0f, 60.0f, dt);

    // Igniter and combustion.
    const bool spark = on(o, E1_IGNITER) && !fault(SimFault::IgniterFails);
    lag(igniterA_, spark ? 3.2f : 0.0f, 0.005f, dt);
    const bool bothFlowing = qLox_ > 0.05f && qFuel_ > 0.05f && loxPath > 0.5f && fuelPath > 0.5f;
    if (bothFlowing && spark) burning_ = true;
    if (!bothFlowing) burning_ = false;
    float pcTarget = kAtm;
    if (burning_) {
        const float frac = std::min(qLox_, qFuel_) / kNominalFlow;
        const float scale = fault(SimFault::ChamberPressureLow) ? 0.85f : 1.0f;
        pcTarget = kAtm + kPcRiseBar * std::min(1.0f, frac) * scale;
    }
    lag(pc_, pcTarget, 0.03f, dt);
    lag(pc2_, pc_, 0.004f, dt);

    // Walls and jacket.
    const float wallHot[3] = {450.0f, 600.0f, 350.0f};
    for (int i = 0; i < 3; ++i) lag(wallC_[i], burning_ ? wallHot[i] : 20.0f, burning_ ? 4.0f : 40.0f, dt);
    lag(jacketMidC_, burning_ ? 60.0f : 20.0f, burning_ ? 2.0f : 30.0f, dt);
    lag(jacketOutC_, burning_ ? 110.0f : 20.0f, burning_ ? 2.0f : 30.0f, dt);

    // Motor batteries and controller bus.
    const float kPos[2] = {k1Pos_, k2Pos_};
    for (int i = 0; i < 2; ++i) {
        const float r = rpm_[i] / designKrpm_;
        const float pW = kPos[i] > 0.5f ? 30.0f + kPowerKw[i] * 1000.0f * r * r * r : 0.0f;
        const float v = packVoc_[i] - packI_[i] * kPackOhm;
        packI_[i] = v > 1.0f ? pW / v : 0.0f;
        packVoc_[i] -= pW * dt / 3600.0f / 222.0f * 8.4f;  // 222 Wh ≈ 8.4 V of swing

        const uint8_t kp = static_cast<uint8_t>(KP1_PRECHARGE + i);
        const float tau = (i == 0 && fault(SimFault::SlowPrecharge)) ? 1.5f : 0.15f;
        if (kPos[i] > 0.5f) bus_[i] = v;
        else if (on(o, kp)) lag(bus_[i], v, tau, dt);
        else lag(bus_[i], 0.0f, 6.0f, dt);  // bleed resistor
        lag(escC_[i], 28.0f + 0.12f * packI_[i], 15.0f, dt);
    }
    for (int i = 0; i < 4; ++i) lag(packC_[i], 24.0f + 0.03f * packI_[i / 2], 60.0f, dt);
}

void Plant::read(Snapshot& s) {
    // Discrete inputs.
    uint16_t in = switches_;
    if (loxMainPos_ > 0.9f) in |= bit(in::ZSO10_LOX_MAIN_OPEN);
    if (loxMainPos_ < 0.1f) in |= bit(in::ZSC10_LOX_MAIN_CLOSED);
    if (fuelMainPos_ > 0.9f) in |= bit(in::ZSO15_FUEL_MAIN_OPEN);
    if (fuelMainPos_ < 0.1f) in |= bit(in::ZSC15_FUEL_MAIN_CLOSED);
    if (k1Pos_ > 0.9f) in |= bit(in::K1_AUX);
    if (k2Pos_ > 0.9f) in |= bit(in::K2_AUX);
    s.inputs = in;

    float* v = s.value;
    // Pressure with 0.1 % of span noise. The model works in bar(g) for Bar
    // channels and bar(a) for BarA channels; the transmitter sends what its
    // own reference says (range.TAG.reference), and Sequencer::condition()
    // turns it back into the channel's unit.
    auto pr = [&](uint8_t c, float x) {
        float g = kChannels[c].unit == Unit::BarA ? x - kAtm : x;  // gauge
        if (c == ch::PT04 && fault(SimFault::GaugeAsAbsolute)) g -= kAtm;
        const float sensor = ref_[c] == PressureRef::Absolute ? g + kAtm : g;
        v[c] = sensor + noise(0.001f * (kChannels[c].max - kChannels[c].min));
    };
    const float loxInletA = kAtm + loxTank_ + 0.10f - 0.4f * (qLox_ / kNominalFlow) * (qLox_ / kNominalFlow);
    const float fuelInletA = kAtm + fuelTank_ + 0.08f - 0.4f * (qFuel_ / kNominalFlow) * (qFuel_ / kNominalFlow);
    const float r0 = rpm_[0] / designKrpm_, r1 = rpm_[1] / designKrpm_;
    const float rs = riseScale();
    const float loxOut = loxInletA - kAtm + rs * kLoxRiseBar * r0 * r0 * (loxMainPos_ < 0.5f ? 1.1f : 1.0f);
    const float fuelOut = fuelInletA - kAtm + rs * kFuelRiseBar * r1 * r1 * (fuelMainPos_ < 0.5f ? 1.1f : 1.0f);
    const float ql = qLox_ / kNominalFlow, qf = qFuel_ / kNominalFlow;
    const float regulator = loxTank_ > 0.5f || fuelTank_ > 0.5f ? kRegulatorBar : 0.0f;

    pr(ch::PT01, heBar_);
    v[ch::TT02] = 22.0f + noise(0.05f);
    pr(ch::PT03_1, regulator);
    pr(ch::PT03_2, regulator);
    pr(ch::PT04, loxTank_);
    v[ch::TT05] = -183.0f + noise(0.1f);
    v[ch::LT06] = loxLevel_ + noise(0.1f);
    const float points[4] = {25, 50, 75, 100};
    for (int i = 0; i < 4; ++i) v[ch::LP06_25 + i] = loxLevel_ >= points[i] - 0.5f ? 1.0f : 0.0f;
    pr(ch::PT07_1, fuelTank_);
    pr(ch::PT07_2, fuelTank_ - 0.02f);
    v[ch::TT08] = 18.0f + noise(0.05f);
    v[ch::LT09] = fuelLevel_ + noise(0.1f);
    v[ch::TT10_1] = loxInletC_ + noise(0.1f);
    v[ch::TT10_2] = loxInletC_ + 0.3f + noise(0.1f);
    pr(ch::PT11, loxInletA);
    // Pulse inputs: a stopped pump gives no edges, so the PCU reads 0, never
    // noise around 0 (the noise is still drawn: the random sequence stays).
    auto pulse = [](float krpm, float n) { return krpm > 0.05f ? std::max(0.0f, krpm + n) : 0.0f; };
    v[ch::ST12_1] = pulse(rpm_[0] + overspeed_, noise(0.01f));
    v[ch::ST12_2] = pulse(rpm_[0] + overspeed_, noise(0.01f));
    for (int i = 0; i < 2; ++i) v[ch::VT12_1 + i] = 1.5f + 12.0f * r0 * r0 + std::fabs(noise(0.3f));
    pr(ch::PT13, loxOut);
    v[ch::FT14] = 0.0f;  // calculated by the PCU (Sequencer::condition), not measured
    pr(ch::PT15, std::max(0.0f, loxOut - 2.0f * ql * ql));
    v[ch::TT16] = loxInjC_ + noise(0.1f);
    v[ch::TT17] = 18.0f + noise(0.05f);
    pr(ch::PT18_1, fuelInletA);
    pr(ch::PT18_2, fuelInletA);
    v[ch::ST19_1] = pulse(rpm_[1], noise(0.01f));
    v[ch::ST19_2] = pulse(rpm_[1], noise(0.01f));
    for (int i = 0; i < 2; ++i) v[ch::VT19_1 + i] = 1.5f + 13.0f * r1 * r1 + std::fabs(noise(0.3f));
    pr(ch::PT20_1, fuelOut);
    pr(ch::PT20_2, fuelOut + drift_);
    v[ch::FT21_1] = qFuel_ + noise(0.002f);
    v[ch::FT21_2] = qFuel_ + noise(0.002f);
    pr(ch::PT22, std::max(0.0f, fuelOut - 2.0f * qf * qf));
    v[ch::TT23] = 19.0f + noise(0.2f);
    v[ch::TT24] = jacketMidC_ + noise(0.3f);
    pr(ch::PT25, std::max(0.0f, fuelOut - 7.0f * qf * qf));
    v[ch::TT26_1] = jacketOutC_ + noise(0.3f);
    v[ch::TT26_2] = jacketOutC_ + noise(0.3f);
    pr(ch::PT27, std::max(0.0f, fuelOut - 7.0f * qf * qf));
    pr(ch::PT28, pc_);
    v[ch::PT28D] = (burning_ ? 0.3f : 0.0f) + std::fabs(noise(burning_ ? 0.05f : 0.005f));
    pr(ch::PT29_1, pc2_ + 0.05f);
    pr(ch::PT29_2, pc2_ - 0.03f);
    v[ch::TT30] = wallC_[0] + noise(0.5f);
    v[ch::TT31_1] = wallC_[1] + noise(0.5f);
    v[ch::TT31_2] = wallC_[1] + noise(0.5f);
    v[ch::TT32] = wallC_[2] + noise(0.5f);
    v[ch::VT33] = (burning_ ? 25.0f : 0.5f) + std::fabs(noise(burning_ ? 2.0f : 0.1f));
    v[ch::WT34] = std::max(0.0f, 2.2f * (pc_ - kAtm) / kPcRiseBar) + noise(0.005f);
    v[ch::IT35_1] = std::max(0.0f, igniterA_ + noise(0.02f));
    v[ch::IT35_2] = std::max(0.0f, igniterA_ + noise(0.02f));
    for (int i = 0; i < 2; ++i) {
        const uint8_t it = i == 0 ? ch::IT36_1A : ch::IT36_2A;
        const uint8_t et = i == 0 ? ch::ET36_1A : ch::ET36_2A;
        const float volts = packVoc_[i] - packI_[i] * kPackOhm;
        v[it] = std::max(0.0f, packI_[i] + noise(0.3f));
        v[it + 1] = std::max(0.0f, packI_[i] + noise(0.3f));
        v[et] = volts + noise(0.02f);
        v[et + 1] = volts + noise(0.02f);
    }
    for (int i = 0; i < 4; ++i) v[ch::TT37_1 + i] = packC_[i] + noise(0.05f);
    v[ch::TT38_1] = escC_[0] + noise(0.1f);
    v[ch::TT38_2] = escC_[0] + noise(0.1f);
    v[ch::TT38_CAN] = escC_[0];
    v[ch::TT39_1] = escC_[1] + noise(0.1f);
    v[ch::TT39_2] = escC_[1] + noise(0.1f);
    v[ch::TT39_CAN] = escC_[1];
    v[ch::BUS1] = bus_[0];
    v[ch::BUS2] = bus_[1];
    v[ch::ZT40_1] = tvcDeg_[0] + noise(0.02f);
    v[ch::ZT40_2] = tvcDeg_[1] + noise(0.02f);

    for (uint8_t i = 0; i < kChannelCount; ++i) s.status[i] = static_cast<uint8_t>(ChannelStatus::Ok);
    if (fault(SimFault::PT04Fails)) {
        v[ch::PT04] = 0.0f;
        s.status[ch::PT04] = static_cast<uint8_t>(ChannelStatus::WireBroken);
    }
    if (fault(SimFault::PackTempsNotFitted)) {
        for (int i = 0; i < 4; ++i) {
            v[ch::TT37_1 + i] = 0.0f;
            s.status[ch::TT37_1 + i] = static_cast<uint8_t>(ChannelStatus::NotFitted);
        }
    }
}

void Plant::actuatorHealth(uint16_t& bits, uint8_t vescFault[2]) const {
    bits = 0;
    vescFault[0] = vescFault[1] = 0;
    if (k1Pos_ < 0.5f) bits |= act::Vesc1Offline;
    if (k2Pos_ < 0.5f) bits |= act::Vesc2Offline;
    if (fault(SimFault::Vesc1Fault) && k1Pos_ >= 0.5f) {
        bits |= act::Vesc1Fault;
        vescFault[0] = 5;  // FET over temperature
    }
    const bool servoPower = (switches_ & bit(in::SAFE_CHAIN)) && (switches_ & bit(in::ARM_KEY));
    if (fault(SimFault::TvcServoStuck) && servoPower && std::fabs(tvcCmd_[0] - tvcDeg_[0]) > 1.0f)
        bits |= act::Tvc1Fault;
}

}  // namespace helios::sim

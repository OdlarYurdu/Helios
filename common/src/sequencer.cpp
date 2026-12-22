#include "helios/sequencer.h"

#include <cmath>

#include "helios/io.h"

namespace helios {

static_assert(kGroupCount <= 32, "Sequencer::groupWarn_ has a bit per group");

namespace {

constexpr uint8_t u8(State s) { return static_cast<uint8_t>(s); }

bool inRange(State s, State from, State to) { return u8(s) >= u8(from) && u8(s) <= u8(to); }

bool has(uint16_t inputs, uint8_t i) { return (inputs & bit(i)) != 0; }

// Saturating add of milliseconds.
uint32_t addMs(uint32_t a, uint32_t dt, uint32_t max = 0xFFFFFFFFu) { return a > max - dt ? max : a + dt; }

// NaN -> 0: a bad division must never reach a pump command.
float clamp01(float x) { return x > 0 ? (x < 1 ? x : 1) : 0; }

}  // namespace

Sequencer::Sequencer(const SequencerConfig& cfg) {
    Limits l = builtInLimits();
    l.cfg = cfg;
    setLimits(l);
}

Sequencer::Sequencer(const Limits& limits) { setLimits(limits); }

bool Sequencer::setLimits(const Limits& limits) {
    if (state_ != State::Safe) return false;  // locked once ARMED
    cfg_ = limits.cfg;
    redlineCount_ = limits.redlineCount <= kMaxRedlines ? limits.redlineCount : static_cast<uint8_t>(kMaxRedlines);
    for (uint8_t i = 0; i < redlineCount_; ++i) redlines_[i] = limits.redlines[i];
    for (int c = 0; c < kChannelCount; ++c) chan_[c] = limits.chan[c];
    voteTol_ = voteToleranceOf(limits);
    for (auto& p : persist_) p = 0;
    limitsInfo_ = limits.info;
    for (bool& b : bypassed_) b = false;
    anyBypassed_ = false;
    for (uint8_t i = 0; i < redlineCount_; ++i) {
        if (!redlines_[i].bypassed) continue;
        anyBypassed_ = true;
        for (uint8_t c = 0; c < kChannelCount; ++c)
            if (redlineCovers(redlines_[i], c)) bypassed_[c] = true;
    }
    reportBypass();
    return true;
}

Limits Sequencer::limits() const {
    Limits l;
    l.cfg = cfg_;
    for (uint8_t i = 0; i < redlineCount_; ++i) l.redlines[i] = redlines_[i];
    l.redlineCount = redlineCount_;
    for (int c = 0; c < kChannelCount; ++c) l.chan[c] = chan_[c];
    l.info = limitsInfo_;
    return l;
}

// One LimitBypassed event per switched-off limit: at boot (setLimits) and at
// every ARM, so the event log and the SD log show it for each test.
void Sequencer::reportBypass() {
    for (uint8_t i = 0; i < redlineCount_; ++i) {
        if (redlines_[i].bypassed) push(EventCode::LimitBypassed, redlines_[i].channel, i, 0);
    }
}

// ---------------------------------------------------------------- step ----

void Sequencer::condition(Snapshot& s, uint32_t nowMs) {
    const uint8_t ok = static_cast<uint8_t>(ChannelStatus::Ok);
    // Gauge / absolute pressure.
    for (uint8_t c = 0; c < kChannelCount; ++c) {
        if (s.status[c] != ok) continue;
        const Unit u = kChannels[c].unit;
        const PressureRef ref = chan_[c].reference;
        if (u == Unit::BarA && ref == PressureRef::Gauge) s.value[c] += cfg_.ambientBarA;
        if (u == Unit::Bar && ref == PressureRef::Absolute) s.value[c] -= cfg_.ambientBarA;
    }

    checkTachs(s, nowMs);

    // FT-14 LOX flow from the injector pressure drop.
    const Reading pc = readGroup(s.value, s.status, grp::PC, false, voteTolerance());
    const Reading inj = readChannel(s.value, s.status, ch::PT15);
    if (pc.valid && inj.valid && cfg_.loxDensityKgM3 > 0) {
        const float dpPa = (inj.value + cfg_.ambientBarA - pc.value) * 1.0e5f;
        const float speed = dpPa > 0 ? std::sqrt(2.0f * dpPa / cfg_.loxDensityKgM3) : 0.0f;  // m/s
        s.value[ch::FT14] = cfg_.ft14CdAmm2 * 1.0e-6f * speed * 1000.0f;                       // L/s
        s.status[ch::FT14] = ok;
    } else {
        s.value[ch::FT14] = 0;
        s.status[ch::FT14] = static_cast<uint8_t>(ChannelStatus::Stale);
    }

    // Slow cross-check in MAINSTAGE: the LOX the LT-06 level says has gone.
    const Reading level = readChannel(s.value, s.status, ch::LT06);
    if (state_ != State::Mainstage || !level.valid) {
        lt06WindowValid_ = false;
        ft14Mismatch_ = false;
        ft14LevelLps_ = 0;
        return;
    }
    if (!lt06WindowValid_) {
        lt06WindowValid_ = true;
        lt06WindowStart_ = level.value;
        lt06WindowStartMs_ = nowMs;
        return;
    }
    const uint32_t window = cfg_.ft14CheckWindowMs ? cfg_.ft14CheckWindowMs : 1000;
    if (nowMs - lt06WindowStartMs_ < window) return;
    const float litres = (lt06WindowStart_ - level.value) / 100.0f * cfg_.tankLitres[0];
    ft14LevelLps_ = litres / (static_cast<float>(nowMs - lt06WindowStartMs_) / 1000.0f);
    lt06WindowStart_ = level.value;
    lt06WindowStartMs_ = nowMs;
    const float calc = s.status[ch::FT14] == ok ? s.value[ch::FT14] : 0.0f;
    const float ref = std::fmax(std::fabs(ft14LevelLps_), 0.05f);
    const bool mismatch = std::fabs(calc - ft14LevelLps_) > cfg_.ft14CheckPct / 100.0f * ref;
    if (mismatch && !ft14Mismatch_) push(EventCode::FlowMismatch, ch::FT14, 0, ft14LevelLps_);
    ft14Mismatch_ = mismatch;
}

// Time from T0 in ms, negative before it. millis() wraps after 49.7 days;
// the modular difference is right as long as T0 is within 24.8 days. The
// conversion to signed is written out: casting a uint32_t above INT32_MAX
// is implementation-defined in C++17, and the old signed subtraction
// overflowed (undefined) when the count or burn crossed 2^31 ms.
int32_t Sequencer::sinceT0(uint32_t nowMs) const {
    const uint32_t d = nowMs - t0_;
    if (d <= 0x7FFFFFFFu) return static_cast<int32_t>(d);
    return -static_cast<int32_t>(~d) - 1;  // d - 2^32, without overflow
}

void Sequencer::checkTachs(Snapshot& s, uint32_t nowMs) {
    const uint8_t ok = static_cast<uint8_t>(ChannelStatus::Ok);
    const uint32_t gap = conditioned_ ? nowMs - lastConditionMs_ : 1;  // 0 when called twice in one ms
    const uint32_t dt = gap > kMaxStepMs ? kMaxStepMs : gap;
    lastConditionMs_ = nowMs;
    conditioned_ = true;
    const uint8_t tach[4] = {ch::ST12_1, ch::ST12_2, ch::ST19_1, ch::ST19_2};
    for (uint8_t i = 0; i < 4; ++i) {
        const uint8_t c = tach[i];
        const uint8_t j = static_cast<uint8_t>(i ^ 1u);  // its partner on the same pump
        if (tachDead_[i]) {
            s.status[c] = static_cast<uint8_t>(ChannelStatus::Stale);
            continue;
        }
        const bool stopped = s.status[c] == ok && s.value[c] < cfg_.pumpsStoppedKrpm;
        const bool partnerTurning = !tachDead_[j] && s.status[tach[j]] == ok && s.value[tach[j]] >= kTachPartnerKrpm;
        tachZeroMs_[i] = stopped && partnerTurning ? addMs(tachZeroMs_[i], dt) : 0;
        if (tachZeroMs_[i] >= kTachDeadMs) {
            tachDead_[i] = true;  // watchSensors reports it (SensorFault, Stale)
            s.status[c] = static_cast<uint8_t>(ChannelStatus::Stale);
        }
    }
}

void Sequencer::step(uint32_t nowMs, const Snapshot& s, bool heartbeatOk) {
    now_ = nowMs;
    const uint32_t dt = stepped_ ? nowMs - lastStepMs_ : 1;
    stepMs_ = dt < 1 ? 1 : (dt > kMaxStepMs ? kMaxStepMs : dt);
    lastStepMs_ = nowMs;
    stepped_ = true;

    if (heartbeatOk != heartbeatOk_) {
        push(heartbeatOk ? EventCode::HeartbeatBack : EventCode::HeartbeatLost, kNoChannel, 0, 0);
        heartbeatOk_ = heartbeatOk;
    }

    watchSensors(s);

    // SAFE check-out: a valve opened by hand closes when the console goes
    // silent, and on its own kManualMaxMs after its last ON.
    if (state_ == State::Safe && manual_ != 0) {
        if (!heartbeatOk_) manualOff(manual_, ManualOffReason::LinkLost);
        uint16_t old = 0;
        for (uint8_t i = 0; i < out::COUNT; ++i) {
            if ((manual_ & bit(i)) && nowMs - manualOnMs_[i] >= kManualMaxMs) old |= bit(i);
        }
        manualOff(old, ManualOffReason::TimeLimit);
    }

    // Safety layer L3: no heartbeat for cfg.heartbeatTimeoutMs (250 ms built-in).
    if (!heartbeatOk_ && state_ != State::Safe && state_ != State::Safing &&
        state_ != State::Shutdown && state_ != State::Purge) {
        abort(AbortReason::HeartbeatLost, kNoChannel, nowMs);
    }

    // No SD log before ignition: stop cold (see setSdLogOk). From IGNITION
    // on the burn goes on without it.
    if (!sdLogOk_ && (state_ == State::Armed || state_ == State::Pressurize || state_ == State::Chilldown ||
                      state_ == State::Ready || state_ == State::Terminal)) {
        abort(AbortReason::SdLogLost, kNoChannel, nowMs);
    }

    // A pump controller reports a fault or is offline (see setVescFault,
    // setVescOffline). The channel names the pump: ST-12-1 LOX, ST-19-1 fuel.
    for (int i = 0; i < 2; ++i) {
        const bool bad = isHot(state_) ? vescStopsBurn(i) : vescBad(i);
        if (bad && inRange(state_, State::Terminal, State::Mainstage))
            abort(AbortReason::VescFault, i ? ch::ST19_1 : ch::ST12_1, nowMs);
    }

    watchSwitches(s, nowMs);
    watchRedlines(s, nowMs);  // safety layer L1
    watchStuckContactors(s);
    runPrecharge(s, nowMs);
    // A transition inside runState: compute the new state's outputs now,
    // so no output of the old state is held for an extra millisecond. Two
    // transitions can fall on one tick (START -> MAINSTAGE -> SHUTDOWN with
    // the 1 s stage and the second Pc check at T+1.0 s), so run until the
    // state stays; a few passes at most (no state loops back on the same tick).
    for (int pass = 0; pass < 4; ++pass) {
        const State before = state_;
        runState(s, nowMs);
        if (state_ == before) break;
    }
    checks_ = computeChecks(s, heartbeatOk_);

    if (countdown_) tMs_ = sinceT0(nowMs);
}

// ------------------------------------------------------------ commands ----

AckResult Sequencer::command(const Command& c, uint32_t nowMs, const Snapshot& s) {
    now_ = nowMs;
    AckResult r = AckResult::Ok;
    const uint16_t in = s.inputs;

    switch (c.cmd) {
        case Cmd::Arm:
            if (state_ != State::Safe) { r = AckResult::WrongState; break; }
            if (!limitsInfo_.ok()) { r = AckResult::NoLimits; break; }
            if (!sdLogOk_) { r = AckResult::NoLog; break; }
            // A contactor that reads closed before it is commanded is welded
            // (or its aux contact is): the pre-charge would do nothing.
            if (!has(in, in::SAFE_CHAIN) || !has(in, in::ARM_KEY) || !heartbeatOk_ || !outputStageOk_ ||
                has(in, in::K1_AUX) || has(in, in::K2_AUX)) {
                r = AckResult::Interlock;
                break;
            }
            abortReason_ = AbortReason::None;
            abortChannel_ = kNoChannel;
            reportBypass();
            enter(State::Armed, nowMs);
            break;

        case Cmd::Pressurize:
            if (state_ != State::Armed) { r = AckResult::WrongState; break; }
            if (!prechargeDone() || !has(in, in::VALVES_SW)) { r = AckResult::Interlock; break; }
            enter(State::Pressurize, nowMs);
            break;

        case Cmd::Fire: {
            if (state_ != State::Ready) { r = AckResult::WrongState; break; }
            const uint16_t c2 = computeChecks(s, heartbeatOk_);
            if ((c2 & check::kAllForFire) != check::kAllForFire) { r = AckResult::Interlock; break; }
            enter(State::Terminal, nowMs);
            break;
        }

        case Cmd::Hold:
            if (state_ != State::Terminal || tMs_ >= cfg_.ignitionAtMs) { r = AckResult::WrongState; break; }
            enter(State::Ready, nowMs);
            break;

        case Cmd::Abort:
            // Always accepted. In SAFE there is no sequence to stop, but the
            // valves opened by hand for the check-out close.
            if (state_ == State::Safe) manualOff(manual_, ManualOffReason::Abort);
            abort(AbortReason::Operator, kNoChannel, nowMs);
            break;

        case Cmd::Safe:
            if (state_ == State::Armed) {
                enter(State::Safe, nowMs);
            } else if (state_ == State::Safing) {
                if (contactorsOn_) { r = AckResult::Interlock; break; }  // pumps still turning
                enter(State::Safe, nowMs);
            } else {
                r = AckResult::WrongState;
            }
            break;

        case Cmd::SetStage:
            if (state_ != State::Safe) { r = AckResult::WrongState; break; }
            if (c.arg != 1 && c.arg != 3 && c.arg != 5 && c.arg != 10) { r = AckResult::BadArgument; break; }
            stageSeconds_ = static_cast<uint8_t>(c.arg);
            push(EventCode::StageSet, kNoChannel, stageSeconds_, 0);
            break;

        case Cmd::SetOutput: {
            if (state_ != State::Safe) { r = AckResult::WrongState; break; }
            const uint32_t idx = c.arg >> 1;
            const bool on = c.arg & 1u;
            if (idx >= out::COUNT || !kOutputs[idx].manualAllowed) { r = AckResult::BadArgument; break; }
            if (on && kOutputs[idx].group == SupplyGroup::Valve &&
                (!has(in, in::SAFE_CHAIN) || !has(in, in::VALVES_SW))) {
                r = AckResult::Interlock;
                break;
            }
            // No heartbeat: step() would switch it off again at once
            // (ManualOff, LinkLost). Refuse it, as ARM is refused.
            if (on && !heartbeatOk_) {
                r = AckResult::Interlock;
                break;
            }
            if (on) {
                manual_ |= bit(static_cast<uint8_t>(idx));
                manualOnMs_[idx] = nowMs;  // every ON starts the kManualMaxMs time again
            } else {
                manual_ &= static_cast<uint16_t>(~bit(static_cast<uint8_t>(idx)));
            }
            push(EventCode::OutputSet, kNoChannel, static_cast<uint16_t>(idx), on ? 1.0f : 0.0f);
            break;
        }

        default:
            r = AckResult::Unknown;
            break;
    }

    if (r != AckResult::Ok) {
        push(EventCode::CommandRejected, kNoChannel, static_cast<uint16_t>(c.cmd), static_cast<float>(r));
    }
    return r;
}

// ------------------------------------------------------- state changes ----

void Sequencer::enter(State s, uint32_t now) {
    const State prev = state_;
    state_ = s;
    enteredAt_ = now;
    push(EventCode::StateChanged, kNoChannel, u8(s), static_cast<float>(u8(prev)));

    switch (s) {
        case State::Safe:
            manual_ = 0;
            tankVent_ = false;
            pump_[0] = pump_[1] = 0;
            pumpReleased_[0] = pumpReleased_[1] = false;
            countdown_ = false;
            tMs_ = 0;
            for (auto& p : precharge_) p = Precharge{};
            contactorsOn_ = false;
            for (int i = 0; i < 4; ++i) {
                tachDead_[i] = false;
                tachZeroMs_[i] = 0;
            }
            break;
        case State::Armed:
            manual_ = 0;
            tankVent_ = false;
            pumpReleased_[0] = pumpReleased_[1] = false;
            for (int i = 0; i < 4; ++i) {  // a tach dropped in SAFE gets a new chance with this test
                tachDead_[i] = false;
                tachZeroMs_[i] = 0;
            }
            for (auto& p : precharge_) {
                p = Precharge{};
                p.phase = 1;
                p.since = now;
            }
            break;
        case State::Pressurize:
        case State::Chilldown:
            inBand_ = false;  // hold timers start fresh in each state
            break;
        case State::Ready:
            countdown_ = false;
            tMs_ = 0;
            break;
        case State::Terminal:
            t0_ = now + static_cast<uint32_t>(cfg_.countdownMs);  // count.countdown_ms >= 3000
            tMs_ = -cfg_.countdownMs;
            countdown_ = true;
            igniterConfirmed_ = false;
            pc1Checked_ = false;
            checksBadMs_ = 0;
            break;
        case State::Shutdown:
            pumpAtShutdown_[0] = pump_[0];
            pumpAtShutdown_[1] = pump_[1];
            break;
        case State::Safing:
            pump_[0] = pump_[1] = 0;
            break;
        default:
            break;
    }
}

void Sequencer::setOutputStageOk(bool ok, uint32_t nowMs) {
    outputStageOk_ = ok;
    if (ok) return;
    // DO_EN is low (A20 lost or the watchdog latch): every output is off in
    // hardware, K1/K2 included, whatever the aux contacts read (A21 shares
    // the I2C bus and may be lost too). A contactor that was on has dropped
    // out: its pump is released (runState) and it is not asked for again
    // before SAFE, so A20 answering again cannot close it without the
    // pre-charge.
    for (auto& p : precharge_) {
        if (p.phase >= 1 && p.phase <= 3) {
            p.phase = 4;
            p.done = false;
        }
    }
    abort(AbortReason::OutputStageLost, kNoChannel, nowMs);
}

static_assert(out::COUNT <= 16, "manualOnMs_ has one slot per output bit");

void Sequencer::manualOff(uint16_t bits, ManualOffReason why) {
    const uint16_t off = manual_ & bits;
    if (off == 0) return;
    manual_ = static_cast<uint16_t>(manual_ & ~off);
    push(EventCode::ManualOff, kNoChannel, off, static_cast<float>(static_cast<uint8_t>(why)));
}

void Sequencer::abort(AbortReason r, uint8_t channel, uint32_t now) {
    if (state_ == State::Safe || state_ == State::Safing || state_ == State::Shutdown ||
        state_ == State::Purge) {
        return;  // already safe or already shutting down
    }
    abortReason_ = r;
    abortChannel_ = channel;
    push(EventCode::Aborted, channel, static_cast<uint16_t>(r), static_cast<float>(u8(state_)));
    // HOT ABORT: propellant is flowing, so run the controlled shutdown
    // (LOX main first). Otherwise go straight to SAFING.
    enter(isHot(state_) ? State::Shutdown : State::Safing, now);
}

// ------------------------------------------------------------ watchers ----

void Sequencer::watchSensors(const Snapshot& s) {
    for (uint8_t i = 0; i < kChannelCount; ++i) {
        if (s.status[i] == lastStatus_[i]) continue;
        if (s.status[i] == static_cast<uint8_t>(ChannelStatus::Ok)) {
            push(EventCode::SensorRecovered, i, 0, s.value[i]);
        } else {
            push(EventCode::SensorFault, i, s.status[i], s.value[i]);
        }
        lastStatus_[i] = s.status[i];
    }
}

void Sequencer::watchSwitches(const Snapshot& s, uint32_t now) {
    if (state_ == State::Safe || state_ == State::Safing || state_ == State::Shutdown ||
        state_ == State::Purge) {
        return;
    }
    const uint16_t in = s.inputs;
    if (!has(in, in::SAFE_CHAIN)) {
        abort(AbortReason::SafetyChainOpen, kNoChannel, now);
    } else if (!has(in, in::ARM_KEY)) {
        abort(AbortReason::ArmKeyOff, kNoChannel, now);
    } else if (inRange(state_, State::Pressurize, State::Mainstage) && !has(in, in::VALVES_SW)) {
        abort(AbortReason::ValvesSwitchOff, kNoChannel, now);
    } else if ((state_ == State::Terminal || state_ == State::Ignition) && !has(in, in::IGNITER_SW)) {
        abort(AbortReason::IgniterSwitchOff, kNoChannel, now);
    }
}

void Sequencer::watchRedlines(const Snapshot& s, uint32_t now) {
    // Warning only: redundant sensors that disagree. Raised per group once it
    // stays apart for vote.warn_ms, and cleared once it stays together as
    // long: during a fast transient (start, shutdown) two sensors with
    // different response times disagree for a few milliseconds, and noise
    // at the tolerance edge must not raise the warning again and again.
    const VoteTolerance tol = voteTolerance();
    for (uint8_t g = 0; g < kGroupCount; ++g) {
        const uint32_t bit = uint32_t{1} << g;
        const Reading rd = readGroup(s.value, s.status, g, true, tol);
        if (!rd.disagree) {
            groupApartMs_[g] = 0;
            groupAgreeMs_[g] = addMs(groupAgreeMs_[g], stepMs_);
            if (groupAgreeMs_[g] >= cfg_.voteWarnMs) groupWarn_ &= ~bit;
            continue;
        }
        groupAgreeMs_[g] = 0;
        groupApartMs_[g] = addMs(groupApartMs_[g], stepMs_);
        if (!(groupWarn_ & bit) && groupApartMs_[g] >= cfg_.voteWarnMs) {
            groupWarn_ |= bit;
            push(EventCode::PairDisagree, kGroups[g].member[0], g, rd.spread);
        }
    }

    for (uint8_t i = 0; i < redlineCount_; ++i) {
        const Redline& r = redlines_[i];
        if (r.bypassed || !(r.states & stateBit(state_))) {
            persist_[i] = 0;
            continue;
        }
        bool tripped = false;
        bool high = false;
        AbortReason why = AbortReason::Redline;
        if (r.low > -kNoLimit) {
            const Reading rd = readVoted(s.value, s.status, r.channel, false, tol);
            if (!rd.valid) { tripped = true; why = AbortReason::NoHealthySensor; }
            else if (rd.value < r.low) tripped = true;
        }
        if (!tripped && r.high < kNoLimit) {
            const Reading rd = readVoted(s.value, s.status, r.channel, true, tol);
            if (!rd.valid) { tripped = true; why = AbortReason::NoHealthySensor; }
            else if (rd.value > r.high) tripped = high = true;
        }
        if (!tripped) {
            persist_[i] = 0;
            continue;
        }
        persist_[i] = static_cast<uint16_t>(addMs(persist_[i], stepMs_, 0xFFFF));  // ms over the limit
        const uint16_t need = state_ == State::Start && r.persistStartMs ? r.persistStartMs : r.persistMs;
        if (persist_[i] >= need) {
            persist_[i] = 0;
            // A tank above its high limit, or nobody can tell: stop the gas
            // and vent (see tankVent()), also in SHUTDOWN, where abort()
            // changes nothing.
            const bool tank = r.channel == ch::PT04 || groupOf(r.channel) == grp::PT07;
            if (tank && (high || why == AbortReason::NoHealthySensor)) tankVent_ = true;
            abort(why, r.channel, now);
            return;
        }
    }
}

// ---------------------------------------------------------- pre-charge ----

void Sequencer::watchStuckContactors(const Snapshot& s) {
    for (uint8_t i = 0; i < 2; ++i) {
        const uint8_t ph = precharge_[i].phase;
        const bool driven = ph == 2 || ph == 3;
        const bool aux = inputStageOk_ && has(s.inputs, static_cast<uint8_t>(in::K1_AUX + i));
        stuckMs_[i] = aux && !driven ? addMs(stuckMs_[i], stepMs_) : 0;
    }
}

void Sequencer::runPrecharge(const Snapshot& s, uint32_t now) {
    for (uint8_t i = 0; i < 2; ++i) {
        Precharge& p = precharge_[i];
        // SAFING: a pre-charge that never finished stops here (KP, and K if
        // the overlap had begun, open): it must not go on to close K. A
        // finished one stays until the pumps have stopped (runState).
        if (state_ == State::Safing && !p.done) {
            p = Precharge{};
            continue;
        }
        const uint8_t busCh = static_cast<uint8_t>(ch::BUS1 + i);
        const Reading bus = readChannel(s.value, s.status, busCh);
        const Reading pack = readGroup(s.value, s.status, static_cast<uint8_t>(grp::ET36_1 + i), false, voteTolerance());
        const bool packOk = pack.valid && pack.value >= cfg_.minPackVoltage;

        switch (p.phase) {
            case 1: {  // KP on, wait for the bus to charge
                if (contactorStuck(i)) {  // closed without a command
                    p.phase = 4;
                    abort(AbortReason::ContactorFailed, kNoChannel, now);
                    break;
                }
                const bool good = packOk && bus.valid && bus.value >= cfg_.prechargeGoodFraction * pack.value;
                const bool timedOut = now - p.since >= cfg_.prechargeMaxMs;
                const bool acceptable = packOk && bus.valid && bus.value >= cfg_.prechargeFailFraction * pack.value;
                if (good || (timedOut && acceptable)) {
                    p.phase = 2;
                    p.since = now;
                    p.kOnAt = now;
                } else if (timedOut) {
                    p.phase = 4;
                    abort(AbortReason::PrechargeFailed, busCh, now);
                }
                break;
            }
            case 2:  // K and KP both on for a short overlap
                if (now - p.since >= cfg_.prechargeOverlapMs) {
                    p.phase = 3;
                    p.since = now;
                }
                break;
            case 3: {  // K on: wait for the aux contact, then keep watching it
                const bool aux = has(s.inputs, static_cast<uint8_t>(in::K1_AUX + i));
                if (!p.done) {
                    if (aux) {
                        p.done = true;
                        p.auxLost = false;
                        push(EventCode::PrechargeDone, kNoChannel, static_cast<uint16_t>(i + 1), bus.value);
                    } else if (now - p.kOnAt >= cfg_.contactorConfirmMs) {
                        p.phase = 4;
                        abort(AbortReason::ContactorFailed, kNoChannel, now);
                    }
                    break;
                }
                // Closed once: it must stay closed. Missing for longer than
                // precharge.contactor_confirm_ms (aux chatter under vibration
                // is shorter) = the contactor dropped out: stop driving it
                // (it must never close again onto an empty ESC bank without
                // the pre-charge) and abort. With A21 lost the aux contact is
                // unknown, not open: keep driving it (opening it would break
                // the pump current under load). The same while the battery
                // current still flows (IT-36, both sensors): the contactor is
                // closed and its aux circuit has failed, e.g. fuse F6
                // (24V_AUX feeds both aux contacts, not the coils). That
                // aborts too, but the pumps ramp down into their battery first
                // and K opens in SAFING, once they have stopped.
                if (aux || !inputStageOk_ || p.auxDead) {
                    p.auxLost = false;
                } else if (!p.auxLost) {
                    p.auxLost = true;
                    p.auxLostAt = now;
                } else if (now - p.auxLostAt >= cfg_.contactorConfirmMs) {
                    const Reading amps = readGroup(s.value, s.status, static_cast<uint8_t>(grp::IT36_1 + i), false,
                                                   voteTolerance());
                    if (amps.valid && amps.value >= kContactorCarriesA) {
                        p.auxDead = true;
                    } else {
                        p.phase = 4;
                        p.done = false;
                    }
                    abort(AbortReason::ContactorFailed, kNoChannel, now);
                }
                break;
            }
            default:
                break;
        }
    }
}

// --------------------------------------------------------------- states ----

void Sequencer::runState(const Snapshot& s, uint32_t now) {
    using namespace out;
    const uint32_t el = now - enteredAt_;
    const int32_t t = countdown_ ? sinceT0(now) : 0;
    uint16_t o = 0;

    const uint16_t pressurized = bit(V1_HE_ISOLATION) | bit(V4_LOX_VENT) | bit(V6_FUEL_VENT);
    const uint16_t chilling = pressurized | bit(V8_LOX_TANK_OUTLET) | bit(V11_LOX_CHILL);
    const uint16_t feeding = pressurized | bit(V8_LOX_TANK_OUTLET) | bit(V13_FUEL_TANK_OUTLET);

    switch (state_) {
        case State::Safe: {
            uint16_t allowed = 0;
            for (uint8_t i = 0; i < out::COUNT; ++i) {
                if (kOutputs[i].manualAllowed) allowed |= bit(i);
            }
            o = manual_ & allowed;
            pump_[0] = pump_[1] = 0;
            break;
        }

        case State::Armed:
            break;

        case State::Pressurize:
            o = pressurized;
            if (tanksInBand(s)) {
                if (!inBand_) {
                    inBand_ = true;
                    bandSince_ = now;
                } else if (now - bandSince_ >= cfg_.tankBandHoldMs) {
                    enter(State::Chilldown, now);
                    o = chilling;
                    break;
                }
            } else {
                inBand_ = false;
            }
            if (el >= cfg_.pressurizeTimeoutMs) abort(AbortReason::PressurizeTimeout, ch::PT04, now);
            break;

        case State::Chilldown:
            o = chilling;
            if (loxChilled(s)) {
                if (!inBand_) {
                    inBand_ = true;
                    bandSince_ = now;
                } else if (now - bandSince_ >= cfg_.chillHoldMs) {
                    enter(State::Ready, now);
                    break;
                }
            } else {
                inBand_ = false;
            }
            if (el >= cfg_.chilldownTimeoutMs) abort(AbortReason::ChilldownTimeout, ch::TT10_1, now);
            break;

        case State::Ready:
            o = chilling;
            break;

        case State::Terminal: {
            o = chilling | bit(V13_FUEL_TANK_OUTLET) | bit(HA1_SIREN);
            // A check lost for count.check_hold_ms aborts; at spark-on every
            // check must be good, so the grace never reaches IGNITION.
            const uint16_t c = computeChecks(s, heartbeatOk_);
            const bool good = (c & check::kAllForFire) == check::kAllForFire;
            checksBadMs_ = good ? 0 : addMs(checksBadMs_, stepMs_);
            if (!good && (checksBadMs_ >= cfg_.fireCheckHoldMs || t >= cfg_.ignitionAtMs)) {
                abort(AbortReason::FireCheckFailed, kNoChannel, now);
            } else if (t >= cfg_.ignitionAtMs) {
                enter(State::Ignition, now);
            }
            break;
        }

        case State::Ignition: {
            o = feeding | bit(E1_IGNITER) | bit(HA1_SIREN);  // chill valve closes
            const Reading ign = readGroup(s.value, s.status, grp::IT35, false, voteTolerance());
            if (ign.valid && ign.value >= cfg_.igniterConfirmA) igniterConfirmed_ = true;
            if (t >= cfg_.igniterConfirmByMs && !igniterConfirmed_) {
                abort(AbortReason::IgniterNoConfirm, ch::IT35_1, now);
            } else if (t >= 0) {
                enter(State::Start, now);
            }
            break;
        }

        case State::Start: {
            o = feeding | bit(V15_FUEL_MAIN) | bit(HA1_SIREN);  // T0: fuel lead
            if (t >= cfg_.loxMainOpenMs) o |= bit(V10_LOX_MAIN);
            if (t < cfg_.sparkOffMs) o |= bit(E1_IGNITER);
            const float ramp = clamp01(static_cast<float>(t - cfg_.rampStartMs) /
                                       static_cast<float>(cfg_.rampEndMs - cfg_.rampStartMs));
            pump_[0] = ramp * cfg_.pumpSetpointKrpm[0];
            pump_[1] = ramp * cfg_.pumpSetpointKrpm[1];

            // No healthy chamber sensor left at a check: say so, not "Pc low".
            const Reading pc = readGroup(s.value, s.status, grp::PC, false, voteTolerance());
            if (t >= cfg_.pcCheck1Ms && !pc1Checked_) {
                pc1Checked_ = true;
                if (!pc.valid) abort(AbortReason::NoHealthySensor, ch::PT28, now);
                else if (!(pc.value > cfg_.pcCheck1Bar)) abort(AbortReason::StartPcLow, ch::PT28, now);
            }
            if (state_ == State::Start && t >= cfg_.pcCheck2Ms) {
                if (!pc.valid) abort(AbortReason::NoHealthySensor, ch::PT28, now);
                else if (pc.value >= cfg_.pcCheck2Bar) enter(State::Mainstage, now);
                else abort(AbortReason::StartPcLow, ch::PT28, now);
            }
            break;
        }

        case State::Mainstage:
            o = feeding | bit(V15_FUEL_MAIN) | bit(V10_LOX_MAIN) | bit(HA1_SIREN);
            pump_[0] = cfg_.pumpSetpointKrpm[0];
            pump_[1] = cfg_.pumpSetpointKrpm[1];
            if (t >= static_cast<int32_t>(stageSeconds_) * 1000) enter(State::Shutdown, now);
            break;

        case State::Shutdown: {
            // LOX main closes at once, fuel main and tank outlets 0.2 s later.
            o = pressurized;
            if (el < cfg_.fuelMainLagMs) {
                o = static_cast<uint16_t>(o | bit(V15_FUEL_MAIN) | bit(V8_LOX_TANK_OUTLET) | bit(V13_FUEL_TANK_OUTLET));
            }
            if (tankVent_) {
                // A tank above its limit: no more He at once; the vents
                // (open when de-energised) open once the mains are closed.
                o = static_cast<uint16_t>(o & ~bit(V1_HE_ISOLATION));
                if (el >= cfg_.fuelMainLagMs) o = static_cast<uint16_t>(o & ~(bit(V4_LOX_VENT) | bit(V6_FUEL_VENT)));
            }
            // stop.pump_ramp_down_ms = 0 (allowed by the limits file): stop at once.
            const float k = cfg_.pumpRampDownMs == 0
                                ? 0.0f
                                : 1.0f - clamp01(static_cast<float>(el) / static_cast<float>(cfg_.pumpRampDownMs));
            pump_[0] = pumpAtShutdown_[0] * k;
            pump_[1] = pumpAtShutdown_[1] * k;
            // Never before the fuel main has closed (stop.fuel_main_lag_ms):
            // with pump_ramp_down_ms = 0 and pumps that already read stopped
            // (an abort early in START) PURGE would otherwise close both mains
            // together. The time-out waits for the lag too.
            if (el >= cfg_.fuelMainLagMs &&
                ((el >= cfg_.pumpRampDownMs && pumpsStopped(s)) || el >= cfg_.shutdownTimeoutMs)) {
                pump_[0] = pump_[1] = 0;
                enter(State::Purge, now);
            }
            break;
        }

        case State::Purge:
            // No purge valve on the ELEC-002 output list yet (S3 owes the
            // valve list). The state keeps the timing so the sequence is
            // complete. OUT15 (spare) is on the 24V_AUX supply, which the
            // E-stop does NOT cut: a purge valve needs an output on the
            // 24V_VALVE supply (io.cpp SupplyGroup::Valve and the A20 board).
            o = tankVent_ ? 0 : bit(V4_LOX_VENT) | bit(V6_FUEL_VENT);  // a tank above its limit vents
            pump_[0] = pump_[1] = 0;
            if (el >= cfg_.purgeMs) enter(State::Safing, now);
            break;

        case State::Safing:
            // Every valve off: mains close, vents open, He closes.
            pump_[0] = pump_[1] = 0;
            break;

        case State::COUNT:
            break;
    }

    // A pump whose battery is cut is released, not ramped down: the E-stop
    // chain and the ARM key open K1/K2 in hardware, and a contactor that
    // dropped out (phase 4) is no longer driven. A SET_RPM below the motor's
    // speed makes the VESC brake, and with its contactor open that energy
    // has nowhere to go but the VESC's own capacitor bank (over-voltage).
    // 0 -> SET_CURRENT 0: the pump coasts down on the liquid load.
    // With A21 lost the inputs are unknown, not open: A21 losing them cut
    // nothing (A21 is on 24V_AUX), so the ramp-down goes on into the battery.
    // A cut seen once is kept until SAFE or the next ARM: A21 lost a moment
    // after a real E-stop (the contactors breaking the pump current is a
    // likely moment for an I2C error) must not bring the ramp-down back.
    const bool supplyCut = inputStageOk_ && (!has(s.inputs, in::SAFE_CHAIN) || !has(s.inputs, in::ARM_KEY));
    for (uint8_t i = 0; i < 2; ++i) {
        if (supplyCut || precharge_[i].phase == 4) pumpReleased_[i] = true;
        if (pumpReleased_[i]) pump_[i] = 0;
    }

    // Contactors: open in SAFING once the pumps have stopped (or after
    // stop.contactor_open_ms if a speed sensor has failed: the pump command
    // is already zero).
    if (state_ == State::Safing && (pumpsStopped(s) || now - enteredAt_ >= cfg_.contactorOpenMaxMs)) {
        for (auto& p : precharge_) p = Precharge{};
    }
    contactorsOn_ = false;
    for (uint8_t i = 0; i < 2; ++i) {
        const uint8_t ph = precharge_[i].phase;
        const uint8_t k = static_cast<uint8_t>(K1_CONTACTOR + i);
        const uint8_t kp = static_cast<uint8_t>(KP1_PRECHARGE + i);
        if (ph == 1) o |= bit(kp);
        if (ph == 2) o = static_cast<uint16_t>(o | bit(k) | bit(kp));
        if (ph == 3) o |= bit(k);
        if (ph >= 1 && ph <= 3) contactorsOn_ = true;
    }

    if (state_ != State::Safe) o |= bit(HL1_BEACON);
    outputs_ = o;
}

// -------------------------------------------------------------- checks ----

bool Sequencer::tvcInPosition(const Snapshot& s) const {
    if (state_ == State::Safe) return false;  // servos unpowered
    const uint8_t chans[2] = {ch::ZT40_1, ch::ZT40_2};
    for (int i = 0; i < 2; ++i) {
        const Reading r = readChannel(s.value, s.status, chans[i]);
        if (!r.valid || std::fabs(r.value - cfg_.tvcHoldDeg[i]) > cfg_.tvcToleranceDeg) return false;
    }
    return true;
}

uint16_t Sequencer::computeChecks(const Snapshot& s, bool heartbeatOk) const {
    uint16_t c = 0;
    if (has(s.inputs, in::SAFE_CHAIN)) c |= check::SafeChain;
    if (has(s.inputs, in::ARM_KEY)) c |= check::ArmKey;
    if (has(s.inputs, in::VALVES_SW)) c |= check::ValvesSw;
    if (has(s.inputs, in::IGNITER_SW)) c |= check::IgniterSw;
    if (prechargeDone()) c |= check::Precharge;
    if (tanksInBand(s)) c |= check::TanksInBand;
    if (loxChilled(s)) c |= check::LoxChilled;
    if (heartbeatOk) c |= check::Link;
    if (pumpsStopped(s)) c |= check::PumpsStopped;
    if (tvcInPosition(s)) c |= check::TvcInPosition;
    if (sdLogOk_) c |= check::SdLog;
    if (vescOk()) c |= check::VescOk;

    bool sensorsOk = true;
    for (uint8_t i = 0; i < kChannelCount; ++i) {
        const Role r = kChannels[i].role;
        if (bypassed_[i]) continue;  // its limit is off: not needed for FIRE
        if ((r == Role::Abort || r == Role::ControlAbort) &&
            (s.status[i] != static_cast<uint8_t>(ChannelStatus::Ok) || !std::isfinite(s.value[i]))) {
            sensorsOk = false;
            break;
        }
    }
    if (sensorsOk) c |= check::SensorsOk;
    return c;
}

bool Sequencer::tanksInBand(const Snapshot& s) const {
    const Reading lox = readChannel(s.value, s.status, ch::PT04);  // one sensor (sensor list Rev A)
    // Two sensors that disagree: both must be in the band.
    const Reading fuelHigh = readGroup(s.value, s.status, grp::PT07, true, voteTolerance());
    const Reading fuelLow = readGroup(s.value, s.status, grp::PT07, false, voteTolerance());
    auto ok = [&](const Reading& low, const Reading& high) {
        return low.valid && high.valid && low.value >= cfg_.tankBandLowBar && high.value <= cfg_.tankBandHighBar;
    };
    return ok(lox, lox) && ok(fuelLow, fuelHigh);
}

bool Sequencer::loxChilled(const Snapshot& s) const {
    const Reading temp = readGroup(s.value, s.status, grp::TT10, true, voteTolerance());
    const Reading inlet = readChannel(s.value, s.status, ch::PT11);
    return temp.valid && inlet.valid && temp.value <= cfg_.chillTempC && inlet.value >= cfg_.npshMinBarA;
}

bool Sequencer::pumpsStopped(const Snapshot& s) const {
    const Reading a = readGroup(s.value, s.status, grp::ST12, true, voteTolerance());
    const Reading b = readGroup(s.value, s.status, grp::ST19, true, voteTolerance());
    return a.valid && b.valid && a.value < cfg_.pumpsStoppedKrpm && b.value < cfg_.pumpsStoppedKrpm;
}

// ------------------------------------------------------------ telemetry ----

void Sequencer::fillTelemetry(Telemetry& t) const {
    t.state = state_;
    t.abortReason = abortReason_;
    t.abortChannel = abortChannel_;
    t.stageSeconds = stageSeconds_;
    t.tMs = tMs_;
    t.outputs = outputs_;
    t.checks = checks_;
    t.pumpCmdKrpm[0] = pump_[0];
    t.pumpCmdKrpm[1] = pump_[1];
    t.tvcCmdDeg[0] = tvcCommandDeg(0);
    t.tvcCmdDeg[1] = tvcCommandDeg(1);
    uint16_t f = 0;
    if (heartbeatOk_) f |= flag::LinkAlive;
    if (state_ != State::Safe) f |= flag::ConfigLocked;
    if (groupWarn_) f |= flag::PairWarning;
    if (countdown_) f |= flag::CountdownActive;
    if (limitsInfo_.ok()) f |= flag::LimitsOk;
    if (anyBypassed_) f |= flag::LimitBypass;
    if (contactorStuck(0) || contactorStuck(1)) f |= flag::ContactorStuck;
    t.flags = static_cast<uint16_t>((t.flags & flag::SdOk) | f);
    t.limitsSource = static_cast<uint8_t>(limitsInfo_.source);
    t.limitsError = static_cast<uint8_t>(limitsInfo_.error);
    t.limitsVersion = limitsInfo_.version;
    t.limitsLine = limitsInfo_.line;
    t.limitsCrc = limitsInfo_.crc;
    t.groupWarn = groupWarn_;
    t.ft14LevelLps = ft14LevelLps_;
}

void Sequencer::push(EventCode code, uint8_t channel, uint16_t arg, float value) {
    const uint8_t idx = static_cast<uint8_t>((evHead_ + evCount_) % kEventSlots);
    events_[idx] = Event{code, channel, arg, value};
    if (evCount_ < kEventSlots) {
        ++evCount_;
    } else {
        evHead_ = static_cast<uint8_t>((evHead_ + 1) % kEventSlots);  // drop the oldest
    }
}

bool Sequencer::popEvent(Event& e) {
    if (evCount_ == 0) return false;
    e = events_[evHead_];
    evHead_ = static_cast<uint8_t>((evHead_ + 1) % kEventSlots);
    --evCount_;
    return true;
}

}  // namespace helios

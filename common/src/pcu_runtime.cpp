#include "helios/pcu_runtime.h"

#include <cstdio>

namespace helios {

PcuRuntime::PcuRuntime(Sequencer& seq, PacketSink& sink, LogWriter* log, const PcuRuntimeConfig& cfg)
    : seq_(seq), sink_(sink), log_(log), cfg_(cfg) {
    seq_.setSdLogOk(sdOk_);  // no log until the firmware reports one
}

bool PcuRuntime::heartbeatOk(uint32_t nowMs) const {
    // One heartbeat within the timeout.
    return heardHeartbeat_ && nowMs - lastHeartbeatMs_ <= seq_.config().heartbeatTimeoutMs;
}

bool PcuRuntime::locked() const {
    const State s = seq_.state();
    return haveOwner_ && s != State::Safe && s != State::Safing;
}

template <typename Encode>
void PcuRuntime::sendTo(uint32_t ip, uint32_t nowMs, Encode encode) {
    if (!hasGround_) return;  // nobody has talked to us yet
    uint8_t buf[kMaxPacket];
    Header h;
    h.seq = txSeq_++;
    h.timeMs = nowMs;
    const size_t n = encode(h, buf, sizeof buf);
    if (n == 0) return;
    if (sink_.send(buf, n, ip)) ++stats_.txPackets;
    else ++stats_.txFailed;
}

void PcuRuntime::onDatagram(const uint8_t* data, size_t len, uint32_t fromIp, uint32_t nowMs, uint32_t nowUs) {
    Header h;
    const uint8_t* p = nullptr;
    size_t n = 0;
    if (decodeFrame(data, len, h, p, n) != DecodeError::None) {
        ++stats_.rxBad;  // dropped without an answer
        return;
    }

    // Another console while the test is locked to the one that ARMED.
    const bool foreign = locked() && fromIp != ownerIp_;

    if (h.type == MsgType::Heartbeat) {
        if (n != 0) { ++stats_.rxBad; return; }
        ++stats_.rxGood;
        if (foreign) {  // does not keep the owner's link alive
            ++foreign_;
            noteForeign(fromIp, nowUs);
            return;
        }
        ++stats_.heartbeats;
        if (heardHeartbeat_) {
            const uint32_t gap = nowMs - lastHeartbeatMs_;
            if (gap > gapSinceStats_) gapSinceStats_ = gap;
        }
        heardHeartbeat_ = true;
        lastHeartbeatMs_ = nowMs;
        hasGround_ = true;
        groundIp_ = fromIp;
        return;
    }

    if (h.type != MsgType::Command) {
        ++stats_.rxBad;  // the PCU only accepts commands and heartbeats
        return;
    }
    Command c;
    if (!decodeCommand(p, n, c)) {
        ++stats_.rxBad;
        return;
    }
    ++stats_.rxGood;

    Ack a;
    a.commandSeq = h.seq;
    a.cmd = c.cmd;
    if (foreign) {
        // Only ABORT runs. The answer goes back to the stranger, telemetry
        // stays with the owner; no repeat bookkeeping (ABORT always runs).
        ++foreign_;
        noteForeign(fromIp, nowUs);
        if (c.cmd == Cmd::Abort) {
            a.result = seq_.command(c, nowMs, snap_);
            rotateToken();
        } else {
            a.result = AckResult::NotOwner;
        }
        a.token = token_;
        if (observer_ != nullptr) observer_->onCommand(c, a.result, nowMs);
        sendTo(fromIp, nowMs, [&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });
        logCommand(nowUs, h.seq, fromIp, c, a.result);
        return;
    }
    hasGround_ = true;
    groundIp_ = fromIp;

    // The same datagram twice (same sender, sequence number, command and
    // argument, within kDuplicateWindowMs): the network repeated it. Answer
    // with the first answer, do not run it again. ABORT always runs.
    const bool duplicate = c.cmd != Cmd::Abort && haveLastCmd_ && fromIp == lastCmdIp_ && h.seq == lastCmdSeq_ &&
                           c.cmd == lastCmd_.cmd && c.arg == lastCmd_.arg && nowMs - lastCmdMs_ <= kDuplicateWindowMs;
    if (duplicate) {
        ++duplicates_;
        a.result = lastCmdResult_;
        a.token = token_;
        send(nowMs, [&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });
        return;
    }

    // Replay guard: a command that starts something must carry the token of
    // the PCU's latest Telemetry or Ack. The token changes with every command
    // run, so a datagram played back later (or sent before the console saw
    // the last answer) is refused, not run; the ack gives the current token.
    if (commandNeedsToken(c) && c.token != token_) {
        ++stale_;
        a.result = AckResult::StaleToken;
        a.token = token_;
        if (observer_ != nullptr) observer_->onCommand(c, a.result, nowMs);
        send(nowMs, [&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });
        logCommand(nowUs, h.seq, fromIp, c, a.result);
        return;
    }

    // A command before the first sample (boot) sees an empty snapshot: all
    // inputs off, so anything but ABORT is refused by the interlocks.
    a.result = seq_.command(c, nowMs, snap_);
    rotateToken();
    a.token = token_;
    if (c.cmd == Cmd::Arm && a.result == AckResult::Ok) {  // this console owns the test now
        haveOwner_ = true;
        ownerIp_ = fromIp;
        notedCount_ = 0;
    }
    haveLastCmd_ = true;
    lastCmdIp_ = fromIp;
    lastCmdSeq_ = h.seq;
    lastCmd_ = c;
    lastCmdResult_ = a.result;
    lastCmdMs_ = nowMs;
    if (observer_ != nullptr) observer_->onCommand(c, a.result, nowMs);
    send(nowMs, [&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });

    logCommand(nowUs, h.seq, fromIp, c, a.result);
}

void PcuRuntime::seedCommandToken(uint32_t seed) {
    token_ = seed != 0 ? seed : kDefaultTokenSeed;
    rotateToken();
}

void PcuRuntime::rotateToken() {
    // xorshift32: never 0, a long cycle; no secret (the link is not
    // authenticated), it only has to change.
    uint32_t x = token_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    token_ = x;
}

void PcuRuntime::logCommand(uint32_t nowUs, uint32_t seq, uint32_t fromIp, const Command& c, AckResult r) {
    if (log_ == nullptr) return;
    LogCommand lc;
    lc.seq = seq;
    lc.fromIp = fromIp;
    lc.cmd = c;
    lc.result = r;
    log_->command(nowUs, lc);
}

// Names a stranger in the SD log once per lock (up to kMaxNoted of them).
void PcuRuntime::noteForeign(uint32_t ip, uint32_t nowUs) {
    for (uint8_t i = 0; i < notedCount_; ++i)
        if (noted_[i] == ip) return;
    if (notedCount_ >= kMaxNoted) return;
    noted_[notedCount_++] = ip;
    if (log_ == nullptr) return;
    char msg[200];
    std::snprintf(msg, sizeof msg,
                  "link: %u.%u.%u.%u is not the console that ARMED (%u.%u.%u.%u): its heartbeats are ignored "
                  "and its commands refused; only its ABORT runs",
                  static_cast<unsigned>(ip & 0xFFu), static_cast<unsigned>((ip >> 8) & 0xFFu),
                  static_cast<unsigned>((ip >> 16) & 0xFFu), static_cast<unsigned>(ip >> 24),
                  static_cast<unsigned>(ownerIp_ & 0xFFu), static_cast<unsigned>((ownerIp_ >> 8) & 0xFFu),
                  static_cast<unsigned>((ownerIp_ >> 16) & 0xFFu), static_cast<unsigned>(ownerIp_ >> 24));
    log_->text(nowUs, msg);
}

bool PcuRuntime::logThisTick(uint32_t nowMs) const {
    if (seq_.state() != State::Safe) return true;
    if (everNotSafe_ && nowMs - lastNotSafeMs_ <= cfg_.fullRateHoldMs) return true;
    return !loggedOnce_ || nowMs - lastLogMs_ >= cfg_.safeLogPeriodMs;
}

void PcuRuntime::fill(Telemetry& t) const {
    uint16_t f = 0;
    if (sdOk_) f |= flag::SdOk;
    t.flags = f;
    t.cmdToken = token_;
    seq_.fillTelemetry(t);
    t.inputs = snap_.inputs;
    t.actHealth = actHealth_;
    t.vescFault[0] = vescFault_[0];
    t.vescFault[1] = vescFault_[1];
    for (uint8_t i = 0; i < kChannelCount; ++i) {
        t.value[i] = snap_.value[i];
        t.status[i] = snap_.status[i];
    }
}

void PcuRuntime::sendTelemetry(uint32_t nowMs) {
    Telemetry t;
    fill(t);
    send(nowMs, [&](const Header& h, uint8_t* b, size_t c) { return encodeTelemetry(h, t, b, c); });
}

// The limits in use: one page to the ground station every limitsPagePeriodMs
// (the console has them all within a second of the link coming up), and all
// pages to the log at boot, once a minute and whenever they change.
void PcuRuntime::sendLimits(uint32_t nowMs, uint32_t nowUs) {
    const bool pageDue = hasGround_ && (!sentLimitsPage_ || nowMs - lastLimitsPageMs_ >= cfg_.limitsPagePeriodMs);
    const LimitsInfo& info = seq_.limitsInfo();
    const bool changed = !loggedLimits_ || info.crc != loggedLimitsInfo_.crc ||
                         info.version != loggedLimitsInfo_.version || info.source != loggedLimitsInfo_.source ||
                         info.error != loggedLimitsInfo_.error;
    const bool logDue = log_ != nullptr && (changed || nowMs - lastLimitsLogMs_ >= cfg_.limitsLogPeriodMs);
    if (!pageDue && !logDue) return;

    const Limits l = seq_.limits();
    LimitsPage p;
    if (pageDue) {
        if (nextLimitsPage_ >= limitsPageCount(l)) nextLimitsPage_ = 0;
        makeLimitsPage(l, nextLimitsPage_++, p);
        send(nowMs, [&](const Header& h, uint8_t* b, size_t c) { return encodeLimitsPage(h, p, b, c); });
        sentLimitsPage_ = true;
        lastLimitsPageMs_ = nowMs;
    }
    if (logDue) {
        for (uint8_t i = 0; makeLimitsPage(l, i, p); ++i) log_->limits(nowUs, p);
        loggedLimits_ = true;
        loggedLimitsInfo_ = info;
        lastLimitsLogMs_ = nowMs;
    }
}

void PcuRuntime::tick(uint32_t nowMs, uint32_t nowUs, const Snapshot& s) {
    snap_ = s;
    seq_.condition(snap_, nowMs);  // gauge -> absolute, calculated FT-14
    seq_.step(nowMs, snap_, heartbeatOk(nowMs));
    if (seq_.state() != State::Safe) {
        everNotSafe_ = true;
        lastNotSafeMs_ = nowMs;
    }

    Event e;
    while (seq_.popEvent(e)) {
        send(nowMs, [&](const Header& h, uint8_t* b, size_t c) { return encodeEvent(h, e, b, c); });
        if (log_ != nullptr) log_->event(nowUs, e);
        if (observer_ != nullptr) observer_->onEvent(e, nowMs);
    }

    if (!sentTelemetry_ || nowMs - lastTelemetryMs_ >= cfg_.telemetryPeriodMs) {
        sendTelemetry(nowMs);
        sentTelemetry_ = true;
        lastTelemetryMs_ = nowMs;
    }

    sendLimits(nowMs, nowUs);

    if (log_ == nullptr) return;
    if (logThisTick(nowMs)) {
        Telemetry t;
        fill(t);
        log_->sample(nowUs, nowMs, t);
        loggedOnce_ = true;
        lastLogMs_ = nowMs;
    }
    // The first Link record one period after the first tick, however long
    // setup() took (a time stamp of 0 is not "never": the clock may read
    // anything at the first tick).
    if (!statsStarted_) {
        statsStarted_ = true;
        lastStatsMs_ = nowMs;
    }
    if (nowMs - lastStatsMs_ >= cfg_.linkStatsPeriodMs) {
        LogLink l = stats_;
        l.maxHeartbeatGapMs = gapSinceStats_;
        log_->link(nowUs, l);
        gapSinceStats_ = 0;
        lastStatsMs_ = nowMs;
    }
}

}  // namespace helios

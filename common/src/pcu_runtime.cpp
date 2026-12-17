#include "helios/pcu_runtime.h"

namespace helios {

PcuRuntime::PcuRuntime(Sequencer& seq, PacketSink& sink, LogWriter* log, const PcuRuntimeConfig& cfg)
    : seq_(seq), sink_(sink), log_(log), cfg_(cfg) {
    seq_.setSdLogOk(sdOk_);  // no log until the firmware reports one
}

bool PcuRuntime::heartbeatOk(uint32_t nowMs) const {
    // One heartbeat within the timeout.
    return heardHeartbeat_ && nowMs - lastHeartbeatMs_ <= seq_.config().heartbeatTimeoutMs;
}

template <typename Encode>
void PcuRuntime::send(uint32_t nowMs, Encode encode) {
    if (!hasGround_) return;  // nobody has talked to us yet
    uint8_t buf[kMaxPacket];
    Header h;
    h.seq = txSeq_++;
    h.timeMs = nowMs;
    const size_t n = encode(h, buf, sizeof buf);
    if (n == 0) return;
    if (sink_.send(buf, n, groundIp_)) ++stats_.txPackets;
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

    if (h.type == MsgType::Heartbeat) {
        if (n != 0) { ++stats_.rxBad; return; }
        ++stats_.rxGood;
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
    hasGround_ = true;
    groundIp_ = fromIp;

    // The same datagram twice (same sender, sequence number, command and
    // argument, within kDuplicateWindowMs): the network repeated it. Answer
    // with the first answer, do not run it again. ABORT always runs.
    Ack a;
    a.commandSeq = h.seq;
    a.cmd = c.cmd;
    const bool duplicate = c.cmd != Cmd::Abort && haveLastCmd_ && fromIp == lastCmdIp_ && h.seq == lastCmdSeq_ &&
                           c.cmd == lastCmd_.cmd && c.arg == lastCmd_.arg && nowMs - lastCmdMs_ <= kDuplicateWindowMs;
    if (duplicate) {
        ++duplicates_;
        a.result = lastCmdResult_;
        send(nowMs, [&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });
        return;
    }

    // A command before the first sample (boot) sees an empty snapshot: all
    // inputs off, so anything but ABORT is refused by the interlocks.
    a.result = seq_.command(c, nowMs, snap_);
    haveLastCmd_ = true;
    lastCmdIp_ = fromIp;
    lastCmdSeq_ = h.seq;
    lastCmd_ = c;
    lastCmdResult_ = a.result;
    lastCmdMs_ = nowMs;
    if (observer_ != nullptr) observer_->onCommand(c, a.result, nowMs);
    send(nowMs, [&](const Header& hh, uint8_t* b, size_t cap) { return encodeAck(hh, a, b, cap); });

    if (log_ != nullptr) {
        LogCommand lc;
        lc.seq = h.seq;
        lc.fromIp = fromIp;
        lc.cmd = c;
        lc.result = a.result;
        log_->command(nowUs, lc);
    }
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

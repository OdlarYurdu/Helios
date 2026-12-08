#include "helios/pcu_runtime.h"

namespace helios {

PcuRuntime::PcuRuntime(Sequencer& seq, PacketSink& sink, LogWriter* log, const PcuRuntimeConfig& cfg)
    : seq_(seq), sink_(sink), log_(log), cfg_(cfg) {}

bool PcuRuntime::heartbeatOk(uint32_t nowMs) const {
    // Same rule as the simulator: one heartbeat within the timeout.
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

    // A command before the first sample (boot) sees an empty snapshot: all
    // inputs off, so anything but ABORT is refused by the interlocks.
    Ack a;
    a.commandSeq = h.seq;
    a.cmd = c.cmd;
    if (observer_ == nullptr || !observer_->interceptCommand(c, a.result)) {
        a.result = seq_.command(c, nowMs, snap_);
    }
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
    if (cfg_.simMode) f |= flag::SimMode;
    if (sdOk_) f |= flag::SdOk;
    t.flags = f;
    seq_.fillTelemetry(t);
    t.inputs = snap_.inputs;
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

void PcuRuntime::tick(uint32_t nowMs, uint32_t nowUs, const Snapshot& s) {
    snap_ = s;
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

    if (log_ == nullptr) return;
    if (logThisTick(nowMs)) {
        Telemetry t;
        fill(t);
        log_->sample(nowUs, nowMs, t);
        loggedOnce_ = true;
        lastLogMs_ = nowMs;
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

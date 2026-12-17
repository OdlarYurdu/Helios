#include "lpi2c_master.h"

namespace helios {
namespace fw {

bool Lpi2cMaster::write(uint8_t addr, const uint8_t* data, size_t n) {
    return transfer(addr, data, n, nullptr, 0);
}

bool Lpi2cMaster::writeRead(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t n) {
    return transfer(addr, tx, ntx, rx, n);
}

bool Lpi2cMaster::transfer(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t nrx) {
    if (ntx > kMaxTx || nrx > kMaxRx || (ntx > 0 && tx == nullptr) || (nrx > 0 && rx == nullptr)) return false;
    const uint32_t t0 = port_.micros();
    const Result r = run(addr, tx, ntx, rx, nrx, t0);
    if (r == Result::Nack) ++nacks_;
    if (r == Result::Fail) {
        ++failures_;
        port_.recover();
    }
    const uint32_t took = port_.micros() - t0;
    if (took > worstUs_) worstUs_ = took;
    return r == Result::Ok;
}

Lpi2cMaster::Result Lpi2cMaster::run(uint8_t addr, const uint8_t* tx, size_t ntx, uint8_t* rx, size_t nrx,
                                     uint32_t t0) {
    using namespace lpi2c;
    // A free bus, or one this master still holds (the STOP queued after a
    // NACK goes out first).
    for (;;) {
        const uint32_t s = port_.status();
        if (!(s & kMsrBbf) || (s & kMsrMbf)) break;
        if (port_.micros() - t0 > budget_.idleUs) return Result::Fail;
    }
    port_.clearStatus(kMsrAllFlags);

    uint32_t cmd[kMaxTx + 4];
    size_t nc = 0;
    const uint32_t a = static_cast<uint32_t>(addr & 0x7Fu) << 1;
    if (ntx > 0 || nrx == 0) {
        cmd[nc++] = kCmdStart | a;
        for (size_t i = 0; i < ntx; ++i) cmd[nc++] = kCmdTransmit | tx[i];
    }
    if (nrx > 0) {
        cmd[nc++] = kCmdStart | a | 1u;  // repeated START, read
        cmd[nc++] = kCmdReceive | static_cast<uint32_t>(nrx - 1);
    }
    cmd[nc++] = kCmdStop;

    size_t sent = 0;
    size_t got = 0;
    for (;;) {
        while (sent < nc && port_.txCount() < kTxFifo) port_.push(cmd[sent++]);
        while (got < nrx && port_.rxCount() > 0) rx[got++] = port_.pop();
        const uint32_t s = port_.status();
        if (s & (kMsrAlf | kMsrFef)) {
            port_.flushFifos();
            return Result::Fail;
        }
        if (s & kMsrNdf) {
            port_.flushFifos();
            port_.push(kCmdStop);
            return Result::Nack;
        }
        if ((s & kMsrPltf) || port_.micros() - t0 > budget_.transferUs) {
            port_.flushFifos();
            port_.push(kCmdStop);
            return Result::Fail;
        }
        if (sent == nc && got == nrx && port_.txCount() == 0 && (s & kMsrSdf)) {
            if (port_.rxCount() > 0) port_.flushFifos();  // more bytes than asked for: drop them
            return Result::Ok;
        }
    }
}

}  // namespace fw
}  // namespace helios

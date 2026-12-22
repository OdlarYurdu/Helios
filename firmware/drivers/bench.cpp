#include "bench.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "helios/channels.h"
#include "helios/io.h"

namespace helios::fw {
namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool same(const char* a, const char* b) {
    if (a == nullptr || b == nullptr) return false;
    while (*a && *b) {
        if (lower(*a) != lower(*b)) return false;
        ++a;
        ++b;
    }
    return *a == *b;
}

uint8_t findChannel(const char* tag) {
    for (uint8_t i = 0; i < kChannelCount; ++i)
        if (same(kChannels[i].tag, tag)) return i;
    return kNoChannel;
}

uint8_t findOutput(const char* tag) {
    for (uint8_t i = 0; i < out::COUNT; ++i)
        if (same(kOutputs[i].tag, tag)) return i;
    return 0xFF;
}

bool parseFloat(const char* s, float& v) {
    if (s == nullptr) return false;
    char* end = nullptr;
    v = std::strtof(s, &end);
    return end != s && *end == '\0' && std::isfinite(v);
}

// "1" or "2" -> 0 or 1, else -1.
int which(const char* s) {
    if (same(s, "1")) return 0;
    if (same(s, "2")) return 1;
    return -1;
}

const char* onOff(bool on) { return on ? "ON " : "off"; }

}  // namespace

bool LineReader::feed(char c, const char*& line) {
    const bool cr = c == '\r';
    if (c == '\n' && lastWasCr_) {  // the LF of a CR LF pair
        lastWasCr_ = false;
        return false;
    }
    lastWasCr_ = cr;
    if (cr || c == '\n') {
        buf_[len_] = '\0';
        len_ = 0;
        line = buf_;
        return true;
    }
    if (c == '\b' || c == 0x7F) {
        if (len_ > 0) --len_;
        return false;
    }
    if (len_ < sizeof buf_ - 1 && c >= ' ') buf_[len_++] = c;
    return false;
}

BenchShell::BenchShell(TextSink& out, const BenchConfig& cfg) : out_(out), cfg_(cfg) {}

bool BenchShell::outputAllowed(uint8_t output) {
    return output < out::COUNT && output != out::E1_IGNITER && output != out::K1_CONTACTOR &&
           output != out::K2_CONTACTOR;
}

void BenchShell::printf(const char* fmt, ...) {
    char buf[192];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    out_.write(buf);
}

void BenchShell::banner() {
    printf("\r\nHELIOS 1 PCU - BENCH FIRMWARE (no sequencer, no link: cannot ARM or FIRE)\r\n");
    printf("Igniter and main contactors are locked off. Type 'help'. Empty line = stop all.\r\n> ");
}

void BenchShell::help() {
    printf("status              chips, SD card, limits file, Ethernet, VESCs, watchdog\r\n");
    printf("read [TAG]          all channels, or one (e.g. read PT-28)\r\n");
    printf("watch TAG           print one channel 5x a second (any line stops it)\r\n");
    printf("inputs              the 11 discrete inputs (valve switches, K aux, E-stop, keys, WDT OK)\r\n");
    printf("can                 VESC 1 and 2 status\r\n");
    printf("out TAG on|off      one output, e.g. out V10 on (off again after %lu s)\r\n",
           static_cast<unsigned long>(cfg_.outputOnMaxMs / 1000));
    printf("                    not allowed: E1 (igniter), K1, K2 (contactors)\r\n");
    printf("pump 1|2 KRPM       spin PU1 (LOX) / PU2 (fuel), max %.1f krpm for %lu s; 0 = stop\r\n",
           static_cast<double>(cfg_.pumpMaxKrpm), static_cast<unsigned long>(cfg_.pumpMaxMs / 1000));
    printf("servo 1|2 DEG       move a TVC servo, max +-%.0f deg, released after %lu s\r\n",
           static_cast<double>(cfg_.servoMaxDeg), static_cast<unsigned long>(cfg_.servoMaxMs / 1000));
    printf("wdt                 watchdog latch U9 (WDT OK) and kick counters\r\n");
    printf("wdt trip            stop kicking U3 until the latch trips (test: 'out V10 on' first,\r\n");
    printf("                    scope on DO_EN_HW); then press S2 WDT RESET\r\n");
    printf("stop                everything off (an empty line does the same)\r\n");
}

void BenchShell::stopAll(const char* why) {
    const bool any = outputs_ != 0 || pumpKrpm_[0] != 0 || pumpKrpm_[1] != 0 || servoOn_[0] || servoOn_[1];
    outputs_ = 0;
    pumpKrpm_[0] = pumpKrpm_[1] = 0;
    servoOn_[0] = servoOn_[1] = false;
    watch_ = kNone;
    if (tripping_) printf("wdt trip cancelled, kicking again\r\n");
    tripping_ = false;
    if (any) printf("ALL OFF (%s)\r\n", why);
}

void BenchShell::wdt(const char* arg, uint32_t nowMs, const Snapshot& snap, const BenchStatus& st) {
    const bool inputsLost = (st.actuatorHealth & act::InputsLost) != 0;
    const bool latchOk = !inputsLost && (snap.inputs & bit(in::WDT_OK)) != 0;
    if (arg == nullptr) {
        printf("Watchdog latch U9: %s\r\n", inputsLost ? "UNKNOWN (A21 not answering)"
                                          : latchOk  ? "OK (WDT OK on)"
                                                     : "TRIPPED - press S2 WDT RESET");
        printf("Watchdog kick: %lu edges, %lu late ticks\r\n", static_cast<unsigned long>(st.watchdogEdges),
               static_cast<unsigned long>(st.watchdogLate));
        return;
    }
    if (!same(arg, "trip")) {
        printf("usage: wdt | wdt trip\r\n");
        return;
    }
    if (inputsLost) {
        printf("A21 not answering: WDT OK cannot be read. Not started.\r\n");
    } else if (st.actuatorHealth & act::OutputsLost) {
        printf("A20 not answering: DO_EN is low, so U3 is not watching. Not started.\r\n");
    } else if (!latchOk) {
        printf("Latch already tripped: press S2 WDT RESET first.\r\n");
    } else {
        tripping_ = true;
        tripAt_ = nowMs;
        watch_ = kNone;
        printf("Kick stopped. U3 must trip in 57-69 ms: every output off, WDT OK off.\r\n");
    }
}

void BenchShell::line(const char* text, uint32_t nowMs, const Snapshot& snap, const BenchStatus& st) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s", text ? text : "");
    char* tok[4] = {};
    int n = 0;
    for (char* p = std::strtok(buf, " \t\r\n"); p && n < 4; p = std::strtok(nullptr, " \t\r\n")) tok[n++] = p;

    const bool wasWatching = watch_ != kNone;
    watch_ = kNone;  // any line stops 'watch'

    if (n == 0) {
        stopAll("empty line");
    } else if (same(tok[0], "help") || same(tok[0], "?")) {
        help();
    } else if (same(tok[0], "stop")) {
        stopAll("stop");
    } else if (same(tok[0], "status")) {
        status(st);
    } else if (same(tok[0], "read")) {
        if (n == 1) {
            readAll(snap);
        } else {
            const uint8_t c = findChannel(tok[1]);
            if (c == kNoChannel) printf("no channel '%s' (see 'read')\r\n", tok[1]);
            else readOne(c, snap);
        }
    } else if (same(tok[0], "watch")) {
        const uint8_t c = n > 1 ? findChannel(tok[1]) : kNoChannel;
        if (c == kNoChannel) {
            if (!wasWatching) printf("usage: watch TAG (e.g. watch PT-04)\r\n");
        } else {
            watch_ = c;
            lastWatchMs_ = nowMs - cfg_.watchPeriodMs;  // print at the next tick
        }
    } else if (same(tok[0], "inputs")) {
        inputs(snap);
    } else if (same(tok[0], "can")) {
        can(st);
    } else if (same(tok[0], "out")) {
        out(n > 1 ? tok[1] : nullptr, n > 2 ? tok[2] : nullptr, nowMs, snap);
    } else if (same(tok[0], "pump")) {
        pump(n > 1 ? tok[1] : nullptr, n > 2 ? tok[2] : nullptr, nowMs);
    } else if (same(tok[0], "wdt")) {
        wdt(n > 1 ? tok[1] : nullptr, nowMs, snap, st);
    } else if (same(tok[0], "servo")) {
        servo(n > 1 ? tok[1] : nullptr, n > 2 ? tok[2] : nullptr, nowMs);
    } else {
        printf("unknown command '%s' (type 'help')\r\n", tok[0]);
    }
    printf("> ");
}

// ---------------------------------------------------------------- show ----

void BenchShell::status(const BenchStatus& st) {
    for (int i = 0; i < BenchStatus::kAdcs; ++i) {
        printf("AFE-S%d (ADS131M08)  %s  frames %lu  bad %lu\r\n", i + 1, st.adcReady[i] ? "OK     " : "NO ANSWER",
               static_cast<unsigned long>(st.adcSamples[i]), static_cast<unsigned long>(st.adcBadFrames[i]));
    }
    printf("AD7606 (D.0-D.7): %lu conversions\r\n", static_cast<unsigned long>(st.dynSamples));
    static const char* const kIepe[2] = {"PT-28D (D.6)", "VT-33 (D.7)"};
    for (int i = 0; i < 2; ++i) {
        const float v = st.iepeBiasV[i];
        if (v < 0.0f) {
            printf("IEPE bias %s: no reading\r\n", kIepe[i]);
            continue;
        }
        const char* verdict = st.iepeShortBelowV > 0.0f && v < st.iepeShortBelowV ? "SHORT"
                              : st.iepeOpenAboveV > 0.0f && v > st.iepeOpenAboveV ? "OPEN"
                                                                                   : "OK";
        printf("IEPE bias %s: %.2f V  %s (short < %.1f V, open > %.1f V)\r\n", kIepe[i], static_cast<double>(v),
               verdict, static_cast<double>(st.iepeShortBelowV), static_cast<double>(st.iepeOpenAboveV));
    }
    if (st.refVolts > 0.0f) {
        printf("+5V_REF (S3 CH6): %.3f V\r\n", static_cast<double>(st.refVolts));
    } else {
        printf("+5V_REF (S3 CH6): NOT VALID - ratiometric channels unhealthy\r\n");
    }
    printf("RTD (MAX31865) R.0-R.6:");
    for (int i = 0; i < BenchStatus::kRtds; ++i) printf(" %s", st.rtdReady[i] ? "OK" : "--");
    printf("\r\nTC  (MAX31856) T.0-T.7:");
    for (int i = 0; i < BenchStatus::kTcs; ++i) printf(" %s", st.tcReady[i] ? "OK" : "--");
    printf("\r\nLC  (ADS1220)  L.0-L.2:");
    for (int i = 0; i < BenchStatus::kLcs; ++i) printf(" %s", st.lcReady[i] ? "OK" : "--");
    printf("\r\nSD card: %s, log %s\r\n", st.sdMounted ? "found" : "NOT FOUND", st.sdLogOk ? "writing" : "off");
    if (st.limits.ok()) {
        printf("Limits file: %s version %u, CRC %08lX - OK\r\n", kLimitsFileName, st.limits.version,
               static_cast<unsigned long>(st.limits.crc));
    } else if (st.limitsParse.line != 0 || st.limitsParse.key[0] != '\0') {
        printf("Limits file: %s line %u (%s) - the PCU firmware would REFUSE ARM\r\n", limitsErrorText(st.limits.error),
               st.limitsParse.line, st.limitsParse.key);
    } else {
        printf("Limits file: %s - the PCU firmware would REFUSE ARM\r\n", limitsErrorText(st.limits.error));
    }
    printf("Ethernet: cable %s (PCU 10.10.0.10)\r\n", st.ethLinkUp ? "up" : "DOWN");
    for (int i = 0; i < 2; ++i) {
        const VescStatus& v = st.vesc[i];
        printf("VESC %d: %s%s\r\n", i + 1, v.online ? "online" : (v.everHeard ? "LOST" : "not heard"),
               v.fault ? " FAULT" : "");
    }
    if (st.actuatorHealth == 0) {
        printf("Actuators: OK\r\n");
    } else {
        printf("Actuators:");
        for (int b = 0; b < act::kBits; ++b) {
            const uint16_t m = static_cast<uint16_t>(1u << b);
            if (st.actuatorHealth & m) printf(" [%s]", actuatorBitText(m));
        }
        printf("\r\n");
    }
    printf("Watchdog kick: %lu edges, %lu late ticks\r\n", static_cast<unsigned long>(st.watchdogEdges),
           static_cast<unsigned long>(st.watchdogLate));
}

void BenchShell::readOne(uint8_t c, const Snapshot& snap) {
    const ChannelInfo& info = kChannels[c];
    const auto s = static_cast<ChannelStatus>(snap.status[c]);
    printf("%-8s %10.3f %-7s %-9s %s\r\n", info.tag, static_cast<double>(snap.value[c]), unitText(info.unit),
           s == ChannelStatus::Ok ? "ok" : statusText(s), info.name);
}

void BenchShell::readAll(const Snapshot& snap) {
    for (uint8_t c = 0; c < kChannelCount; ++c) readOne(c, snap);
}

void BenchShell::inputs(const Snapshot& snap) {
    for (uint8_t i = 0; i < in::COUNT; ++i) {
        printf("%-7s %s  %s\r\n", kInputs[i].tag, onOff((snap.inputs & bit(i)) != 0), kInputs[i].name);
    }
}

void BenchShell::can(const BenchStatus& st) {
    for (int i = 0; i < 2; ++i) {
        const VescStatus& v = st.vesc[i];
        printf("VESC %d (%s pump): %s  %.2f krpm  motor %.1f A  in %.1f A  %.1f V  FET %.0f C  motor %.0f C",
               i + 1, i ? "fuel" : "LOX", v.online ? "online" : "OFFLINE", static_cast<double>(v.krpm),
               static_cast<double>(v.motorCurrentA), static_cast<double>(v.inputCurrentA),
               static_cast<double>(v.inputVoltageV), static_cast<double>(v.tempFetC), static_cast<double>(v.tempMotorC));
        if (v.fault) printf("  FAULT %s", vesc::faultText(v.fault));
        printf("  frames %lu\r\n", static_cast<unsigned long>(v.framesRx));
    }
}

// ----------------------------------------------------------------- act ----

void BenchShell::out(const char* tag, const char* onOffArg, uint32_t nowMs, const Snapshot& snap) {
    const uint8_t o = findOutput(tag);
    const bool on = same(onOffArg, "on");
    if (o == 0xFF || (!on && !same(onOffArg, "off"))) {
        printf("usage: out TAG on|off   TAG: V10 V15 V8 V13 V11 V1 V4 V6 KP1 KP2 HL1 HA1 OUT15\r\n");
        return;
    }
    if (!outputAllowed(o)) {
        printf("REFUSED: %s (%s) is locked off in the bench firmware\r\n", kOutputs[o].tag, kOutputs[o].name);
        return;
    }
    // KPn feeds VESC n through the pre-charge resistor: a running pump would
    // pull its motor current through that resistor.
    const int kpPump = o == out::KP1_PRECHARGE ? 0 : (o == out::KP2_PRECHARGE ? 1 : -1);
    if (on && kpPump >= 0 && pumpKrpm_[kpPump] != 0) {
        printf("REFUSED: pump %d is running; 'pump %d 0' first (its current would go through the pre-charge resistor)\r\n",
               kpPump + 1, kpPump + 1);
        return;
    }
    if (on) {
        outputs_ = static_cast<uint16_t>(outputs_ | bit(o));
        outputOnAt_[o] = nowMs;
        printf("%s %s ON, off again in %lu s\r\n", kOutputs[o].tag, kOutputs[o].name,
               static_cast<unsigned long>(cfg_.outputOnMaxMs / 1000));
        if (!(poweredOutputs(bit(o), snap.inputs) & bit(o))) {
            const uint8_t sw = supplyInput(kOutputs[o].group);
            printf("  note: no power at the output: %s%s\r\n",
                   (snap.inputs & bit(in::SAFE_CHAIN)) ? "" : "E-stop chain open ",
                   sw != 0xFF && !(snap.inputs & bit(sw)) ? kInputs[sw].name : "");
        }
    } else {
        outputs_ = static_cast<uint16_t>(outputs_ & ~bit(o));
        printf("%s off\r\n", kOutputs[o].tag);
    }
}

void BenchShell::pump(const char* w, const char* krpmArg, uint32_t nowMs) {
    const int p = which(w);
    float k = 0;
    if (p < 0 || !parseFloat(krpmArg, k)) {
        printf("usage: pump 1|2 KRPM   (1 = LOX PU1, 2 = fuel PU2), 0 = stop\r\n");
        return;
    }
    if (k < 0 || k > cfg_.pumpMaxKrpm) {
        printf("REFUSED: bench limit is 0 .. %.1f krpm (a dry pump must not spin fast)\r\n",
               static_cast<double>(cfg_.pumpMaxKrpm));
        return;
    }
    const uint8_t kp = p == 0 ? out::KP1_PRECHARGE : out::KP2_PRECHARGE;
    if (k != 0 && (outputs_ & bit(kp))) {
        printf("REFUSED: %s is on; 'out %s off' first (the motor current would go through the pre-charge resistor)\r\n",
               kOutputs[kp].tag, kOutputs[kp].tag);
        return;
    }
    pumpKrpm_[p] = k;
    pumpAt_[p] = nowMs;
    if (k == 0) {
        printf("pump %d stop\r\n", p + 1);
    } else {
        printf("pump %d -> %.2f krpm for %lu s. VESC %d needs its own bench supply (K%d stays off).\r\n", p + 1,
               static_cast<double>(k), static_cast<unsigned long>(cfg_.pumpMaxMs / 1000), p + 1, p + 1);
    }
}

void BenchShell::servo(const char* w, const char* degArg, uint32_t nowMs) {
    const int s = which(w);
    if (s >= 0 && same(degArg, "off")) {
        servoOn_[s] = false;
        printf("servo %d released\r\n", s + 1);
        return;
    }
    float d = 0;
    if (s < 0 || !parseFloat(degArg, d)) {
        printf("usage: servo 1|2 DEG   or   servo 1|2 off\r\n");
        return;
    }
    if (std::fabs(d) > cfg_.servoMaxDeg) {
        printf("REFUSED: bench limit is +-%.0f deg\r\n", static_cast<double>(cfg_.servoMaxDeg));
        return;
    }
    servoOn_[s] = true;
    servoDeg_[s] = d;
    servoAt_[s] = nowMs;
    printf("servo %d -> %.1f deg (feedback ZT-40-%d: 'watch ZT-40-%d'), released after %lu s\r\n", s + 1,
           static_cast<double>(d), s + 1, s + 1, static_cast<unsigned long>(cfg_.servoMaxMs / 1000));
}

// ---------------------------------------------------------------- time ----

void BenchShell::tick(uint32_t nowMs, const Snapshot& snap, uint16_t actuatorHealth) {
    if (tripping_) {
        const uint32_t dt = nowMs - tripAt_;
        if (actuatorHealth & act::InputsLost) {
            // Every input reads off now, WDT OK too: that is not a trip.
            tripping_ = false;
            stopAll("watchdog test stopped");
            printf("NO RESULT: A21 stopped answering, WDT OK cannot be read. Kicking again.\r\n"
                   "Check A21 ('status'), then repeat 'wdt trip'.\r\n> ");
        } else if (!(snap.inputs & bit(in::WDT_OK))) {
            tripping_ = false;
            stopAll("watchdog trip");
            printf("WATCHDOG TRIPPED: WDT OK off %lu ms after the last kick (A21 read; the scope on\r\n"
                   "DO_EN_HW gives the exact time, 57-69 ms). Kicking again; outputs stay off.\r\n"
                   "Press S2 WDT RESET, then 'wdt' must show OK. Nothing switches on by itself.\r\n> ",
                   static_cast<unsigned long>(dt));
        } else if (dt >= cfg_.wdtTripTimeoutMs) {
            tripping_ = false;
            stopAll("watchdog test failed");
            printf("FAIL: WDT OK still on %lu ms after the last kick. U3, U9 or the WDT OK wire\r\n"
                   "does not work. Kicking again. Do not run the PCU firmware until it is fixed.\r\n> ",
                   static_cast<unsigned long>(dt));
        }
    }
    for (uint8_t o = 0; o < out::COUNT; ++o) {
        if ((outputs_ & bit(o)) && nowMs - outputOnAt_[o] >= cfg_.outputOnMaxMs) {
            outputs_ = static_cast<uint16_t>(outputs_ & ~bit(o));
            printf("%s off (%lu s limit)\r\n", kOutputs[o].tag, static_cast<unsigned long>(cfg_.outputOnMaxMs / 1000));
        }
    }
    for (int p = 0; p < 2; ++p) {
        if (pumpKrpm_[p] != 0 && nowMs - pumpAt_[p] >= cfg_.pumpMaxMs) {
            pumpKrpm_[p] = 0;
            printf("pump %d stop (%lu s limit)\r\n", p + 1, static_cast<unsigned long>(cfg_.pumpMaxMs / 1000));
        }
        if (servoOn_[p] && nowMs - servoAt_[p] >= cfg_.servoMaxMs) {
            servoOn_[p] = false;
            printf("servo %d released (%lu s limit)\r\n", p + 1, static_cast<unsigned long>(cfg_.servoMaxMs / 1000));
        }
    }
    if (watch_ != kNone && nowMs - lastWatchMs_ >= cfg_.watchPeriodMs) {
        lastWatchMs_ = nowMs;
        printf("%8.3f s  ", static_cast<double>(nowMs) / 1000.0);
        readOne(watch_, snap);
    }
}

ActuatorCommand BenchShell::command() const {
    ActuatorCommand c;
    const bool moving = pumpKrpm_[0] != 0 || pumpKrpm_[1] != 0 || servoOn_[0] || servoOn_[1];
    // Not SAFE only while a pump or servo test runs: the actuator driver
    // keeps the VESCs at 0 and the servos limp in SAFE.
    c.state = moving ? State::Armed : State::Safe;
    c.outputs = outputs_;
    for (int i = 0; i < 2; ++i) {
        c.pumpKrpm[i] = pumpKrpm_[i];
        c.tvcDeg[i] = servoOn_[i] ? servoDeg_[i] : 0.0f;
    }
    return c;
}

}  // namespace helios::fw

// Host tests for the external watchdog kick (safety layer L4).

#include <cstdint>
#include <cstring>

#include "fw_test.h"
#include "loop_timing.h"
#include "reset_cause.h"
#include "sd_policy.h"
#include "time_shift.h"
#include "watchdog.h"

using namespace helios::fw;

namespace {

// The kick line plus a model of U3 (TPS3431, CWD = 100 pF) and the U9 latch:
// outputs stay enabled while the line falls within the timeout, 57 ms at the
// shortest (68.7 ms at the longest). WDI counts falling edges only. Once tripped, the latch holds them off,
// whatever the line does next, until S2 or power-off. SET1 = DO_EN: while
// DO_EN is low U3 does not run.
struct FakeU3 : DigitalOut {
    bool level = true;  // unknown before begin(): start high to see begin() pull it low
    uint32_t edges = 0;
    uint32_t lastEdgeMs = 0;
    bool tripped = false;
    bool set1 = true;  // DO_EN
    uint32_t nowMs = 0;
    static constexpr uint32_t kTimeoutMinMs = 57;

    void write(bool high) override {
        if (high != level) {
            ++edges;
            if (!high) lastEdgeMs = nowMs;
        }
        level = high;
    }
    void advanceTo(uint32_t t) {
        nowMs = t;
        if (!set1) lastEdgeMs = t;  // watchdog off: the timeout starts again at SET1 high
        if (t - lastEdgeMs > kTimeoutMinMs) tripped = true;
    }
};

// Runs the 1 ms loop from t0 to t1 (exclusive), kicking every tick.
void runLoop(FakeU3& u3, WatchdogKicker& wd, uint32_t t0, uint32_t t1) {
    for (uint32_t t = t0; t != t1; ++t) {
        u3.advanceTo(t);
        wd.tick(t);
    }
}

}  // namespace

// The SD logger waits for the card only where a watchdog trip changes
// nothing. ARMED and READY used to be allowed: a slow sync there would have
// dropped the contactors and valves without an ordered abort.
TEST(sd_logger_waits_only_with_every_output_off) {
    using namespace helios;
    for (int i = 0; i < static_cast<int>(State::COUNT); ++i) {
        const State s = static_cast<State>(i);
        const bool idle = s == State::Safe || s == State::Safing;
        CHECK(sdMayWait(s, 0) == idle);
        CHECK(sdMayWait(s, bit(out::HL1_BEACON)) == idle);
        for (uint8_t o = 0; o < out::COUNT; ++o) {
            if (o != out::HL1_BEACON) CHECK(!sdMayWait(s, static_cast<uint16_t>(bit(o) | bit(out::HL1_BEACON))));
        }
    }
}

TEST(sd_card_busy_without_end_has_failed) {
    SdBusyWatch w(1000);
    uint32_t t = 0xFFFFFF00u;  // across the ms wrap
    for (int i = 0; i < 5000; ++i) CHECK(!w.update(false, true, t++));  // nothing to write
    for (int k = 0; k < 5; ++k) {                                       // long pauses, but it goes on
        for (int i = 0; i < 1000; ++i) CHECK(!w.update(true, true, t++));
        CHECK(!w.update(true, false, t++));
    }
    int n = 0;
    while (!w.update(true, true, t++) && n < 5000) ++n;
    CHECK(n == 1000);
}

TEST(begin_drives_line_low_and_no_edges_before) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.tick(5);  // before begin(): nothing
    CHECK(u3.edges == 0 && wd.edges() == 0 && !wd.started());
    wd.begin(10);
    CHECK(!u3.level && wd.started());
}

TEST(one_khz_loop_keeps_u3_enabled) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    runLoop(u3, wd, 1, 60001);  // one minute
    CHECK(!u3.tripped);
    CHECK(wd.edges() == 60000);
    CHECK(wd.lateTicks() == 0 && wd.worstGapMs() == 1);
}

TEST(two_ticks_in_one_millisecond_give_one_edge) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    wd.tick(1);
    wd.tick(1);
    wd.tick(1);
    CHECK(wd.edges() == 1);
    wd.tick(2);
    CHECK(wd.edges() == 2);
}

TEST(late_loop_is_counted_but_does_not_trip) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    runLoop(u3, wd, 1, 100);
    // An SD sync or a slow sensor read holds loop() for 6 ms.
    u3.advanceTo(105);
    wd.tick(105);
    runLoop(u3, wd, 106, 200);
    CHECK(!u3.tripped);
    CHECK(wd.lateTicks() == 1 && wd.worstGapMs() == 6);
}

TEST(hung_loop_trips_u3) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    runLoop(u3, wd, 1, 500);
    // loop() hangs: no more ticks. U3 trips 57-69 ms later.
    for (uint32_t t = 500; t < 556; ++t) u3.advanceTo(t);
    CHECK(!u3.tripped);
    for (uint32_t t = 556; t < 570; ++t) u3.advanceTo(t);
    CHECK(u3.tripped);
    // The loop comes back: the latch keeps the outputs off.
    runLoop(u3, wd, 570, 1000);
    CHECK(u3.tripped);
}

TEST(slow_boot_with_do_en_low_does_not_trip) {
    FakeU3 u3;
    u3.set1 = false;  // DO_EN low through setup()
    for (uint32_t t = 0; t < 3000; ++t) u3.advanceTo(t);  // 3 s of SD and Ethernet set-up
    WatchdogKicker wd(u3);
    wd.begin(3000);
    u3.set1 = true;  // loop(): A20 set up, DO_EN high
    runLoop(u3, wd, 3001, 5000);
    CHECK(!u3.tripped);
}

TEST(forty_ms_stall_does_not_trip) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    runLoop(u3, wd, 1, 100);
    for (uint32_t t = 100; t < 140; ++t) u3.advanceTo(t);  // a 40 ms hold-up
    runLoop(u3, wd, 140, 300);
    CHECK(!u3.tripped);
    CHECK(wd.worstGapMs() == 41);
}

TEST(stop_ends_kicking_for_good) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    runLoop(u3, wd, 1, 100);
    const uint32_t before = wd.edges();
    wd.stop();
    runLoop(u3, wd, 100, 200);  // the loop keeps running, but no more edges
    CHECK(wd.stopped() && wd.edges() == before);
    CHECK(u3.tripped);
}

TEST(pause_trips_u3_and_resume_is_not_late) {
    // Bench 'wdt trip': the loop runs on, the kicks are held until the latch
    // trips, then kicking resumes without counting the test gap as late.
    FakeU3 u3;
    WatchdogKicker wd(u3);
    wd.begin(0);
    runLoop(u3, wd, 1, 100);
    wd.pause(true);
    const uint32_t before = wd.edges();
    runLoop(u3, wd, 100, 170);
    CHECK(wd.paused() && wd.edges() == before);
    CHECK(u3.tripped);
    wd.pause(false);
    runLoop(u3, wd, 170, 200);
    CHECK(!wd.paused() && wd.edges() > before);
    CHECK(wd.lateTicks() == 0 && wd.worstGapMs() == 1);
}

TEST(millis_wrap_is_not_a_gap) {
    FakeU3 u3;
    WatchdogKicker wd(u3);
    u3.nowMs = 0xFFFFFF00u;
    u3.lastEdgeMs = u3.nowMs;
    wd.begin(0xFFFFFF00u);
    runLoop(u3, wd, 0xFFFFFF01u, 0x00000100u);  // 49.7 days after boot, millis() wraps
    CHECK(!u3.tripped);
    CHECK(wd.lateTicks() == 0 && wd.worstGapMs() == 1);
}

// U3 counts falling edges only: whichever edge came last before a stall, 55 ms
// must not trip it; from 57 ms on it may.
TEST(watchdog_margin_counts_from_the_last_falling_edge) {
    for (const uint32_t warm : {100u, 101u}) {  // last edge falling, last edge rising
        for (const uint32_t stall : {55u, 58u}) {
            FakeU3 u3;
            WatchdogKicker wd(u3);
            wd.begin(0);
            runLoop(u3, wd, 1, warm);
            runLoop(u3, wd, warm - 1 + stall, warm - 1 + stall + 100);
            CHECK(u3.tripped == (stall == 58u));
        }
    }
}

// The loop timing line for the SD log (main.cpp): the worst tick and SD
// service time of each 10 s, then cleared; the first call only starts the period.
TEST(loop_timing_reports_the_worst_times_once_per_period) {
    LoopTiming lt;
    char buf[128] = {};
    CHECK(!lt.report(1000, 0, 0, buf, sizeof buf));  // starts the period
    lt.tick(300);
    lt.tick(850);
    lt.tick(400);
    lt.sd(12000);
    lt.sd(90);
    // Whole passes: 900 us, then 12500 us across the micros() wrap.
    lt.pass(0xFFFFFF00u);
    lt.pass(0xFFFFFF00u + 900u);
    lt.pass(0xFFFFFF00u + 13400u);
    CHECK(lt.tickWorstUs() == 850 && lt.sdWorstUs() == 12000 && lt.loopWorstUs() == 12500);
    CHECK(!lt.report(10999, 0, 0, buf, sizeof buf));
    CHECK(lt.report(11000, 2, 4, buf, sizeof buf));
    CHECK(std::strcmp(buf, "timing: tick max 850 us, loop max 12500 us, sd max 12000 us; since boot 2 late ticks, worst gap 4 ms") == 0);
    CHECK(lt.tickWorstUs() == 0 && lt.sdWorstUs() == 0 && lt.loopWorstUs() == 0);
    CHECK(!lt.report(20999, 2, 4, buf, sizeof buf));
    CHECK(lt.report(21000, 2, 4, buf, sizeof buf));
    CHECK(std::strlen(buf) < 255);  // fits one SD text record
}

namespace {

// The kick, the loop-timing report and U3 from clock 0 and with millis()
// wrapping in a late tick, in a 40 ms stall and in a hang: the same edges,
// the same report times, the same trip.
timeshift::Trace kickRun(uint32_t startMs) {
    FakeU3 u3;
    u3.nowMs = u3.lastEdgeMs = startMs;  // U3 starts timing at power-on
    WatchdogKicker wd(u3);
    LoopTiming lt;
    char buf[160];
    timeshift::Trace t;
    uint32_t now = startMs;
    wd.begin(now);
    auto at = [&](bool loopRuns) {
        ++now;
        u3.advanceTo(now);
        bool reported = false;
        if (loopRuns) {
            wd.tick(now);
            reported = lt.report(now, wd.lateTicks(), wd.worstGapMs(), buf, sizeof buf);
        }
        t.push_back(timeshift::row("line %d edges %lu late %lu gap %lu trip %d rep %d", u3.level ? 1 : 0,
                                   static_cast<unsigned long>(wd.edges()), static_cast<unsigned long>(wd.lateTicks()),
                                   static_cast<unsigned long>(wd.worstGapMs()), u3.tripped ? 1 : 0, reported ? 1 : 0));
    };
    auto run = [&](int n, bool loopRuns) { for (int i = 0; i < n; ++i) at(loopRuns); };
    run(100, true);
    run(5, false);  // a 6 ms late tick
    run(200, true);
    run(39, false);  // a 40 ms stall
    run(2000, true);
    run(80, false);  // hung: U3 trips
    run(100, true);
    return t;
}

}  // namespace

TEST(watchdog_kick_is_the_same_across_the_ms_wrap) {
    const timeshift::Trace base = kickRun(0);
    CHECK(base.back().find("trip 1") != std::string::npos);
    CHECK(base[2300].find("trip 0") != std::string::npos);
    const uint32_t starts[] = {timeshift::msWrapAfter(103), timeshift::msWrapAfter(320), timeshift::msWrapAfter(1000),
                               timeshift::msWrapAfter(2370)};
    for (uint32_t s : starts) {
        const std::string diff = timeshift::firstDifference(base, kickRun(s), s);
        if (!diff.empty()) std::printf("    start %lu: %s\n", static_cast<unsigned long>(s), diff.c_str());
        CHECK(diff.empty());
    }
}

// The PCU writes why it restarted to the SD log at boot (firmware/src/boot_report.cpp).
TEST(reset_cause_names_power_on_crash_watchdog_and_overheating) {
    char b[128];
    CHECK(std::strcmp(resetCauseText(srsr::PowerOn, 0, b, sizeof b), "reset: power-on") == 0);
    CHECK(std::strcmp(resetCauseText(srsr::Lockup, kTeensyFaultRebootMark, b, sizeof b),
                      "reset: crash (fault, auto reboot)") == 0);
    CHECK(std::strcmp(resetCauseText(srsr::Lockup, 0, b, sizeof b), "reset: CPU lockup or software reset") == 0);
    CHECK(std::strcmp(resetCauseText(srsr::Wdog | srsr::PowerOn, 0, b, sizeof b),
                      "reset: power-on, internal watchdog") == 0);
    CHECK(std::strcmp(resetCauseText(srsr::TempPanic, 0, b, sizeof b),
                      "reset: CHIP OVERHEATED (temperature panic)") == 0);
    CHECK(std::strcmp(resetCauseText(0, 0, b, sizeof b), "reset: unknown (no cause bit)") == 0);
    char small[12];
    resetCauseText(srsr::PowerOn | srsr::Wdog, 0, small, sizeof small);
    CHECK(std::strlen(small) == sizeof small - 1);  // cut, still ends with '\0'
    CHECK(!resetWasAbnormal(srsr::PowerOn));
    CHECK(!resetWasAbnormal(srsr::User));
    CHECK(resetWasAbnormal(srsr::Lockup));
    CHECK(resetWasAbnormal(srsr::Wdog3));
    CHECK(resetWasAbnormal(srsr::TempPanic | srsr::PowerOn));
}

TEST_MAIN()

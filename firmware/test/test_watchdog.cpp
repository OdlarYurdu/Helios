// Host tests for the external watchdog kick (safety layer L4).

#include <cstdint>

#include "fw_test.h"
#include "watchdog.h"

using namespace helios::fw;

namespace {

// The kick line plus a model of U3: outputs stay enabled while the line
// changes at least every 10 ms (ELEC-002 §6.6). Once tripped, only a reset
// brings them back.
struct FakeU3 : DigitalOut {
    bool level = true;  // unknown before begin(): start high to see begin() pull it low
    uint32_t edges = 0;
    uint32_t lastEdgeMs = 0;
    bool tripped = false;
    uint32_t nowMs = 0;

    void write(bool high) override {
        if (high != level) {
            ++edges;
            lastEdgeMs = nowMs;
        }
        level = high;
    }
    void advanceTo(uint32_t t) {
        nowMs = t;
        if (t - lastEdgeMs > 10) tripped = true;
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
    // loop() hangs: no more ticks. U3 must trip within ~10 ms.
    for (uint32_t t = 500; t < 512; ++t) u3.advanceTo(t);
    CHECK(u3.tripped);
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

TEST_MAIN()

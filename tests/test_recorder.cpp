// The console's recorder (gui/Recorder.cpp): which file every packet goes to,
// and that it reaches the disk. Qt Core only, no window.
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QTemporaryDir>
#include <cstdio>
#ifdef Q_OS_LINUX
#include <csignal>
#include <sys/resource.h>
#endif
#include <functional>
#include <vector>

#include "../gui/Recorder.h"

using namespace helios;

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(cond)) {                                                           \
            ++g_failures;                                                        \
            std::printf("    FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                        \
    } while (0)

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}

struct Register {
    Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};

#define TEST(name)                                     \
    void name();                                       \
    const Register reg_##name(#name, name);            \
    void name()

constexpr qint64 kWall0 = 1765530000000;  // a fixed wall clock: file names do not depend on today

// Feeds packets every 20 ms (50 Hz) from `from` to `to` (ms after kWall0) in
// state s; collects what the recorder did to its files.
struct Feed {
    Recorder& rec;
    QStringList opened, saved, errors;
    qint64 wallShift = 0;  // the PC clock set forward (+) or back (-), ms
    void run(qint64 from, qint64 to, State s) {
        Telemetry t;
        t.state = s;
        for (qint64 ms = from; ms < to; ms += 20) {
            const Recorder::Change c =
                rec.write(kWall0 + ms + wallShift, static_cast<double>(ms) / 1000.0, static_cast<quint32>(ms), t);
            if (!c.opened.isEmpty()) opened << QFileInfo(c.opened).fileName();
            if (!c.saved.isEmpty()) saved << QFileInfo(c.saved).fileName();
            if (!c.error.isEmpty()) errors << c.error;
        }
    }
};

QStringList lines(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

}  // namespace

TEST(safe_is_recorded_from_the_first_packet) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    CHECK(!rec.isRecording());
    f.run(0, 2000, State::Safe);
    CHECK(rec.isRecording());
    CHECK(rec.kind() == Recorder::Kind::Safe);
    CHECK(f.opened.size() == 1 && f.opened[0].endsWith(QStringLiteral("_safe.csv")));
    CHECK(rec.rows() == 100);  // 2 s at 50 Hz: every packet
    rec.close();
    const QStringList l = lines(QDir(dir.path()).filePath(f.opened[0]));
    CHECK(l.size() == 101);
    // The same columns as before, so Replay and helios1_analyze.py read it.
    CHECK(l[0].startsWith(QStringLiteral("ground_s,pcu_ms,state,t_ms,outputs,")));
    CHECK(l[1].startsWith(QStringLiteral("0.000,0,SAFE,")));
    CHECK(l[0].count(QLatin1Char(',')) == l[1].count(QLatin1Char(',')));
}

TEST(a_test_gets_its_own_file_kept_10_s_after_safe) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, 3000, State::Safe);
    f.run(3000, 8000, State::Armed);  // leaves SAFE: the safe file ends, a test file starts
    CHECK(f.saved.size() == 1 && f.saved[0].endsWith(QStringLiteral("_safe.csv")));
    CHECK(f.opened.size() == 2 && f.opened[1].endsWith(QStringLiteral("_test.csv")));
    CHECK(rec.kind() == Recorder::Kind::Test);
    f.run(8000, 8000 + Recorder::kAfterSafeMs, State::Safe);  // SAFE again: the test file goes on 10 s
    CHECK(rec.kind() == Recorder::Kind::Test);
    CHECK(f.saved.size() == 1);
    f.run(8000 + Recorder::kAfterSafeMs, 8000 + Recorder::kAfterSafeMs + 40, State::Safe);
    CHECK(f.saved.size() == 2 && f.saved[1] == f.opened[1]);
    CHECK(f.opened.size() == 3 && f.opened[2].endsWith(QStringLiteral("_safe.csv")));
    rec.close();
    // Not one packet lost across the three files.
    int rows = 0;
    for (const QString& n : f.opened) rows += static_cast<int>(lines(QDir(dir.path()).filePath(n)).size()) - 1;
    CHECK(rows == (8000 + static_cast<int>(Recorder::kAfterSafeMs) + 40) / 20);
}

TEST(leaving_safe_again_within_10_s_stays_in_the_same_test_file) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, 1000, State::Armed);
    f.run(1000, 6000, State::Safe);
    f.run(6000, 7000, State::Armed);  // ARM again 5 s later
    f.run(7000, 16000, State::Safe);  // 9 s of SAFE: still the test file
    CHECK(f.opened.size() == 1 && f.saved.isEmpty());
    CHECK(rec.kind() == Recorder::Kind::Test);
}

TEST(a_long_safe_gets_a_new_file_every_hour) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, Recorder::kSafeFileMs + 1000, State::Safe);
    CHECK(f.opened.size() == 2 && f.saved.size() == 1);
    CHECK(f.opened.size() == 2 && f.opened[0] != f.opened[1]);
}

TEST(rows_reach_the_disk_within_a_second) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, 1100, State::Safe);
    // Read back while still open: what a crash right now would leave.
    CHECK(lines(rec.fileName()).size() >= 50);
    f.run(1100, 1500, State::Safe);
    rec.sync();  // MainWindow's 1 s timer, for when no packet comes
    CHECK(lines(rec.fileName()).size() == 76);
#ifdef Q_OS_WIN
    CHECK(QFileInfo(rec.fileName()).size() == rec.bytes() + 76);  // text mode: \r\n
#else
    CHECK(QFileInfo(rec.fileName()).size() == rec.bytes());
#endif
}

TEST(the_event_log_goes_to_a_text_file_at_once) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    rec.event(QStringLiteral("2026-12-12 11:02:03.123"), QStringLiteral("WARNING"), QStringLiteral("LINK DOWN"));
    rec.event(QStringLiteral("2026-12-12 11:02:04.000"), QStringLiteral("INFO"), QStringLiteral("Link up"));
    CHECK(rec.eventsFileName().endsWith(QStringLiteral("_events.txt")));
    const QStringList l = lines(rec.eventsFileName());  // no close, no flush call
    CHECK(l.size() == 2);
    CHECK(l.size() == 2 && l[0] == QStringLiteral("2026-12-12 11:02:03.123  WARNING  LINK DOWN"));
}

// The text copy of the event log failed without a word: a full disk or a
// folder that cannot be written left no file and no message.
TEST(an_event_log_that_cannot_be_written_is_reported_once) {
    QTemporaryDir dir;
    QFile blocker(QDir(dir.path()).filePath(QStringLiteral("not-a-folder")));
    CHECK(blocker.open(QIODevice::WriteOnly));
    blocker.close();
    const QString folder = QDir(blocker.fileName()).filePath(QStringLiteral("rec"));
    Recorder rec(folder);
    const auto say = [&rec](const char* text) {
        return rec.event(QStringLiteral("2026-12-21 11:02:03.123"), QStringLiteral("INFO"), QString::fromUtf8(text)).error;
    };
    CHECK(say("one").contains(QStringLiteral("event log")));
    CHECK(say("two").isEmpty());  // said once
    CHECK(QFile::remove(blocker.fileName()));  // the folder can be made now
    CHECK(say("three").isEmpty());
    CHECK(lines(rec.eventsFileName()).size() == 1);
}

TEST(a_folder_that_cannot_be_written_is_reported) {
    QTemporaryDir dir;
    QFile blocker(QDir(dir.path()).filePath(QStringLiteral("not-a-folder")));
    CHECK(blocker.open(QIODevice::WriteOnly));
    blocker.close();
    Recorder rec(QDir(blocker.fileName()).filePath(QStringLiteral("rec")));
    Feed f{rec, {}, {}, {}};
    f.run(0, 25000, State::Safe);
    CHECK(!rec.isRecording());
    CHECK(!rec.lastError().isEmpty());
    CHECK(f.errors.size() == 1);  // said once, while it is tried again every 10 s
}

TEST(a_clock_set_back_does_not_keep_the_test_file_open) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, 3000, State::Armed);
    f.run(3000, 5000, State::Safe);
    f.wallShift = -3600000;  // internet time sets the PC clock back 1 h
    f.run(5000, 3000 + Recorder::kAfterSafeMs + 40, State::Safe);
    CHECK(rec.kind() == Recorder::Kind::Safe);  // the test file closed 10 s after SAFE, as always
    CHECK(f.saved.size() == 1 && f.saved[0].endsWith(QStringLiteral("_test.csv")));
    f.wallShift = +7200000;  // and forward 2 h: no early new SAFE file
    f.run(13040, 60000, State::Safe);
    CHECK(f.opened.size() == 2);
}

TEST(a_file_is_never_overwritten) {
    QTemporaryDir dir;
    const QString stamp = QDateTime::fromMSecsSinceEpoch(kWall0).toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString older = QDir(dir.path()).filePath(QStringLiteral("helios1_%1_safe.csv").arg(stamp));
    {
        QFile f(older);
        CHECK(f.open(QIODevice::WriteOnly));
        f.write("an older recording\n");
    }
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, 1000, State::Safe);  // the same second as the older file (a clock set back)
    CHECK(f.opened.size() == 1 && f.opened[0] == QStringLiteral("helios1_%1_safe_2.csv").arg(stamp));
    CHECK(lines(older).size() == 1 && lines(older)[0] == QStringLiteral("an older recording"));
}

#ifdef Q_OS_LINUX
// The disk fills up (here: a file size limit, so a write fails like ENOSPC).
TEST(a_full_disk_is_reported_and_recording_starts_again) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    f.run(0, 1000, State::Safe);
    CHECK(rec.isRecording());
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit small = old;
    small.rlim_cur = 32 * 1024;
    setrlimit(RLIMIT_FSIZE, &small);
    f.run(1000, 4000, State::Safe);  // the file passes 32 kB after about 1.7 s
    setrlimit(RLIMIT_FSIZE, &old);
    CHECK(!rec.isRecording());          // no REC while nothing is written
    CHECK(!rec.lastError().isEmpty());
    CHECK(f.errors.size() == 1);
    f.run(4000, 4000 + Recorder::kRetryMs + 1000, State::Safe);  // space again: a new file within 10 s
    CHECK(rec.isRecording());
    CHECK(rec.lastError().isEmpty());
    CHECK(f.opened.size() == 2);
    rec.sync();
    CHECK(lines(rec.fileName()).size() > 1);
}

// The disk is already full when a file is due: a new, empty file can still be
// made, but its header cannot be written. Not "Recording to …", no empty files
// left behind every 10 s, one CANNOT RECORD. (Found by a Gemini review.)
TEST(a_disk_full_before_the_header_opens_no_file) {
    QTemporaryDir dir;
    Recorder rec(dir.path());
    Feed f{rec, {}, {}, {}};
    std::signal(SIGXFSZ, SIG_IGN);
    rlimit old{};
    getrlimit(RLIMIT_FSIZE, &old);
    rlimit tiny = old;
    tiny.rlim_cur = 16;  // shorter than the header
    setrlimit(RLIMIT_FSIZE, &tiny);
    f.run(0, 2 * Recorder::kRetryMs + 1000, State::Safe);  // three tries
    setrlimit(RLIMIT_FSIZE, &old);
    CHECK(!rec.isRecording());
    CHECK(f.opened.isEmpty());
    CHECK(f.errors.size() == 1);
    CHECK(!rec.lastError().isEmpty());
    CHECK(QDir(dir.path()).entryList(QDir::Files).isEmpty());
    f.run(2 * Recorder::kRetryMs + 1000, 3 * Recorder::kRetryMs + 2000, State::Safe);  // space again
    CHECK(rec.isRecording());
    CHECK(f.opened.size() == 1);
    CHECK(QDir(dir.path()).entryList(QDir::Files).size() == 1);
}
#endif

int main() {
    for (const auto& t : registry()) {
        const int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "  ok  " : "  FAIL", t.name);
    }
    std::printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

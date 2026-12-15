// helios1-viewer — looks at a recorded HELIOS 1 test: what happened, what went
// wrong, and every channel on zoomable plots. Reads files only: it never opens
// a network port and cannot send anything to a PCU.
//
//   helios1-viewer [LOG0001.H1L | recording.csv ...]   the window (files optional)
//   helios1-viewer --check LOG0001.H1L                 the summary and problems as text
//   helios1-viewer FILE --screenshot out.png [--tab N] a picture of the window, then quit
//   helios1-viewer FILE --report out.pdf               the PDF report (as Save report), then quit
//   helios1-viewer FILE --json out.json                key numbers and problems as JSON, then quit
//                                                      (CI compares them with tools/analysis)
//   --limits helios1-limits.txt                        the limits to check a CSV against

#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPalette>
#include <QScreen>
#include <QStyleFactory>
#include <QTimer>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "LogData.h"
#include "Report.h"
#include "ViewerWindow.h"
#include "helios/channels.h"

namespace {

void darkTheme(QApplication& app) {
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette p;
    p.setColor(QPalette::Window, QColor(0x1e, 0x23, 0x28));
    p.setColor(QPalette::WindowText, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Base, QColor(0x15, 0x19, 0x1d));
    p.setColor(QPalette::AlternateBase, QColor(0x1b, 0x20, 0x25));
    p.setColor(QPalette::Text, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Button, QColor(0x2b, 0x31, 0x38));
    p.setColor(QPalette::ButtonText, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Highlight, QColor(0x1e, 0x88, 0xe5));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor(0x2b, 0x31, 0x38));
    p.setColor(QPalette::ToolTipText, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::PlaceholderText, QColor(0x8a, 0x94, 0x9e));
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(0x66, 0x70, 0x7a));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x66, 0x70, 0x7a));
    p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x66, 0x70, 0x7a));
    app.setPalette(p);
}

// The limits a CSV is checked against: --limits FILE, else the built-in ones.
bool readLimits(const QString& path, helios::Limits& out, QString* why) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *why = f.errorString();
        return false;
    }
    const QByteArray text = f.read(static_cast<qint64>(helios::kMaxLimitsFileBytes) + 1);
    const helios::LimitsResult r = helios::parseLimits(text.constData(), static_cast<size_t>(text.size()), out);
    if (!r.ok()) {
        *why = QStringLiteral("%1 at line %2 (%3)").arg(QString::fromUtf8(helios::limitsErrorText(r.error))).arg(r.line).arg(QString::fromUtf8(r.key));
        return false;
    }
    return true;
}

// --check: everything the Summary and Problems tabs show, as plain text.
int check(const QString& path, const helios::Limits* limits) {
    viewer::LogData d;
    QString why;
    if (!d.load(path, limits, &why)) {
        std::fprintf(stderr, "cannot read %s: %s\n", qPrintable(path), qPrintable(why));
        return 1;
    }
    std::printf("file      %s (%s)\n", qPrintable(path), qPrintable(d.kindText()));
    if (d.kind == viewer::LogData::Kind::SdLog)
        std::printf("session   %08x, firmware %s, protocol v%d\n", d.sessionId, qPrintable(d.firmware.isEmpty() ? QStringLiteral("?") : d.firmware),
                    d.protocolVersion);
    std::printf("samples   %llu over %.3f s; limits: %s\n", static_cast<unsigned long long>(d.samplesRead), d.duration(),
                qPrintable(d.limitsText));
    std::printf("verdict   %s\n", qPrintable(d.verdict()));
    if (d.t0 >= 0) std::printf("T0        %.3f s\n", d.t0);
    for (const auto& a : d.aborts)
        std::printf("abort     %.3f s in %s: %s\n", a.t, helios::stateName(a.inState), helios::abortReasonText(a.reason));
    std::printf("states   ");
    for (const auto& s : d.spans) std::printf(" %s %.2f-%.2f;", helios::stateName(s.state), s.t0, s.t1);
    std::printf("\nproblems  %d critical, %d warnings, %d notes\n", d.count(viewer::Severity::Critical),
                d.count(viewer::Severity::Warning), d.count(viewer::Severity::Info));
    for (const auto& f : d.findings) {
        std::printf("  %-8s %-12s %s%s  %s\n", qPrintable(viewer::severityText(f.severity)),
                    qPrintable(viewer::categoryText(f.category)), qPrintable(d.timeText(f.t)),
                    f.count > 1 ? qPrintable(QStringLiteral(" (x%1)").arg(f.count)) : "", qPrintable(f.title));
        std::printf("           %s\n", qPrintable(f.detail));
    }
    return 0;
}

// --json: the numbers a second reader of the same log can check (CI compares
// them with tools/analysis/helios1_analyze.py), and every problem found.
int writeJson(const viewer::LogData& d, const QString& out) {
    auto num = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
    QJsonObject o;
    o[QStringLiteral("samples")] = static_cast<qint64>(d.size());
    o[QStringLiteral("t0_s")] = d.t0 >= 0 ? QJsonValue(d.t0) : QJsonValue();
    o[QStringLiteral("mainstage_s")] = d.mainstageS;
    o[QStringLiteral("pc_mean_mainstage")] = num(d.pcMeanMainstage);
    o[QStringLiteral("verdict")] = d.verdict();
    QJsonArray states;
    for (const auto& s : d.spans)
        states.append(QJsonObject{{QStringLiteral("state"), QString::fromUtf8(helios::stateName(s.state))},
                                  {QStringLiteral("start_s"), s.t0}, {QStringLiteral("end_s"), s.t1}});
    o[QStringLiteral("states")] = states;
    QJsonArray aborts;
    for (const auto& a : d.aborts)
        aborts.append(QJsonObject{
            {QStringLiteral("reason"), QString::fromUtf8(helios::abortReasonText(a.reason))},
            {QStringLiteral("channel"), a.channel >= 0 && a.channel < helios::kChannelCount
                                            ? QJsonValue(QString::fromUtf8(helios::kChannels[a.channel].tag))
                                            : QJsonValue()},
            {QStringLiteral("time_s"), a.t},
            {QStringLiteral("in_state"), QString::fromUtf8(helios::stateName(a.inState))}});
    o[QStringLiteral("aborts")] = aborts;
    QJsonArray limits;
    for (const auto& u : d.limitUse) {
        if (!u.watched) continue;
        limits.append(QJsonObject{
            {QStringLiteral("limit"), u.tag},
            {QStringLiteral("low"), u.low > -helios::kNoLimit ? QJsonValue(static_cast<double>(u.low)) : QJsonValue()},
            {QStringLiteral("high"), u.high < helios::kNoLimit ? QJsonValue(static_cast<double>(u.high)) : QJsonValue()},
            {QStringLiteral("margin"), u.closest},
            {QStringLiteral("worst"), static_cast<double>(u.closestValue)},
            {QStringLiteral("over_s"), u.overS}});
    }
    o[QStringLiteral("limits")] = limits;
    QJsonArray problems;
    for (const auto& f : d.findings)
        problems.append(QJsonObject{{QStringLiteral("severity"), viewer::severityText(f.severity)},
                                    {QStringLiteral("category"), viewer::categoryText(f.category)},
                                    {QStringLiteral("time_s"), f.t},
                                    {QStringLiteral("count"), f.count},
                                    {QStringLiteral("title"), f.title},
                                    {QStringLiteral("detail"), f.detail}});
    o[QStringLiteral("problems")] = problems;
    QFile f(out);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        std::fprintf(stderr, "cannot write %s\n", qPrintable(out));
        return 1;
    }
    f.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    std::printf("wrote %s\n", qPrintable(out));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("helios1-viewer"));
    QApplication::setApplicationDisplayName(QStringLiteral("HELIOS 1 Log Viewer"));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("HELIOS 1 log viewer: the PCU's SD log (LOGnnnn.H1L) or a CSV recording. "
                                                    "Reads files only; opens no network port."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("files"), QStringLiteral("Logs to open (the first is shown, the rest go to Compare)."));
    QCommandLineOption checkOpt(QStringLiteral("check"), QStringLiteral("Print the summary and the problems of the file and quit."));
    QCommandLineOption limitsOpt(QStringLiteral("limits"), QStringLiteral("Limits file to check a CSV against (an SD log has its own)."),
                                 QStringLiteral("file"));
    QCommandLineOption shotOpt(QStringLiteral("screenshot"), QStringLiteral("Save the window as a PNG and quit."), QStringLiteral("png"));
    QCommandLineOption tabOpt(QStringLiteral("tab"), QStringLiteral("With --screenshot: the tab to show (0 = Summary, 7 = Plots X–Y)."), QStringLiteral("n"),
                              QStringLiteral("0"));
    QCommandLineOption sizeOpt(QStringLiteral("size"), QStringLiteral("With --screenshot: window size, e.g. 1600x980."), QStringLiteral("wxh"),
                               QStringLiteral("1600x980"));
    QCommandLineOption reportOpt(QStringLiteral("report"), QStringLiteral("Write the PDF report of the file and quit."), QStringLiteral("pdf"));
    QCommandLineOption jsonOpt(QStringLiteral("json"), QStringLiteral("Write the key numbers and the problems of the file as JSON and quit."),
                               QStringLiteral("file"));
    parser.addOptions({checkOpt, limitsOpt, shotOpt, tabOpt, sizeOpt, reportOpt, jsonOpt});
    parser.process(app);

    helios::Limits fileLimits;
    const helios::Limits* limits = nullptr;
    if (parser.isSet(limitsOpt)) {
        QString why;
        if (!readLimits(parser.value(limitsOpt), fileLimits, &why)) {
            std::fprintf(stderr, "cannot use the limits file %s: %s\n", qPrintable(parser.value(limitsOpt)), qPrintable(why));
            return 1;
        }
        limits = &fileLimits;
    }
    const QStringList files = parser.positionalArguments();
    if (parser.isSet(checkOpt)) {
        if (files.size() != 1) {
            std::fprintf(stderr, "--check needs one file\n");
            return 2;
        }
        return check(files.front(), limits);
    }
    if (parser.isSet(jsonOpt)) {
        if (files.size() != 1) {
            std::fprintf(stderr, "--json needs one file\n");
            return 2;
        }
        viewer::LogData d;
        QString why;
        if (!d.load(files.front(), limits, &why)) {
            std::fprintf(stderr, "cannot read %s: %s\n", qPrintable(files.front()), qPrintable(why));
            return 1;
        }
        return writeJson(d, parser.value(jsonOpt));
    }
    if (parser.isSet(reportOpt)) {
        if (files.size() != 1) {
            std::fprintf(stderr, "--report needs one file\n");
            return 2;
        }
        viewer::LogData d;
        QString why;
        if (!d.load(files.front(), limits, &why)) {
            std::fprintf(stderr, "cannot read %s: %s\n", qPrintable(files.front()), qPrintable(why));
            return 1;
        }
        const QString pdf = parser.value(reportOpt);
        if (!viewer::writePdfReport(d, pdf, &why)) {
            std::fprintf(stderr, "%s\n", qPrintable(why));
            return 1;
        }
        std::printf("wrote %s\n", qPrintable(pdf));
        return 0;
    }

    darkTheme(app);
    ViewerWindow w(limits);
    if (parser.isSet(shotOpt)) {
        const QStringList wh = parser.value(sizeOpt).split(QLatin1Char('x'));
        w.resize(wh.value(0).toInt() > 0 ? wh.value(0).toInt() : 1600, wh.value(1).toInt() > 0 ? wh.value(1).toInt() : 980);
        w.show();
        for (const QString& f : files) w.openFile(f, false);
        w.showTab(parser.value(tabOpt).toInt());
        const QString png = parser.value(shotOpt);
        QTimer::singleShot(600, &w, [&w, png] {
            const bool ok = w.grab().save(png);
            std::printf("%s %s\n", ok ? "wrote" : "cannot write", qPrintable(png));
            QApplication::exit(ok ? 0 : 1);
        });
        return app.exec();
    }
    const QRect avail = app.primaryScreen() ? app.primaryScreen()->availableGeometry() : QRect(0, 0, 1600, 980);
    if (avail.width() < 1600 || avail.height() < 980) w.showMaximized();
    else {
        w.resize(1600, 980);
        w.show();
    }
    for (const QString& f : files) w.openFile(f, true);
    return app.exec();
}

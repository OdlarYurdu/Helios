#include "Report.h"

#include <QDateTime>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "../gui/Format.h"
#include "LogData.h"
#include "Presets.h"
#include "TimePlot.h"
#include "Widgets.h"
#include "XYPlot.h"

#ifndef HELIOS_VERSION
#define HELIOS_VERSION "?"
#endif

using namespace helios;

namespace viewer {

QString statesText(uint16_t mask) {
    auto one = [](uint16_t m) {
        char b[160] = "";
        formatStates(m, b, sizeof b);
        return QString::fromLatin1(b);
    };
    QString all = one(mask);  // not const: returned by move
    if (all == QStringLiteral("ALL")) return all;
    QStringList runs;
    const int n = static_cast<int>(State::COUNT);
    for (int s = 0; s < n;) {
        if (!(mask & (1u << s))) {
            ++s;
            continue;
        }
        int e = s;
        while (e + 1 < n && (mask & (1u << (e + 1)))) ++e;
        const QString first = one(static_cast<uint16_t>(1u << s));
        runs << (e == s ? first : e == s + 1 ? first + QStringLiteral(", ") + one(static_cast<uint16_t>(1u << e))
                                             : first + QStringLiteral(" → ") + one(static_cast<uint16_t>(1u << e)));
        s = e + 1;
    }
    return runs.join(QStringLiteral(", "));
}

namespace {

// Paper colours.
const QColor kInk(0x1b, 0x1f, 0x24);
const QColor kMuted(0x5f, 0x6b, 0x76);
const QColor kRule(0xd5, 0xdb, 0xe1);
const QColor kZebra(0xf5, 0xf7, 0xf9);
const QColor kHead(0x24, 0x30, 0x3d);
const QColor kAccent(0x1e, 0x88, 0xe5);
const QColor kRed(0xc6, 0x28, 0x28);
const QColor kAmber(0xb2, 0x6a, 0x00);
const QColor kBlue(0x15, 0x65, 0xc0);
const QColor kGreen(0x2e, 0x7d, 0x32);

QColor sevColor(Severity s) { return s == Severity::Critical ? kRed : s == Severity::Warning ? kAmber : kBlue; }

QString num(double v, int decimals, const QString& unit = {}) {
    if (!std::isfinite(v)) return QStringLiteral("—");
    return QStringLiteral("%1%2").arg(v, 0, 'f', decimals).arg(unit.isEmpty() ? QString() : QStringLiteral(" ") + unit);
}

struct Column {
    QString head;
    double width;  // 0: the rest
    Qt::Alignment align = Qt::AlignLeft;
};

struct Cell {
    QString text;     // first line, bold when Row::boldFirst
    QString more;     // further lines, regular
    QColor color;     // invalid: ink
};

struct Row {
    std::vector<Cell> cells;
    bool dim = false;
};

// A4 pages drawn top to bottom, 96 units per inch.
class Doc {
public:
    Doc(QPdfWriter& w, QString footer) : w_(w), footer_(std::move(footer)) {
        p_.begin(&w_);
        p_.setRenderHint(QPainter::Antialiasing, true);
        p_.setRenderHint(QPainter::TextAntialiasing, true);
        W = w_.width();
        bottom_ = w_.height() - 26;
        family_ = QGuiApplication::font().family();
    }
    ~Doc() { finish(); }
    bool ok() const { return p_.isActive(); }

    void finish() {
        if (!p_.isActive()) return;
        drawFooter();
        p_.end();
    }

    QFont font(double pt, bool bold = false, bool italic = false) const {
        QFont f(family_);
        f.setPointSizeF(pt);
        f.setBold(bold);
        f.setItalic(italic);
        return f;
    }
    double textHeight(const QString& text, const QFont& f, double width) const {
        if (text.isEmpty()) return 0;
        const QFontMetricsF fm(f, &w_);
        return fm.boundingRect(QRectF(0, 0, width, 1e6), Qt::TextWordWrap | Qt::AlignLeft, text).height();
    }

    void newPage() {
        drawFooter();
        w_.newPage();
        ++page_;
        y = 0;
    }
    // Room for h more units on this page, else a new page.
    void need(double h) {
        if (y + h > bottom_ && y > 0) newPage();
    }
    double room() const { return bottom_ - y; }

    void text(const QString& t, const QFont& f, const QColor& c, double after = 4, double x = 0, double width = -1) {
        if (width < 0) width = W - x;
        const double h = textHeight(t, f, width);
        need(h);
        p_.setFont(f);
        p_.setPen(c);
        p_.drawText(QRectF(x, y, width, h + 2), Qt::TextWordWrap | Qt::AlignLeft, t);
        y += h + after;
    }

    void heading(const QString& t, double keepWith = 120) {
        need(44 + keepWith);
        if (y > 0) y += 10;
        p_.fillRect(QRectF(0, y + 3, 5, 20), kAccent);
        p_.setFont(font(15, true));
        p_.setPen(kInk);
        p_.drawText(QRectF(14, y, W - 14, 26), Qt::AlignLeft | Qt::AlignVCenter, t);
        y += 32;
    }

    void subheading(const QString& t) {
        p_.setFont(font(11.5, true));
        p_.setPen(kInk);
        p_.drawText(QRectF(0, y, W, 20), Qt::AlignLeft | Qt::AlignVCenter, t);
        y += 22;
    }

    void image(const QImage& img, double h, double x = 0, double width = -1) {
        if (width < 0) width = W - x;
        p_.drawImage(QRectF(x, y, width, h), img);
    }

    // A table that continues on the next page with its header again.
    void table(const std::vector<Column>& cols, const std::vector<Row>& rows, bool boldFirst, double pt = 8) {
        std::vector<double> wd;
        double fixed = 0;
        int rest = 0;
        for (const Column& c : cols) {
            fixed += c.width;
            if (c.width <= 0) ++rest;
        }
        wd.reserve(cols.size());
        for (const Column& c : cols) wd.push_back(c.width > 0 ? c.width : std::max(40.0, (W - fixed) / std::max(1, rest)));
        const QFont f = font(pt), fb = font(pt, true), fh = font(pt, true);
        const double pad = 4;
        auto header = [&] {
            const double h = 20;
            p_.fillRect(QRectF(0, y, W, h), kHead);
            double x = 0;
            p_.setFont(fh);
            p_.setPen(Qt::white);
            for (size_t i = 0; i < cols.size(); ++i) {
                p_.drawText(QRectF(x + pad, y, wd[i] - 2 * pad, h), Qt::AlignVCenter | cols[i].align, cols[i].head);
                x += wd[i];
            }
            y += h;
        };
        need(20 + 24);
        header();
        int zebra = 0;
        for (const Row& r : rows) {
            double h = 0;
            for (size_t i = 0; i < cols.size() && i < r.cells.size(); ++i) {
                const Cell& c = r.cells[i];
                const double cw = wd[i] - 2 * pad;
                double ch = textHeight(c.text, boldFirst && i == cols.size() - 1 ? fb : f, cw);
                if (!c.more.isEmpty()) ch += 1 + textHeight(c.more, f, cw);
                h = std::max(h, ch);
            }
            h += 2 * pad;
            if (y + h > bottom_) {
                newPage();
                header();
            }
            if (zebra++ % 2) p_.fillRect(QRectF(0, y, W, h), kZebra);
            double x = 0;
            for (size_t i = 0; i < cols.size() && i < r.cells.size(); ++i) {
                const Cell& c = r.cells[i];
                const double cw = wd[i] - 2 * pad;
                const bool bold = (boldFirst && i == cols.size() - 1) || (c.color.isValid() && i == 0);
                const QFont& cf = bold ? fb : f;
                p_.setFont(cf);
                p_.setPen(r.dim ? kMuted : c.color.isValid() ? c.color : kInk);
                const double th = textHeight(c.text, cf, cw);
                p_.drawText(QRectF(x + pad, y + pad, cw, th + 2), Qt::TextWordWrap | cols[i].align, c.text);
                if (!c.more.isEmpty()) {
                    p_.setFont(f);
                    p_.setPen(kMuted);
                    p_.drawText(QRectF(x + pad, y + pad + th + 1, cw, textHeight(c.more, f, cw) + 2), Qt::TextWordWrap | cols[i].align, c.more);
                }
                x += wd[i];
            }
            p_.setPen(QPen(kRule, 0.6));
            p_.drawLine(QPointF(0, y + h), QPointF(W, y + h));
            y += h;
        }
        y += 8;
    }

    QPainter& painter() { return p_; }
    double W = 0;
    double y = 0;

private:
    void drawFooter() {
        const double fy = w_.height() - 16;
        p_.setPen(QPen(kRule, 0.6));
        p_.drawLine(QPointF(0, fy - 4), QPointF(W, fy - 4));
        p_.setFont(font(7.5));
        p_.setPen(kMuted);
        p_.drawText(QRectF(0, fy, W * 0.8, 14), Qt::AlignLeft | Qt::AlignVCenter, footer_);
        p_.drawText(QRectF(W * 0.6, fy, W * 0.4, 14), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("page %1").arg(page_));
    }

    QPdfWriter& w_;
    QPainter p_;
    QString footer_;
    QString family_;
    double bottom_ = 0;
    int page_ = 1;
};

QVector<TimePlot::Marker> markers(const LogData& d) {
    QVector<TimePlot::Marker> m;
    if (d.t0 >= 0) m.push_back({d.t0, QColor(0x43, 0xa0, 0x47), QStringLiteral("T0")});
    for (const auto& a : d.aborts) m.push_back({a.t, QColor(0xe5, 0x39, 0x35), QStringLiteral("ABORT")});
    return m;
}

// ------------------------------------------------------------- page 1

void coverPage(Doc& doc, const LogData& d) {
    QPainter& p = doc.painter();
    const double W = doc.W;
    const QString name = QFileInfo(d.path).fileName();

    // Title band.
    const double bandH = 76;
    p.fillRect(QRectF(0, 0, W, bandH), kHead);
    p.fillRect(QRectF(0, bandH - 4, W, 4), kAccent);
    p.setPen(QColor(0x90, 0xca, 0xf9));
    p.setFont(doc.font(8.5, true));
    p.drawText(QRectF(18, 10, W, 16), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("HELIOS 1  ·  LIQUID ROCKET ENGINE TEST STAND"));
    p.setPen(Qt::white);
    p.setFont(doc.font(21, true));
    p.drawText(QRectF(18, 26, W, 34), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Test report"));
    p.setFont(doc.font(11, true));
    p.drawText(QRectF(0, 14, W - 18, 22), Qt::AlignRight | Qt::AlignVCenter, name);
    p.setFont(doc.font(8.5));
    p.setPen(QColor(0xc8, 0xd2, 0xdc));
    QString when = d.startUnixMs ? QDateTime::fromMSecsSinceEpoch(d.startUnixMs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                                 : QStringLiteral("PCU clock not set");
    p.drawText(QRectF(0, 36, W - 18, 16), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1 · %2").arg(d.kindText(), when));
    p.drawText(QRectF(0, 52, W - 18, 16), Qt::AlignRight | Qt::AlignVCenter,
               QStringLiteral("%1 s · %2 samples").arg(d.duration(), 0, 'f', 1).arg(d.samplesRead));
    doc.y = bandH + 14;

    // The verdict.
    const int lvl = d.verdictLevel();
    const QColor vc = lvl == 2 ? kRed : lvl == 1 ? kAmber : kGreen;
    const QColor vbg = lvl == 2 ? QColor(0xfd, 0xec, 0xea) : lvl == 1 ? QColor(0xff, 0xf6, 0xe0) : QColor(0xe8, 0xf5, 0xe9);
    const QFont vf = doc.font(13, true);
    const double vh = doc.textHeight(d.verdict(), vf, W - 40) + 22;
    p.fillRect(QRectF(0, doc.y, W, vh), vbg);
    p.fillRect(QRectF(0, doc.y, 6, vh), vc);
    p.setFont(vf);
    p.setPen(vc.darker(115));
    p.drawText(QRectF(20, doc.y + 11, W - 40, vh - 22), Qt::TextWordWrap | Qt::AlignVCenter, d.verdict());
    doc.y += vh + 14;

    // Key numbers.
    struct Tile {
        QString caption, value, sub;
        QColor color;
    };
    std::vector<Tile> tiles;
    if (!d.aborts.empty()) {
        const auto& a = d.aborts.front();
        tiles.push_back({QStringLiteral("RESULT"), QStringLiteral("ABORT"),
                         QStringLiteral("%1 in %2 at %3").arg(QString::fromUtf8(abortReasonText(a.reason)), QString::fromUtf8(stateName(a.inState)), d.timeText(a.t)),
                         kRed});
    } else if (d.t0 >= 0 && d.burnEnd >= 0) {
        tiles.push_back({QStringLiteral("RESULT"), QStringLiteral("BURN OK"),
                         d.cutShort() ? QStringLiteral("no abort, but the file ends in %1").arg(QString::fromUtf8(stateName(d.endState())))
                                      : QStringLiteral("T0 to SHUTDOWN without an abort"),
                         d.cutShort() ? kAmber : kGreen});
    } else if (d.t0 >= 0) {
        tiles.push_back({QStringLiteral("RESULT"), QStringLiteral("CUT SHORT"), QStringLiteral("the log ends during the burn"), kAmber});
    } else if (d.cutShort()) {
        tiles.push_back({QStringLiteral("RESULT"), QStringLiteral("CUT SHORT"),
                         QStringLiteral("the file ends in %1").arg(QString::fromUtf8(stateName(d.endState()))), kAmber});
    } else if (d.highestState != State::Safe) {
        tiles.push_back({QStringLiteral("RESULT"), QStringLiteral("NO IGNITION"),
                         QStringLiteral("stopped in %1 without an abort").arg(QString::fromUtf8(stateName(d.highestState))), kAmber});
    } else {
        tiles.push_back({QStringLiteral("RESULT"), QStringLiteral("NO TEST"), QStringLiteral("the PCU stayed in SAFE"), kMuted});
    }
    if (d.t0 >= 0 && d.burnEnd >= 0)
        tiles.push_back({QStringLiteral("BURN"), QStringLiteral("%1 s").arg(d.burnEnd - d.t0, 0, 'f', 2),
                         QStringLiteral("set %1 s · MAINSTAGE %2 s").arg(d.stageSeconds).arg(d.mainstageS, 0, 'f', 2), kInk});
    else
        tiles.push_back({QStringLiteral("BURN"), QStringLiteral("—"), QStringLiteral("no ignition in this log"), kMuted});
    tiles.push_back({QStringLiteral("CHAMBER PRESSURE"), num(d.pcMeanMainstage, 2, QStringLiteral("bar(a)")),
                     std::isfinite(d.pcPeak) ? QStringLiteral("MAINSTAGE mean · peak %1").arg(num(d.pcPeak, 2)) : QStringLiteral("no burn"),
                     std::isfinite(d.pcMeanMainstage) ? kInk : kMuted});
    tiles.push_back({QStringLiteral("PUMP SPEED PEAK"),
                     std::isfinite(d.loxPumpPeak) ? QStringLiteral("%1 | %2").arg(num(d.loxPumpPeak, 1), num(d.fuelPumpPeak, 1)) : QStringLiteral("—"),
                     QStringLiteral("krpm · LOX pump | fuel pump"), std::isfinite(d.loxPumpPeak) ? kInk : kMuted});
    tiles.push_back({QStringLiteral("THRUST PEAK"), num(d.thrustPeak, 2, QStringLiteral("kN")), QStringLiteral("WT-34, START / MAINSTAGE"),
                     std::isfinite(d.thrustPeak) ? kInk : kMuted});
    const int nc = d.count(Severity::Critical), nw = d.count(Severity::Warning), ni = d.count(Severity::Info);
    tiles.push_back({QStringLiteral("PROBLEMS"), QStringLiteral("%1 · %2").arg(nc).arg(nw),
                     QStringLiteral("critical · warnings (and %1 notes)").arg(ni), nc ? kRed : nw ? kAmber : kGreen});
    tiles.push_back({QStringLiteral("LOG"), QStringLiteral("%1 s").arg(d.duration(), 0, 'f', 1),
                     QStringLiteral("%1 samples").arg(d.samplesRead), kInk});
    const bool limOk = !d.haveLimits || d.limits.info.ok();
    tiles.push_back({QStringLiteral("LIMITS USED"),
                     d.haveLimits && d.limits.info.source == LimitsSource::File ? QStringLiteral("file v%1").arg(d.limits.info.version)
                                                                                : QStringLiteral("built-in"),
                     d.limitsText, limOk ? kInk : kRed});
    const double gap = 8, tw = (W - 3 * gap) / 4, th = 70;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const Tile& t = tiles[i];
        const int row = static_cast<int>(i / 4), col = static_cast<int>(i % 4);  // 4 a row
        const QRectF r(col * (tw + gap), doc.y + row * (th + gap), tw, th);
        p.fillRect(r, kZebra);
        p.fillRect(QRectF(r.left(), r.top(), 3, r.height()), t.color == kInk ? kAccent : t.color);
        p.setFont(doc.font(7, true));
        p.setPen(kMuted);
        p.drawText(r.adjusted(11, 6, -6, 0), Qt::AlignLeft | Qt::AlignTop, t.caption);
        p.setFont(doc.font(14, true));
        p.setPen(t.color);
        p.drawText(r.adjusted(11, 18, -6, 0), Qt::AlignLeft | Qt::AlignTop, t.value);
        p.setFont(doc.font(7));
        p.setPen(kMuted);
        p.drawText(r.adjusted(11, 44, -6, -4), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, t.sub);
    }
    doc.y += 2 * th + gap + 16;

    // The states as a bar (width grows with the square root of the time, as on screen).
    doc.subheading(QStringLiteral("Sequence"));
    if (!d.spans.empty()) {
        const int n = static_cast<int>(d.spans.size());
        const double minW = std::min(34.0, W / n);
        double total = 0;
        for (const StateSpan& s : d.spans) total += std::sqrt(std::max(s.t1 - s.t0, 0.0));
        double x = 0;
        for (const StateSpan& s : d.spans) {
            const double share = total > 0 ? std::sqrt(std::max(s.t1 - s.t0, 0.0)) / total : 1.0 / n;
            const double w = minW + (W - minW * n) * share;
            const QRectF r(x, doc.y, w - 1.5, 24);
            p.fillRect(r, fmt::stateColor(s.state));
            p.setFont(doc.font(6.5, true));
            p.setPen(Qt::white);
            const QString nm = QString::fromUtf8(stateName(s.state));
            if (QFontMetricsF(p.font(), p.device()).horizontalAdvance(nm) < r.width() - 3) p.drawText(r, Qt::AlignCenter, nm);
            p.setFont(doc.font(6));
            p.setPen(kMuted);
            p.drawText(QRectF(x, doc.y + 25, w, 11), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("%1 s").arg(s.t1 - s.t0, 0, 'f', s.t1 - s.t0 < 10 ? 2 : 0));
            x += w;
        }
        doc.y += 42;
    }

    // What happened, in time order.
    struct Line {
        double t;
        QString text;
        QColor color;
    };
    std::vector<Line> lines;
    lines.reserve(d.spans.size() + d.aborts.size() + d.findings.size());
    for (const StateSpan& s : d.spans)
        lines.push_back({s.t0, QStringLiteral("%1 for %2 s").arg(QString::fromUtf8(stateName(s.state))).arg(s.t1 - s.t0, 0, 'f', s.t1 - s.t0 < 10 ? 3 : 1), kInk});
    for (const auto& a : d.aborts) lines.push_back({a.t, QStringLiteral("ABORT — %1").arg(QString::fromUtf8(abortReasonText(a.reason))), kRed});
    for (const Finding& f : d.findings)
        if (f.category == Category::Command && f.severity == Severity::Warning) lines.push_back({f.t, f.title, kAmber});
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.t < b.t; });

    const double colW = (W - 16) / 2;
    const double top = doc.y;
    doc.subheading(QStringLiteral("What happened"));
    {
        // Time and text on the left half; the rest is in the tables after the plots.
        double y = doc.y;
        p.setFont(doc.font(8));
        for (size_t i = 0; i < lines.size(); ++i) {
            const Line& ln = lines[i];
            if (y > top + 330) {
                p.setPen(kMuted);
                p.drawText(QRectF(0, y, colW, 14), Qt::AlignLeft, QStringLiteral("… and %1 more").arg(lines.size() - i));
                y += 14;
                break;
            }
            p.setPen(kMuted);
            p.drawText(QRectF(0, y, 74, 14), Qt::AlignLeft | Qt::AlignVCenter, d.timeText(ln.t));
            p.setPen(ln.color);
            p.drawText(QRectF(78, y, colW - 78, 14), Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetricsF(p.font(), p.device()).elidedText(ln.text, Qt::ElideRight, colW - 80));
            y += 14;
        }
        doc.y = y;
    }
    const double leftEnd = doc.y;

    // The worst problems on the right half.
    double y = top;
    p.setFont(doc.font(11.5, true));
    p.setPen(kInk);
    p.drawText(QRectF(colW + 16, y, colW, 20), Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("Most important problems"));
    y += 22;
    int shown = 0;
    for (const Finding& f : d.findings) {
        if (shown >= 7 || y > top + 330) break;
        if (f.severity == Severity::Info && shown >= 3) continue;
        const QString pillText = severityText(f.severity);
        p.setFont(doc.font(6.5, true));
        const double pw = QFontMetricsF(p.font(), p.device()).horizontalAdvance(pillText) + 10;
        p.fillRect(QRectF(colW + 16, y + 1, pw, 13), sevColor(f.severity));
        p.setPen(Qt::white);
        p.drawText(QRectF(colW + 16, y + 1, pw, 13), Qt::AlignCenter, pillText);
        const QFont tf = doc.font(8.5, true);
        const double titleH = doc.textHeight(f.title, tf, colW - pw - 8);
        p.setFont(tf);
        p.setPen(kInk);
        p.drawText(QRectF(colW + 16 + pw + 6, y, colW - pw - 8, titleH + 2), Qt::TextWordWrap, f.title);
        y += std::max(titleH, 14.0) + 1;
        p.setFont(doc.font(7.5));
        p.setPen(kMuted);
        p.drawText(QRectF(colW + 16 + pw + 6, y, colW - pw - 8, 12), Qt::AlignLeft,
                   QStringLiteral("%1 · %2 · %3%4").arg(d.timeText(f.t), QString::fromUtf8(stateName(f.state)), categoryText(f.category),
                                                       f.count > 1 ? QStringLiteral(" · %1 times").arg(f.count) : QString()));
        y += 17;
        ++shown;
    }
    if (d.findings.empty()) {
        p.setFont(doc.font(10, true));
        p.setPen(kGreen);
        p.drawText(QRectF(colW + 16, y, colW, 18), Qt::AlignLeft, QStringLiteral("Nothing to report."));
        y += 20;
    }
    doc.y = std::max(leftEnd, y) + 10;

    // The file.
    doc.subheading(QStringLiteral("The file"));
    std::vector<Row> rows;
    auto kv = [&rows](const QString& k, const QString& v) { rows.push_back({{{k, {}, kMuted}, {v, {}, {}}}, false}); };
    kv(QStringLiteral("File"), d.path);
    kv(QStringLiteral("Kind"), d.kindText());
    if (d.kind == LogData::Kind::SdLog)
        kv(QStringLiteral("Session"), QStringLiteral("%1 · firmware %2 · protocol v%3")
                                          .arg(QString::number(d.sessionId, 16).rightJustified(8, QLatin1Char('0')),
                                               d.firmware.isEmpty() ? QStringLiteral("?") : d.firmware)
                                          .arg(d.protocolVersion));
    if (d.t0 >= 0) kv(QStringLiteral("T0"), QStringLiteral("%1 s from the start of the log").arg(d.t0, 0, 'f', 3));
    kv(QStringLiteral("Limits"), d.limitsText);
    if (d.kind == LogData::Kind::SdLog) {
        kv(QStringLiteral("Data"), QStringLiteral("%1 records lost · %2 broken bytes · %3 ms late outside SAFE")
                                       .arg(d.lostRecords)
                                       .arg(d.skippedBytes)
                                       .arg(d.missingSamples));
        if (d.linkRecords)
            kv(QStringLiteral("Link"), QStringLiteral("longest heartbeat gap %1 ms · %2 bad packets").arg(d.maxHeartbeatGapMs).arg(d.badPackets));
    }
    // Plain rows without a header bar.
    const QFont f = doc.font(8);
    for (const Row& r : rows) {
        const double h = doc.textHeight(r.cells[1].text, f, W - 90) + 4;
        doc.need(h);
        p.setFont(f);
        p.setPen(kMuted);
        p.drawText(QRectF(0, doc.y, 86, h), Qt::AlignLeft | Qt::AlignTop, r.cells[0].text);
        p.setPen(kInk);
        p.drawText(QRectF(90, doc.y, W - 90, h), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, r.cells[1].text);
        doc.y += h;
    }
}

// ------------------------------------------------------------- plots

void plotPages(Doc& doc, const LogData& d) {
    const bool burn = d.t0 >= 0;
    const double burnFrom = d.t0 - 3, burnTo = (d.burnEnd > 0 ? d.burnEnd : d.t0 + d.stageSeconds) + 4;
    doc.newPage();
    doc.heading(QStringLiteral("Plots against time"));
    doc.text(burn ? QStringLiteral("From 3 s before ignition (T0) to 4 s after the burn; Tanks over the whole log. "
                                   "Coloured bands: the PCU state. Dashed red lines: abort limits.")
                  : QStringLiteral("The whole log (no ignition in it). Coloured bands: the PCU state. Dashed red lines: abort limits."),
             doc.font(8.5), kMuted, 8);
    for (const Preset& pr : presets()) {
        TimePlot tp;
        QVector<TimePlot::Trace> tr;
        for (int i = 0; i < pr.series.size(); ++i) tr.push_back({&d, pr.series[i], seriesColor(i), 0, {}});
        tp.setTraces(tr);
        tp.setStateLog(&d);
        tp.setMarkers(markers(d));
        tp.setAxis(burn ? d.t0 : 0, burn);
        tp.setLimitLines(true);
        const bool whole = !burn || pr.name == QStringLiteral("Tanks");
        if (whole) tp.fitAll();
        else tp.setView(burnFrom, burnTo);
        // Tall enough for every legend row above 70 px of lines per lane.
        const double plotH = std::ceil(std::max(292.0, tp.heightFor(doc.W, 70)));
        const QFont wf = doc.font(8.5), lf = doc.font(8.5, false, true);
        const double textH = doc.textHeight(pr.what, wf, doc.W) + doc.textHeight(QStringLiteral("Look for: ") + pr.lookFor, lf, doc.W) + 30;
        doc.need(textH + plotH + 10);
        doc.subheading(pr.name + (whole && burn ? QStringLiteral("  (whole log)") : QString()));
        doc.text(pr.what, wf, kInk, 1);
        doc.text(QStringLiteral("Look for: ") + pr.lookFor, lf, kMuted, 5);
        doc.image(tp.render(QSize(static_cast<int>(doc.W), static_cast<int>(plotH)), 2.5, TimePlot::Theme::Print), plotH);
        doc.y += plotH + 14;
    }

    // X–Y plots of the burn.
    if (!burn) return;
    doc.newPage();
    doc.heading(QStringLiteral("X–Y plots of the burn"));
    doc.text(QStringLiteral("Every sample from T0 to the end of the burn as a dot, coloured by the PCU state. "
                            "Against a command, the dashed y = x line is where the value should be."),
             doc.font(8.5), kMuted, 8);
    const double gap = 14, w = (doc.W - gap) / 2, h = 250;
    const double from = d.t0, to = d.burnEnd > 0 ? d.burnEnd : d.t0 + d.stageSeconds;
    const auto& xs = xyPresets();
    for (int i = 0; i < xs.size(); i += 2) {
        double rowH = 0;
        for (int k = i; k < std::min<int>(i + 2, xs.size()); ++k)
            rowH = std::max(rowH, 20 + h + 6 + doc.textHeight(xs[k].lookFor, doc.font(7.5, false, true), w));
        doc.need(rowH + 10);
        const double y0 = doc.y;
        for (int k = i; k < std::min<int>(i + 2, xs.size()); ++k) {
            const XyPreset& x = xs[k];
            const double x0 = (k - i) * (w + gap);
            XYPlot xp;
            xp.setLog(&d);
            xp.setSeries(x.x, x.y);
            xp.setSpan(from, to);
            xp.setDiagonal(x.diagonal);
            QPainter& p = doc.painter();
            p.setFont(doc.font(9.5, true));
            p.setPen(kInk);
            p.drawText(QRectF(x0, y0, w, 18), Qt::AlignLeft | Qt::AlignVCenter, x.name);
            doc.y = y0 + 20;
            doc.image(xp.render(QSize(static_cast<int>(w), static_cast<int>(h)), 2.5, XYPlot::Theme::Print), h, x0, w);
            doc.y = y0 + 20 + h + 4;
            doc.text(x.lookFor, doc.font(7.5, false, true), kMuted, 0, x0, w);
        }
        doc.y = y0 + rowH + 10;
    }
}

// ------------------------------------------------------------- tables

void problemPages(Doc& doc, const LogData& d) {
    doc.newPage();
    doc.heading(QStringLiteral("Problems (%1)").arg(d.findings.size()));
    if (d.findings.empty()) {
        doc.text(QStringLiteral("Nothing to report."), doc.font(10, true), kGreen);
        return;
    }
    doc.text(QStringLiteral("Critical first, then warnings, then notes; by time within each. Time from T0 when there is one."),
             doc.font(8.5), kMuted, 6);
    std::vector<Row> rows;
    for (const Finding& f : d.findings) {
        Row r;
        r.cells.push_back({severityText(f.severity), {}, sevColor(f.severity)});
        r.cells.push_back({d.timeText(f.t), {}, {}});
        r.cells.push_back({QString::fromUtf8(stateName(f.state)), {}, {}});
        r.cells.push_back({categoryText(f.category), {}, {}});
        r.cells.push_back({f.title + (f.count > 1 ? QStringLiteral(" (%1 times)").arg(f.count) : QString()), f.detail, {}});
        rows.push_back(std::move(r));
    }
    doc.table({{QStringLiteral("Severity"), 62}, {QStringLiteral("Time"), 80}, {QStringLiteral("State"), 70}, {QStringLiteral("Kind"), 58}, {QStringLiteral("Problem"), 0}},
              rows, true);
}

void limitPages(Doc& doc, const LogData& d) {
    doc.heading(QStringLiteral("Abort limits: how close the test came"));
    doc.text(QStringLiteral("Limits in use: %1. Margin: the smallest distance to the limit as a share of the sensor range "
                            "(below 0: over it). Closest first.")
                 .arg(d.limitsText),
             doc.font(8.5), kMuted, 6);
    std::vector<const LimitUse*> order;
    order.reserve(d.limitUse.size());
    for (const LimitUse& u : d.limitUse) order.push_back(&u);
    std::stable_sort(order.begin(), order.end(), [](const LimitUse* a, const LimitUse* b) {
        const double fa = a->watched && a->closestT >= 0 ? a->closestFrac : 1e9, fb = b->watched && b->closestT >= 0 ? b->closestFrac : 1e9;
        return fa < fb;
    });
    std::vector<Row> rows;
    for (const LimitUse* u : order) {
        const bool have = u->watched && u->closestT >= 0;
        const int c = u->channel;
        QStringList note;
        if (u->overS > 0) note << QStringLiteral("OVER %1 s").arg(u->overS, 0, 'f', 3);
        else if (u->nearS > 0) note << QStringLiteral("near %1 s").arg(u->nearS, 0, 'f', 2);
        if (u->bypassed) note << QStringLiteral("BYPASS (off)");
        if (u->placeholder) note << QStringLiteral("placeholder number");
        if (!u->watched && !u->bypassed) note << QStringLiteral("never active");
        const QColor col = u->overS > 0 ? kRed : u->nearS > 0 ? kAmber : QColor();
        Row r;
        r.dim = !u->watched && !u->bypassed;
        r.cells.push_back({u->tag, {}, col});
        r.cells.push_back({u->low > -kNoLimit ? QString::number(u->low, 'g', 6) : QString(), {}, {}});
        r.cells.push_back({u->high < kNoLimit ? QString::number(u->high, 'g', 6) : QString(), {}, {}});
        r.cells.push_back({statesText(u->states), {}, {}});
        r.cells.push_back({u->persistStartMs ? QStringLiteral("%1 ms (START %2)").arg(u->persistMs).arg(u->persistStartMs)
                                             : QStringLiteral("%1 ms").arg(u->persistMs),
                           {}, {}});
        r.cells.push_back({have ? (c >= 0 ? fmt::value(c, u->closestValue) : QString::number(static_cast<double>(u->closestValue))) : QString(), {}, {}});
        r.cells.push_back({have ? QStringLiteral("%1 %").arg(u->closestFrac * 100, 0, 'f', 1) : QString(), {}, col});
        r.cells.push_back({have ? QStringLiteral("%1 · %2").arg(d.timeText(u->closestT), QString::fromUtf8(stateName(u->closestState))) : QString(), {}, {}});
        r.cells.push_back({note.join(QStringLiteral(" · ")), {}, col});
        rows.push_back(std::move(r));
    }
    doc.table({{QStringLiteral("Limit"), 62},
               {QStringLiteral("Low"), 40, Qt::AlignRight},
               {QStringLiteral("High"), 40, Qt::AlignRight},
               {QStringLiteral("Active in"), 104},
               {QStringLiteral("Persist"), 66},
               {QStringLiteral("Closest"), 66, Qt::AlignRight},
               {QStringLiteral("Margin"), 46, Qt::AlignRight},
               {QStringLiteral("When"), 104},
               {QStringLiteral("Note"), 0}},
              rows, false, 7.5);
}

void channelPages(Doc& doc, const LogData& d) {
    doc.heading(QStringLiteral("Channels: min, max and mean"));
    doc.text(QStringLiteral("Healthy samples only. Burn: START and MAINSTAGE. Bad: share of samples with a broken wire, a short or no data."),
             doc.font(8.5), kMuted, 6);
    std::vector<Row> rows;
    QStringList notFitted;
    for (int c = 0; c < kChannelCount; ++c) {
        const ChannelStats& st = d.stats[static_cast<size_t>(c)];
        if (st.allNotFitted && st.notFitted) {
            notFitted << seriesTag(c);
            continue;
        }
        const int dec = fmt::decimals(c);
        auto v = [&](bool have, double x) { return have ? QString::number(x, 'f', dec) : QStringLiteral("—"); };
        const double bad = d.samplesRead ? 100.0 * static_cast<double>(st.badSamples) / static_cast<double>(d.samplesRead) : 0.0;
        Row r;
        r.cells.push_back({seriesTag(c), {}, st.badSamples ? kAmber : QColor()});
        r.cells.push_back({seriesName(c), {}, {}});
        r.cells.push_back({seriesUnit(c), {}, {}});
        r.cells.push_back({v(st.n, st.min), {}, {}});
        r.cells.push_back({v(st.n, st.max), {}, {}});
        r.cells.push_back({v(st.n, st.mean()), {}, {}});
        r.cells.push_back({v(st.hotN, st.hotMin), {}, {}});
        r.cells.push_back({v(st.hotN, st.hotMax), {}, {}});
        r.cells.push_back({v(st.hotN, st.hotMean()), {}, {}});
        r.cells.push_back({st.badSamples ? QStringLiteral("%1 %").arg(bad, 0, 'f', bad < 1 ? 2 : 1) : QString(), {}, kAmber});
        rows.push_back(std::move(r));
    }
    doc.table({{QStringLiteral("Channel"), 66},
               {QStringLiteral("Name"), 0},
               {QStringLiteral("Unit"), 40},
               {QStringLiteral("Min"), 46, Qt::AlignRight},
               {QStringLiteral("Max"), 46, Qt::AlignRight},
               {QStringLiteral("Mean"), 46, Qt::AlignRight},
               {QStringLiteral("Burn min"), 56, Qt::AlignRight},
               {QStringLiteral("Burn max"), 56, Qt::AlignRight},
               {QStringLiteral("Burn mean"), 60, Qt::AlignRight},
               {QStringLiteral("Bad"), 40, Qt::AlignRight}},
              rows, false, 7.5);
    if (!notFitted.isEmpty())
        doc.text(QStringLiteral("Not fitted in this test: %1.").arg(notFitted.join(QStringLiteral(", "))), doc.font(8), kMuted, 4);
}

}  // namespace

bool writePdfReport(const LogData& d, const QString& path, QString* error) {
    QPdfWriter w(path);
    w.setPageSize(QPageSize(QPageSize::A4));
    w.setPageMargins(QMarginsF(14, 12, 14, 12), QPageLayout::Millimeter);
    w.setResolution(96);
    w.setTitle(QStringLiteral("HELIOS 1 test report — %1").arg(QFileInfo(d.path).fileName()));
    w.setCreator(QStringLiteral("helios1-viewer %1").arg(QStringLiteral(HELIOS_VERSION)));
    {
        Doc doc(w, QStringLiteral("HELIOS 1 test report · %1 · written %2 by helios1-viewer %3")
                       .arg(QFileInfo(d.path).fileName(), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")),
                            QStringLiteral(HELIOS_VERSION)));
        if (!doc.ok()) {
            if (error) *error = QStringLiteral("cannot write %1 (open in another program, or no permission?)").arg(path);
            return false;
        }
        coverPage(doc, d);
        plotPages(doc, d);
        problemPages(doc, d);
        doc.y += 10;
        limitPages(doc, d);
        doc.y += 10;
        channelPages(doc, d);
    }
    if (QFileInfo(path).size() <= 0) {
        if (error) *error = QStringLiteral("cannot write %1").arg(path);
        return false;
    }
    return true;
}

}  // namespace viewer

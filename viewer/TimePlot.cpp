#include "TimePlot.h"

#include <QHash>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

#include "../gui/Format.h"
#include "LogData.h"

using namespace helios;

namespace viewer {

namespace {
constexpr double kLeft = 70, kRight = 14, kTop = 24, kBottom = 40, kLaneGap = 12;
constexpr double kLegendRow = 18;
constexpr double kMinData = 44;  // the least height a lane's lines get before its legend gives way

// 1, 2 or 5 times a power of ten, about span / n.
double niceStep(double span, int n) {
    if (!(span > 0)) return 1;
    const double raw = span / n;
    const double p = std::pow(10.0, std::floor(std::log10(raw)));
    const double m = raw / p;
    return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
}

QString shortState(State s) {
    switch (s) {
        case State::Safe: return QStringLiteral("SAFE");
        case State::Armed: return QStringLiteral("ARMED");
        case State::Pressurize: return QStringLiteral("PRESS");
        case State::Chilldown: return QStringLiteral("CHILL");
        case State::Ready: return QStringLiteral("READY");
        case State::Terminal: return QStringLiteral("TERM");
        case State::Ignition: return QStringLiteral("IGN");
        case State::Start: return QStringLiteral("START");
        case State::Mainstage: return QStringLiteral("MAIN");
        case State::Shutdown: return QStringLiteral("SHUT");
        case State::Purge: return QStringLiteral("PURGE");
        case State::Safing: return QStringLiteral("SAFING");
        case State::COUNT: break;
    }
    return {};
}

QString valueText(int series, double v) {
    if (!std::isfinite(v)) return QStringLiteral("—");
    if (series >= 0 && series < kChannelCount) return fmt::value(series, static_cast<float>(v));
    return QStringLiteral("%1 %2").arg(v, 0, 'f', 2).arg(seriesUnit(series));
}

// What a lane measures, from its unit: "pressure, bar(a)".
QString laneTitle(const QString& unit) {
    static const QHash<QString, QString> what = {
        {QStringLiteral("bar"), QStringLiteral("pressure")},       {QStringLiteral("bar(a)"), QStringLiteral("pressure")},
        {QStringLiteral("°C"), QStringLiteral("temperature")},     {QStringLiteral("%"), QStringLiteral("level")},
        {QStringLiteral("L/s"), QStringLiteral("flow")},           {QStringLiteral("krpm"), QStringLiteral("speed")},
        {QStringLiteral("g rms"), QStringLiteral("vibration")},    {QStringLiteral("kN"), QStringLiteral("force")},
        {QStringLiteral("A"), QStringLiteral("current")},          {QStringLiteral("V"), QStringLiteral("voltage")},
        {QStringLiteral("°"), QStringLiteral("angle")},            {QStringLiteral("bar rms"), QStringLiteral("pressure ripple")},
        {QStringLiteral("wet"), QStringLiteral("level switch")},
    };
    const QString w = what.value(unit);
    return w.isEmpty() ? unit : QStringLiteral("%1, %2").arg(w, unit);
}

// On paper the light screen colours are too pale.
QColor ink(const QColor& c, bool print) { return print ? c.darker(150) : c; }

// One legend row after another: calls place(trace index, x, row) for each
// trace of the lane; returns the rows used.
int legendRows(const QFontMetricsF& fm, const QVector<int>& traces, const std::function<QString(int)>& text, double width,
               const std::function<void(int, double, int)>& place) {
    double x = 0;
    int row = 0;
    for (int k : traces) {
        const double w = fm.horizontalAdvance(text(k)) + 26;
        if (x > 0 && x + w > width) {
            x = 0;
            ++row;
        }
        if (place) place(k, x, row);
        x += w + 6;
    }
    return traces.isEmpty() ? 0 : row + 1;
}
}  // namespace

TimePlot::Palette TimePlot::palette(Theme t) {
    if (t == Theme::Print)
        return {Qt::white, QColor(0xfa, 0xfb, 0xfc), QColor(0xe3, 0xe7, 0xeb), QColor(0xb8, 0xc0, 0xc8), QColor(0x45, 0x4e, 0x57),
                QColor(0x1b, 0x1f, 0x24), QColor(0xd3, 0x2f, 0x2f), QColor(0xff, 0xff, 0xff, 235), QColor(0xff, 0xff, 0xff, 0), true};
    return {QColor(0x14, 0x18, 0x1d), QColor(0x19, 0x1e, 0x24), QColor(0x2a, 0x31, 0x39), QColor(0x33, 0x3c, 0x46), QColor(0xa8, 0xb2, 0xbc),
            QColor(0xe6, 0xeb, 0xf0), QColor(0xff, 0x52, 0x52), QColor(0x14, 0x18, 0x1d, 225), QColor(0x14, 0x18, 0x1d, 0), false};
}

TimePlot::TimePlot(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
}

void TimePlot::invalidate() {
    dirty_ = true;
    update();
}

void TimePlot::setTraces(const QVector<Trace>& traces) {
    traces_ = traces;
    layoutLanes();
    invalidate();
}

void TimePlot::setStateLog(const LogData* log, double offset) {
    stateLog_ = log;
    stateOffset_ = offset;
    invalidate();
}

void TimePlot::setMarkers(const QVector<Marker>& m) {
    markers_ = m;
    invalidate();
}

void TimePlot::setAxis(double origin, bool timeFromT0) {
    origin_ = origin;
    tAxis_ = timeFromT0;
    invalidate();
}

void TimePlot::setLimitLines(bool on) {
    limitLines_ = on;
    invalidate();
}

void TimePlot::setEmptyText(const QString& text) {
    emptyText_ = text;
    invalidate();
}

void TimePlot::layoutLanes() {
    lanes_.clear();
    for (int i = 0; i < traces_.size(); ++i) {
        const QString unit = seriesUnit(traces_[i].series);
        auto it = std::find_if(lanes_.begin(), lanes_.end(), [&](const Lane& l) { return l.unit == unit; });
        if (it == lanes_.end()) {
            lanes_.push_back({});
            lanes_.back().unit = unit;
            it = lanes_.end() - 1;
        }
        it->traces << i;
    }
}

QString TimePlot::traceLabel(const Trace& tr) const { return tr.label.isEmpty() ? seriesLabel(tr.series) : tr.label; }

double TimePlot::fullStart() const {
    double s = 1e300;
    for (const Trace& t : traces_)
        if (t.log && t.log->size()) s = std::min(s, t.log->t.front() + t.offset);
    if (s > 1e299 && stateLog_ && stateLog_->size()) s = stateLog_->t.front() + stateOffset_;
    return s > 1e299 ? 0 : s;
}

double TimePlot::fullEnd() const {
    double e = -1e300;
    for (const Trace& t : traces_)
        if (t.log && t.log->size()) e = std::max(e, t.log->t.back() + t.offset);
    if (e < -1e299 && stateLog_ && stateLog_->size()) e = stateLog_->t.back() + stateOffset_;
    return e < -1e299 ? 1 : e;
}

void TimePlot::setView(double x0, double x1) {
    if (x1 < x0) std::swap(x0, x1);
    const double span = std::max(x1 - x0, 0.002);
    const double full = std::max(fullEnd() - fullStart(), 0.002);
    if (span > full * 1.2) {
        fitAll();
        return;
    }
    const double mid = (x0 + x1) / 2;
    x0_ = mid - span / 2;
    x1_ = mid + span / 2;
    invalidate();
    emit viewChanged(x0_, x1_);
}

void TimePlot::fitAll() {
    const double a = fullStart(), b = fullEnd();
    const double pad = std::max((b - a) * 0.01, 0.001);
    x0_ = a - pad;
    x1_ = b + pad;
    invalidate();
    emit viewChanged(x0_, x1_);
}

void TimePlot::zoom(double factor) {
    const double mid = (x0_ + x1_) / 2, half = (x1_ - x0_) / 2 * factor;
    setView(mid - half, mid + half);
}

QRectF TimePlot::plotArea() const {
    return QRectF(kLeft, kTop, canvas_.width() - kLeft - kRight, canvas_.height() - kTop - kBottom);
}

double TimePlot::xToPixel(double x) const {
    const QRectF a = plotArea();
    return a.left() + (x - x0_) / (x1_ - x0_) * a.width();
}

double TimePlot::pixelToX(double px) const {
    const QRectF a = plotArea();
    return x0_ + (px - a.left()) / a.width() * (x1_ - x0_);
}

QString TimePlot::xLabel(double x, double step) const {
    const int dec = step >= 1 ? 0 : step >= 0.1 ? 1 : step >= 0.01 ? 2 : 3;
    if (!tAxis_) return QStringLiteral("%1 s").arg(x, 0, 'f', dec);
    const double r = x - origin_;
    if (std::fabs(r) < step / 2) return QStringLiteral("T0");
    return QStringLiteral("T%1%2").arg(r < 0 ? QLatin1Char('-') : QLatin1Char('+')).arg(std::fabs(r), 0, 'f', dec);
}

void TimePlot::autoscale(Lane& lane) const {
    double lo = 1e300, hi = -1e300;
    for (int k : lane.traces) {
        const Trace& tr = traces_[k];
        if (!tr.log || !tr.log->size()) continue;
        const auto& v = tr.log->v[static_cast<size_t>(tr.series)];
        const size_t i0 = tr.log->indexAt(x0_ - tr.offset);
        const size_t i1 = std::min(tr.log->indexAt(x1_ - tr.offset) + 1, tr.log->size() - 1);
        for (size_t i = i0; i <= i1; ++i) {
            const float y = v[i];
            if (!std::isfinite(y)) continue;
            lo = std::min(lo, static_cast<double>(y));
            hi = std::max(hi, static_cast<double>(y));
        }
    }
    if (lo > hi) {
        lo = 0;
        hi = 1;
    } else if (hi - lo < 1e-9) {
        const double pad = std::max(std::fabs(hi) * 0.1, 0.5);
        lo -= pad;
        hi += pad;
    } else {
        const double pad = (hi - lo) * 0.08;
        lo -= pad;
        hi += pad;
    }
    lane.lo = lo;
    lane.hi = hi;
}

QImage TimePlot::render(const QSize& size, double scale, Theme theme) {
    const QSizeF keepCanvas = canvas_;
    const QVector<Lane> keepLanes = lanes_;
    const double keepCols = colScale_;
    canvas_ = size;
    colScale_ = scale;
    QImage img(QSize(qRound(size.width() * scale), qRound(size.height() * scale)), QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(scale);
    {
        QPainter p(&img);
        QFont f = font();
        f.setPointSizeF(9);
        drawBase(p, palette(theme), f);
    }
    canvas_ = keepCanvas;
    lanes_ = keepLanes;
    colScale_ = keepCols;
    return img;
}

double TimePlot::heightFor(double width, double dataHeight) const {
    QImage device(1, 1, QImage::Format_ARGB32_Premultiplied);
    QFont f = font();
    f.setPointSizeF(9 * 0.9);  // as render() draws the legends
    const QFontMetricsF fm(f, &device);
    auto label = [this](int k) { return traceLabel(traces_[k]); };
    double h = kTop + kBottom + kLaneGap * std::max(0, static_cast<int>(lanes_.size()) - 1);
    for (const Lane& l : lanes_) {
        const int rows = legendRows(fm, l.traces, label, width - kLeft - kRight - 12, {});
        h += (rows ? rows * kLegendRow + 6 : 0) + dataHeight;
    }
    return h;
}

void TimePlot::placeLanes(const QRectF& area, const QFontMetricsF& fm) {
    auto label = [this](int k) { return traceLabel(traces_[k]); };
    const int n = std::max(1, static_cast<int>(lanes_.size()));
    QVector<int> rows;
    double legends = 0;
    for (const Lane& l : lanes_) {
        rows << legendRows(fm, l.traces, label, area.width() - 12, {});
        legends += rows.back() ? rows.back() * kLegendRow + 6 : 0;
    }
    const double free = area.height() - kLaneGap * (n - 1);
    const bool fits = free - legends >= n * kMinData;
    double y = area.top();
    for (int i = 0; i < lanes_.size(); ++i) {
        Lane& l = lanes_[i];
        if (fits) {  // every legend whole, the lines share what is left
            l.legendShown = rows[i];
            const double legendH = rows[i] ? rows[i] * kLegendRow + 6 : 0;
            l.box = QRectF(area.left(), y, area.width(), legendH + (free - legends) / n);
            l.rect = l.box.adjusted(0, legendH, 0, 0);
        } else {  // a small window: equal lanes, as many legend rows as fit
            const double laneH = free / n;
            l.legendShown = std::clamp(static_cast<int>((laneH * 0.45 - 6) / kLegendRow), rows[i] ? 1 : 0, rows[i]);
            l.box = QRectF(area.left(), y, area.width(), laneH);
            l.rect = l.box.adjusted(0, l.legendShown ? l.legendShown * kLegendRow + 6 : 0, 0, 0);
        }
        y = l.box.bottom() + kLaneGap;
        autoscale(l);
    }
}

void TimePlot::resizeEvent(QResizeEvent* e) {
    dirty_ = true;
    QWidget::resizeEvent(e);
}

void TimePlot::paintEvent(QPaintEvent*) {
    canvas_ = size();
    const qreal dpr = devicePixelRatioF();
    const QSize px(qRound(width() * dpr), qRound(height() * dpr));
    if (dirty_ || base_.size() != px) {
        base_ = QPixmap(px);
        base_.setDevicePixelRatio(dpr);
        colScale_ = dpr;
        QPainter bp(&base_);
        drawBase(bp, palette(Theme::Screen), font());
        dirty_ = false;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, base_);
    drawOverlay(p, font());
}

void TimePlot::drawBase(QPainter& p, const Palette& pal, const QFont& font) {
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.fillRect(QRectF(QPointF(0, 0), canvas_), pal.bg);
    const QRectF area = plotArea();
    QFont small = font;
    small.setPointSizeF(font.pointSizeF() * 0.9);
    QFont bold = small;
    bold.setBold(true);
    p.setFont(small);
    const QFontMetricsF fm(small, p.device());

    if (traces_.isEmpty() && !stateLog_) {
        p.setPen(pal.text);
        p.drawText(QRectF(QPointF(0, 0), canvas_), Qt::AlignCenter | Qt::TextWordWrap,
                   emptyText_.isEmpty() ? QStringLiteral("Pick channels on the left, or a quick set") : emptyText_);
        return;
    }

    // Lanes: a legend strip on top, the data below it.
    placeLanes(area, fm);
    auto label = [this](int k) { return traceLabel(traces_[k]); };

    // Lane backgrounds first: the state bands go on top of them.
    for (const Lane& l : lanes_) p.fillRect(l.box, pal.laneBg);

    // States behind the lines, and their names in the ribbon above.
    if (stateLog_) {
        const QRectF ribbon(area.left(), 3, area.width(), kTop - 7);
        p.save();
        p.setClipRect(QRectF(area.left(), 0, area.width(), canvas_.height()));
        for (const StateSpan& s : stateLog_->spans) {
            const double a = xToPixel(s.t0 + stateOffset_), b = xToPixel(s.t1 + stateOffset_);
            if (b < area.left() || a > area.right()) continue;
            QColor c = fmt::stateColor(s.state);
            QColor band = c;
            band.setAlpha(s.state == State::Safe ? 0 : pal.print ? 26 : 30);
            for (const Lane& l : lanes_) p.fillRect(QRectF(a, l.rect.top(), b - a, l.rect.height()), band);
            if (lanes_.isEmpty()) p.fillRect(QRectF(a, area.top(), b - a, area.height()), band);
            const QRectF r(std::max(a, ribbon.left()), ribbon.top(), std::min(b, ribbon.right()) - std::max(a, ribbon.left()),
                           ribbon.height());
            c.setAlpha(210);
            p.fillRect(r, c);
            p.setFont(bold);
            p.setPen(Qt::white);
            if (r.width() > QFontMetricsF(bold, p.device()).horizontalAdvance(shortState(s.state)) + 6)
                p.drawText(r, Qt::AlignCenter, shortState(s.state));
        }
        p.restore();
        p.setFont(small);
    }

    // Time grid and labels, the time axis title.
    const double step = niceStep(x1_ - x0_, std::max(2, static_cast<int>(area.width() / 110)));
    const double firstTick = std::ceil((x0_ - (tAxis_ ? origin_ : 0)) / step) * step + (tAxis_ ? origin_ : 0);
    // Counted, not summed: a sum of steps drifts off the round numbers.
    for (int k = 0; k < 1000 && firstTick + k * step <= x1_; ++k) {
        const double x = firstTick + k * step;
        const double px = xToPixel(x);
        p.setPen(QPen(pal.grid, 0));
        for (const Lane& l : lanes_) p.drawLine(QPointF(px, l.rect.top()), QPointF(px, l.rect.bottom()));
        p.setPen(pal.text);
        p.drawText(QRectF(px - 50, area.bottom() + 3, 100, 16), Qt::AlignCenter, xLabel(x, step));
    }
    p.setPen(pal.text);
    p.drawText(QRectF(area.left(), area.bottom() + 19, area.width(), 16), Qt::AlignCenter,
               tAxis_ ? QStringLiteral("time from T0 (ignition), seconds") : QStringLiteral("time from the start of the log, seconds"));

    // Each lane: y grid, unit, limit lines, traces, legend, frame.
    QVector<QRectF> labels;  // limit and marker labels placed so far: the markers keep off them
    for (const Lane& l : lanes_) {
        const QRectF& r = l.rect;
        auto yOf = [&](double v) { return r.bottom() - (v - l.lo) / (l.hi - l.lo) * r.height(); };
        const double ystep = niceStep(l.hi - l.lo, std::max(2, static_cast<int>(r.height() / 34)));
        const double firstY = std::ceil(l.lo / ystep) * ystep;
        for (int k = 0; k < 1000 && firstY + k * ystep <= l.hi; ++k) {
            const double v = firstY + k * ystep;
            const double y = yOf(v);
            p.setPen(QPen(pal.grid, 0));
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            p.setPen(pal.text);
            p.drawText(QRectF(18, y - 8, kLeft - 24, 16), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(std::fabs(v) < ystep / 1000 ? 0.0 : v, 'g', 5));
        }
        p.save();
        p.translate(9, r.center().y());
        p.rotate(-90);
        p.setFont(bold);
        p.setPen(pal.title);
        const QFontMetricsF fbm(bold, p.device());
        const QString title = fbm.horizontalAdvance(laneTitle(l.unit)) <= r.height() ? laneTitle(l.unit) : l.unit;  // short lane: the unit
        p.drawText(QRectF(-r.height() / 2, -8, r.height(), 16), Qt::AlignCenter, fbm.elidedText(title, Qt::ElideRight, r.height()));
        p.restore();

        // Abort limits of the channels in this lane (the log's limits).
        if (limitLines_) {
            QVector<double> drawn;
            for (int k : l.traces) {
                const Trace& tr = traces_[k];
                if (!tr.log || tr.series >= kChannelCount || !tr.log->haveLimits) continue;
                const Limits& lim = tr.log->limits;
                for (uint8_t i = 0; i < lim.redlineCount; ++i) {
                    const Redline& rl = lim.redlines[i];
                    if (rl.bypassed || !redlineCovers(rl, static_cast<uint8_t>(tr.series))) continue;
                    for (int side = 0; side < 2; ++side) {
                        const double v = side == 0 ? rl.low : rl.high;
                        if (side == 0 ? v <= -kNoLimit : v >= kNoLimit) continue;
                        if (v < l.lo || v > l.hi || drawn.contains(v)) continue;
                        drawn << v;
                        const double y = yOf(v);
                        QPen pen(pal.limit, 1.2, Qt::DashLine);
                        p.setPen(pen);
                        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
                        const QString text = QStringLiteral("%1 abort %2 %3")
                                                 .arg(QString::fromUtf8(redlineTag(rl)), side == 0 ? QStringLiteral("below") : QStringLiteral("above"),
                                                      QString::number(v, 'g', 5));
                        const double w = fm.horizontalAdvance(text) + 8;
                        // Under a low limit, over a high one; but always inside
                        // the lane, so a line near its edge keeps the label off
                        // the time axis and the next lane.
                        double top = side == 0 ? y + 1 : y - 15;
                        if (top + 14 > r.bottom()) top = y - 15;
                        if (top < r.top()) top = y + 1;
                        const QRectF box(r.right() - w - 4, top, w, 14);
                        labels << box;
                        p.fillRect(box, pal.limitBg);
                        p.setPen(pal.limit);
                        p.drawText(box, Qt::AlignCenter, text);
                    }
                }
            }
        }

        // Traces: every sample when they fit, else the min and max of each
        // pixel column (a spike of one sample still shows).
        p.save();
        p.setClipRect(r.adjusted(0, -1, 0, 1));
        for (int k : l.traces) {
            const Trace& tr = traces_[k];
            if (!tr.log || !tr.log->size()) continue;
            const auto& t = tr.log->t;
            const auto& v = tr.log->v[static_cast<size_t>(tr.series)];
            const size_t i0 = tr.log->indexAt(x0_ - tr.offset);
            const size_t i1 = std::min(tr.log->indexAt(x1_ - tr.offset) + 1, tr.log->size() - 1);
            // Screen: a cosmetic pen (the fast path). Paper: a little wider.
            QPen pen(ink(tr.color, pal.print), pal.print ? 1.3 : 0);
            pen.setCosmetic(!pal.print);
            pen.setJoinStyle(Qt::RoundJoin);
            p.setPen(pen);
            QPolygonF line;
            auto flush = [&] {
                if (line.size() > 1) p.drawPolyline(line);
                else if (line.size() == 1) p.drawPoint(line.front());
                line.clear();
            };
            const double cols = colScale_;  // pixel columns per logical pixel
            const bool dense = static_cast<double>(i1 - i0) > 2.5 * r.width() * cols;
            int col = std::numeric_limits<int>::min();
            double cmin = 0, cmax = 0;
            for (size_t i = i0; i <= i1; ++i) {
                const float y = v[i];
                if (!std::isfinite(y)) {
                    if (dense && col != std::numeric_limits<int>::min()) line << QPointF((col + 0.5) / cols, yOf(cmin)) << QPointF((col + 0.5) / cols, yOf(cmax));
                    col = std::numeric_limits<int>::min();
                    flush();
                    continue;
                }
                const double px = xToPixel(t[i] + tr.offset);
                if (!dense) {
                    line << QPointF(px, yOf(y));
                    continue;
                }
                const int c = static_cast<int>(std::floor(px * cols));
                if (c != col) {
                    if (col != std::numeric_limits<int>::min()) line << QPointF((col + 0.5) / cols, yOf(cmin)) << QPointF((col + 0.5) / cols, yOf(cmax));
                    col = c;
                    cmin = cmax = y;
                } else {
                    cmin = std::min(cmin, static_cast<double>(y));
                    cmax = std::max(cmax, static_cast<double>(y));
                }
            }
            if (dense && col != std::numeric_limits<int>::min()) line << QPointF((col + 0.5) / cols, yOf(cmin)) << QPointF((col + 0.5) / cols, yOf(cmax));
            flush();
        }
        p.restore();

        // Legend: colour, tag and name of every line in this lane.
        p.save();
        p.setClipRect(l.box);
        const double lx0 = l.box.left() + 8, ly0 = l.box.top() + 3;
        legendRows(fm, l.traces, label, l.box.width() - 12, [&](int k, double x, int row) {
            if (row >= l.legendShown) return;  // never over the lines
            const Trace& tr = traces_[k];
            const double lx = lx0 + x, ly = ly0 + row * kLegendRow;
            p.fillRect(QRectF(lx, ly + 7, 16, 3), ink(tr.color, pal.print));
            p.setPen(pal.print ? pal.title : tr.color.lighter(120));
            p.drawText(QRectF(lx + 21, ly, fm.horizontalAdvance(label(k)) + 4, kLegendRow - 2), Qt::AlignLeft | Qt::AlignVCenter, label(k));
        });
        p.restore();
        p.setPen(QPen(pal.frame, 0));
        p.setBrush(Qt::NoBrush);
        p.drawRect(l.box);
        p.drawLine(QPointF(l.rect.left(), l.rect.top()), QPointF(l.rect.right(), l.rect.top()));
    }

    // Markers: T0, abort, the selected problem.
    p.save();
    p.setClipRect(QRectF(area.left(), 0, area.width(), canvas_.height()));
    for (const Marker& m : markers_) {
        const double px = xToPixel(m.x);
        if (px < area.left() || px > area.right()) continue;
        p.setPen(QPen(ink(m.color, pal.print), 1.6));
        if (lanes_.isEmpty()) p.drawLine(QPointF(px, area.top()), QPointF(px, area.bottom()));
        for (const Lane& l : lanes_) p.drawLine(QPointF(px, l.rect.top()), QPointF(px, l.rect.bottom()));  // not over the legends
        if (m.label.isEmpty()) continue;
        p.setFont(bold);
        const double w = QFontMetricsF(bold, p.device()).horizontalAdvance(m.label) + 8;
        // At the bottom (the legends are at the top of each lane), right of
        // the line if there is room; if another label (or a limit's) is
        // there, left of it, then a row higher.
        const bool rightFirst = px + w + 2 < area.right();
        QRectF box;
        for (int k = 0; k < 8 && box.isNull(); ++k) {
            const bool right = (k % 2 == 0) == rightFirst;
            const int row = k / 2;  // a row higher every 2 tries
            const QRectF c(right ? px + 2 : px - w - 2, area.bottom() - 17 - row * 17, w, 15);
            if (c.left() < area.left() || c.right() > area.right()) continue;
            if (std::none_of(labels.begin(), labels.end(), [&](const QRectF& o) { return o.adjusted(-2, 0, 2, 0).intersects(c); })) box = c;
        }
        if (box.isNull()) box = QRectF(rightFirst ? px + 2 : px - w - 2, area.bottom() - 17, w, 15);
        labels << box;
        p.fillRect(box, m.color.darker(pal.print ? 120 : 160));
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, m.label);
    }
    p.restore();
}

void TimePlot::drawOverlay(QPainter& p, const QFont& font) {
    const QRectF area = plotArea();
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont small = font;
    small.setPointSizeF(font.pointSizeF() * 0.9);
    QFont bold = small;
    bold.setBold(true);

    // Dragged span (right button).
    if (selecting_) {
        const double a = xToPixel(selFrom_), b = mouse_.x();
        p.fillRect(QRectF(std::min(a, b), area.top(), std::fabs(b - a), area.height()), QColor(0x1e, 0x88, 0xe5, 60));
    }
    if (!hover_ || !area.contains(mouse_) || panning_ || traces_.isEmpty()) return;

    // The cursor, a dot on every line and every value under it.
    const double x = pixelToX(mouse_.x());
    p.setPen(QPen(QColor(0xe0, 0xe6, 0xec, 150), 1, Qt::DashLine));
    p.drawLine(QPointF(mouse_.x(), area.top()), QPointF(mouse_.x(), area.bottom()));
    QString head = xLabel(x, 0.001);
    if (stateLog_ && stateLog_->size()) head += QStringLiteral("   ") + QString::fromUtf8(stateName(stateLog_->stateAt(x - stateOffset_)));
    QStringList names, values;
    QVector<QColor> colors;
    for (const Lane& l : lanes_) {
        for (int k : l.traces) {
            const Trace& tr = traces_[k];
            QString val = QStringLiteral("—");
            if (tr.log && tr.log->size()) {
                const double lt = x - tr.offset;
                if (lt >= tr.log->t.front() && lt <= tr.log->t.back()) {
                    const size_t i = tr.log->indexAt(lt);
                    const float y = tr.log->v[static_cast<size_t>(tr.series)][i];
                    val = valueText(tr.series, y);
                    if (tr.series < kChannelCount) {
                        const uint8_t st = tr.log->statusAt(tr.series, i);
                        if (st) val += QStringLiteral("  [%1]").arg(QString::fromUtf8(statusText(static_cast<ChannelStatus>(st))));
                    }
                    if (std::isfinite(y) && l.hi > l.lo) {
                        const double py = l.rect.bottom() - (y - l.lo) / (l.hi - l.lo) * l.rect.height();
                        if (py >= l.rect.top() && py <= l.rect.bottom()) {
                            p.setPen(QPen(QColor(0x14, 0x18, 0x1d), 1.5));
                            p.setBrush(tr.color);
                            p.drawEllipse(QPointF(mouse_.x(), py), 3.5, 3.5);
                            p.setBrush(Qt::NoBrush);
                        }
                    }
                }
            }
            names << traceLabel(tr);
            values << val;
            colors << tr.color;
        }
    }
    const QFontMetricsF fm(small, p.device()), fb(bold, p.device());
    double wn = 0, wv = 0;
    for (const QString& s : names) wn = std::max(wn, fm.horizontalAdvance(s));
    for (const QString& s : values) wv = std::max(wv, fb.horizontalAdvance(s));
    const double w = std::max(wn + wv + 50, fb.horizontalAdvance(head) + 24), rowH = 17;
    const double h = (names.size() + 1) * rowH + 12;
    double bx = mouse_.x() + 16, by = mouse_.y() + 12;
    if (bx + w > width() - 4) bx = mouse_.x() - w - 16;
    if (bx < 2) bx = 2;
    if (by + h > height() - 4) by = height() - h - 4;
    if (by < 2) by = 2;
    p.setPen(QPen(QColor(0x3d, 0x47, 0x52), 1));
    p.setBrush(QColor(0x20, 0x26, 0x2d, 240));
    p.drawRoundedRect(QRectF(bx, by, w, h), 6, 6);
    p.setBrush(Qt::NoBrush);
    p.setFont(bold);
    p.setPen(QColor(0xe6, 0xeb, 0xf0));
    p.drawText(QRectF(bx + 10, by + 5, w - 20, rowH), Qt::AlignLeft | Qt::AlignVCenter, head);
    for (int i = 0; i < names.size(); ++i) {
        const double y = by + 6 + (i + 1) * rowH;
        p.fillRect(QRectF(bx + 10, y + 7, 12, 3), colors[i]);
        p.setFont(small);
        p.setPen(QColor(0xb8, 0xc2, 0xcc));
        p.drawText(QRectF(bx + 28, y, wn + 4, rowH), Qt::AlignLeft | Qt::AlignVCenter, names[i]);
        p.setFont(bold);
        p.setPen(colors[i].lighter(125));
        p.drawText(QRectF(bx + w - wv - 12, y, wv + 4, rowH), Qt::AlignRight | Qt::AlignVCenter, values[i]);
    }
}

void TimePlot::wheelEvent(QWheelEvent* e) {
    const double steps = e->angleDelta().y() / 120.0;
    if (steps == 0) return;
    const double f = std::pow(0.8, steps);
    const double anchor = pixelToX(e->position().x());
    setView(anchor - (anchor - x0_) * f, anchor + (x1_ - anchor) * f);
    e->accept();
}

void TimePlot::mousePressEvent(QMouseEvent* e) {
    mouse_ = e->position();
    pressPos_ = mouse_;
    if (e->button() == Qt::LeftButton) {
        panning_ = true;
        panX0_ = x0_;
        panX1_ = x1_;
        setCursor(Qt::ClosedHandCursor);
    } else if (e->button() == Qt::RightButton) {
        selecting_ = true;
        selFrom_ = pixelToX(mouse_.x());
    }
    update();
}

void TimePlot::mouseMoveEvent(QMouseEvent* e) {
    mouse_ = e->position();
    hover_ = true;
    if (panning_) {
        const double dx = (mouse_.x() - pressPos_.x()) / plotArea().width() * (panX1_ - panX0_);
        x0_ = panX0_ - dx;
        x1_ = panX1_ - dx;
        dirty_ = true;
        emit viewChanged(x0_, x1_);
    }
    update();  // the cursor only, unless the view moved
}

void TimePlot::mouseReleaseEvent(QMouseEvent* e) {
    mouse_ = e->position();
    if (panning_ && e->button() == Qt::LeftButton) {
        panning_ = false;
        setCursor(Qt::CrossCursor);
    }
    if (selecting_ && e->button() == Qt::RightButton) {
        selecting_ = false;
        if (std::fabs(mouse_.x() - pressPos_.x()) > 4) setView(selFrom_, pixelToX(mouse_.x()));
    }
    update();
}

void TimePlot::mouseDoubleClickEvent(QMouseEvent*) { fitAll(); }

void TimePlot::leaveEvent(QEvent*) {
    hover_ = false;
    update();
}

void TimePlot::keyPressEvent(QKeyEvent* e) {
    const double span = x1_ - x0_;
    switch (e->key()) {
        case Qt::Key_Left: setView(x0_ - span * 0.2, x1_ - span * 0.2); break;
        case Qt::Key_Right: setView(x0_ + span * 0.2, x1_ + span * 0.2); break;
        case Qt::Key_Plus:
        case Qt::Key_Equal: zoom(0.7); break;
        case Qt::Key_Minus: zoom(1.4); break;
        case Qt::Key_Home:
        case Qt::Key_0: fitAll(); break;
        default: QWidget::keyPressEvent(e); return;
    }
}

}  // namespace viewer

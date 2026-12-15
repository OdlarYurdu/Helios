#include "TimePlot.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <limits>

#include "../gui/Format.h"
#include "LogData.h"

using namespace helios;

namespace viewer {

namespace {
const QColor kBg(0x17, 0x1b, 0x20);
const QColor kLaneBg(0x1b, 0x20, 0x26);
const QColor kGrid(0x2c, 0x33, 0x3b);
const QColor kText(0xb0, 0xb8, 0xc0);
const QColor kLimit(0xff, 0x52, 0x52);
constexpr double kLeft = 66, kRight = 14, kTop = 24, kBottom = 26, kLaneGap = 10;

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
}  // namespace

TimePlot::TimePlot(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
}

void TimePlot::setTraces(const QVector<Trace>& traces) {
    traces_ = traces;
    layoutLanes();
    update();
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
    update();
    emit viewChanged(x0_, x1_);
}

void TimePlot::fitAll() {
    const double a = fullStart(), b = fullEnd();
    const double pad = std::max((b - a) * 0.01, 0.001);
    x0_ = a - pad;
    x1_ = b + pad;
    update();
    emit viewChanged(x0_, x1_);
}

void TimePlot::zoom(double factor) {
    const double mid = (x0_ + x1_) / 2, half = (x1_ - x0_) / 2 * factor;
    setView(mid - half, mid + half);
}

QRectF TimePlot::plotArea() const { return QRectF(kLeft, kTop, width() - kLeft - kRight, height() - kTop - kBottom); }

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

void TimePlot::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), kBg);
    const QRectF area = plotArea();
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    QFont bold = small;
    bold.setBold(true);
    p.setFont(small);

    if (traces_.isEmpty() && !stateLog_) {
        p.setPen(kText);
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap,
                   emptyText_.isEmpty() ? QStringLiteral("Pick channels on the left") : emptyText_);
        return;
    }

    // Lanes.
    const int n = std::max(1, static_cast<int>(lanes_.size()));
    const double laneH = (area.height() - kLaneGap * (n - 1)) / n;
    for (int i = 0; i < lanes_.size(); ++i) {
        lanes_[i].rect = QRectF(area.left(), area.top() + i * (laneH + kLaneGap), area.width(), laneH);
        autoscale(lanes_[i]);
    }

    // States behind everything, and their names in the ribbon above.
    if (stateLog_) {
        const QRectF ribbon(area.left(), 3, area.width(), kTop - 7);
        p.save();
        p.setClipRect(QRectF(area.left(), 0, area.width(), height()));
        for (const StateSpan& s : stateLog_->spans) {
            const double a = xToPixel(s.t0 + stateOffset_), b = xToPixel(s.t1 + stateOffset_);
            if (b < area.left() || a > area.right()) continue;
            QColor c = fmt::stateColor(s.state);
            QColor band = c;
            band.setAlpha(s.state == State::Safe ? 0 : 34);
            for (const Lane& l : lanes_) p.fillRect(QRectF(a, l.rect.top(), b - a, l.rect.height()), band);
            if (lanes_.isEmpty()) p.fillRect(QRectF(a, area.top(), b - a, area.height()), band);
            const QRectF r(std::max(a, ribbon.left()), ribbon.top(), std::min(b, ribbon.right()) - std::max(a, ribbon.left()),
                           ribbon.height());
            c.setAlpha(200);
            p.fillRect(r, c);
            p.setFont(bold);
            p.setPen(Qt::white);
            if (r.width() > p.fontMetrics().horizontalAdvance(shortState(s.state)) + 6)
                p.drawText(r, Qt::AlignCenter, shortState(s.state));
        }
        p.restore();
        p.setFont(small);
    }

    // Time grid and labels.
    const double step = niceStep(x1_ - x0_, std::max(2, static_cast<int>(area.width() / 110)));
    const double firstTick = std::ceil((x0_ - (tAxis_ ? origin_ : 0)) / step) * step + (tAxis_ ? origin_ : 0);
    for (double x = firstTick; x <= x1_; x += step) {
        const double px = xToPixel(x);
        p.setPen(kGrid);
        for (const Lane& l : lanes_) p.drawLine(QPointF(px, l.rect.top()), QPointF(px, l.rect.bottom()));
        p.setPen(kText);
        p.drawText(QRectF(px - 50, area.bottom() + 4, 100, 18), Qt::AlignCenter, xLabel(x, step));
    }

    // Each lane: frame, y grid, limit lines, traces, legend.
    for (const Lane& l : lanes_) {
        const QRectF& r = l.rect;
        auto yOf = [&](double v) { return r.bottom() - (v - l.lo) / (l.hi - l.lo) * r.height(); };
        const double ystep = niceStep(l.hi - l.lo, std::max(2, static_cast<int>(r.height() / 34)));
        p.setPen(kText);
        for (double v = std::ceil(l.lo / ystep) * ystep; v <= l.hi; v += ystep) {
            const double y = yOf(v);
            p.setPen(kGrid);
            p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
            p.setPen(kText);
            p.drawText(QRectF(0, y - 8, kLeft - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(std::fabs(v) < ystep / 1000 ? 0.0 : v, 'g', 5));
        }
        p.save();
        p.translate(10, r.center().y());
        p.rotate(-90);
        p.setPen(kText);
        p.drawText(QRectF(-r.height() / 2, -9, r.height(), 14), Qt::AlignCenter, l.unit);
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
                        p.setPen(QPen(kLimit, 1.2, Qt::DashLine));
                        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
                        const QString text = QStringLiteral("%1 %2 limit %3")
                                                 .arg(QString::fromUtf8(redlineTag(rl)), side == 0 ? QStringLiteral("low") : QStringLiteral("high"),
                                                      QString::number(v, 'g', 5));
                        const double w = p.fontMetrics().horizontalAdvance(text) + 8;
                        const QRectF box(r.right() - w - 4, side == 0 ? y + 1 : y - 15, w, 14);
                        p.fillRect(box, QColor(0x17, 0x1b, 0x20, 220));
                        p.setPen(kLimit);
                        p.drawText(box, Qt::AlignCenter, text);
                    }
                }
            }
        }

        // Traces.
        p.save();
        p.setClipRect(r.adjusted(0, -1, 0, 1));
        for (int k : l.traces) {
            const Trace& tr = traces_[k];
            if (!tr.log || !tr.log->size()) continue;
            const auto& t = tr.log->t;
            const auto& v = tr.log->v[static_cast<size_t>(tr.series)];
            const size_t i0 = tr.log->indexAt(x0_ - tr.offset);
            const size_t i1 = std::min(tr.log->indexAt(x1_ - tr.offset) + 1, tr.log->size() - 1);
            p.setPen(QPen(tr.color, 1.5));
            QPolygonF line;
            auto flush = [&] {
                if (line.size() > 1) p.drawPolyline(line);
                else if (line.size() == 1) p.drawPoint(line.front());
                line.clear();
            };
            const bool dense = static_cast<double>(i1 - i0) > 2.5 * r.width();
            int col = std::numeric_limits<int>::min();
            double cmin = 0, cmax = 0;
            for (size_t i = i0; i <= i1; ++i) {
                const float y = v[i];
                if (!std::isfinite(y)) {
                    if (dense && col != std::numeric_limits<int>::min()) line << QPointF(col, yOf(cmin)) << QPointF(col, yOf(cmax));
                    col = std::numeric_limits<int>::min();
                    flush();
                    continue;
                }
                const double px = xToPixel(t[i] + tr.offset);
                if (!dense) {
                    line << QPointF(px, yOf(y));
                    continue;
                }
                const int c = static_cast<int>(std::floor(px));
                if (c != col) {
                    if (col != std::numeric_limits<int>::min()) line << QPointF(col, yOf(cmin)) << QPointF(col, yOf(cmax));
                    col = c;
                    cmin = cmax = y;
                } else {
                    cmin = std::min(cmin, static_cast<double>(y));
                    cmax = std::max(cmax, static_cast<double>(y));
                }
            }
            if (dense && col != std::numeric_limits<int>::min()) line << QPointF(col, yOf(cmin)) << QPointF(col, yOf(cmax));
            flush();
        }
        p.restore();

        // Legend.
        double lx = r.left() + 6;
        const double ly = r.top() + 4;
        for (int k : l.traces) {
            const Trace& tr = traces_[k];
            const QString text = tr.label.isEmpty() ? seriesTag(tr.series) : tr.label;
            const double w = p.fontMetrics().horizontalAdvance(text) + 22;
            if (lx + w > r.right() - 4) break;
            p.fillRect(QRectF(lx - 3, ly, w, 16), QColor(0x17, 0x1b, 0x20, 200));
            p.fillRect(QRectF(lx, ly + 7, 12, 3), tr.color);
            p.setPen(tr.color.lighter(125));
            p.drawText(QRectF(lx + 16, ly, w, 16), Qt::AlignLeft | Qt::AlignVCenter, text);
            lx += w + 4;
        }
        p.setPen(kGrid);
        p.drawRect(r);
    }

    // Markers: T0, abort, the selected problem.
    p.save();
    p.setClipRect(QRectF(area.left(), 0, area.width(), height()));
    for (const Marker& m : markers_) {
        const double px = xToPixel(m.x);
        if (px < area.left() || px > area.right()) continue;
        p.setPen(QPen(m.color, 1.6));
        p.drawLine(QPointF(px, area.top()), QPointF(px, area.bottom()));
        if (m.label.isEmpty()) continue;
        p.setFont(bold);
        const double w = p.fontMetrics().horizontalAdvance(m.label) + 8;
        const QRectF box(px + w + 2 < area.right() ? px + 2 : px - w - 2, area.top() + 2, w, 15);
        p.fillRect(box, m.color.darker(160));
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, m.label);
    }
    p.restore();
    p.setFont(small);

    // Dragged span (right button).
    if (selecting_) {
        const double a = xToPixel(selFrom_), b = mouse_.x();
        p.fillRect(QRectF(std::min(a, b), area.top(), std::fabs(b - a), area.height()), QColor(0x1e, 0x88, 0xe5, 60));
    }

    // The cursor and every value under it.
    if (hover_ && area.contains(mouse_) && !panning_) {
        const double x = pixelToX(mouse_.x());
        p.setPen(QPen(QColor(0xe0, 0xe6, 0xec, 150), 1, Qt::DashLine));
        p.drawLine(QPointF(mouse_.x(), area.top()), QPointF(mouse_.x(), area.bottom()));
        QStringList lines;
        QVector<QColor> colors;
        lines << xLabel(x, 0.001);
        colors << QColor(0xe0, 0xe6, 0xec);
        if (stateLog_ && stateLog_->size()) {
            lines.back() += QStringLiteral("   ") + QString::fromUtf8(stateName(stateLog_->stateAt(x - stateOffset_)));
        }
        for (const Trace& tr : traces_) {
            QString val = QStringLiteral("—");
            if (tr.log && tr.log->size()) {
                const double lt = x - tr.offset;
                if (lt >= tr.log->t.front() && lt <= tr.log->t.back()) {
                    const size_t i = tr.log->indexAt(lt);
                    val = valueText(tr.series, tr.log->v[static_cast<size_t>(tr.series)][i]);
                    if (tr.series < kChannelCount) {
                        const uint8_t st = tr.log->statusAt(tr.series, i);
                        if (st) val += QStringLiteral("  [%1]").arg(QString::fromUtf8(statusText(static_cast<ChannelStatus>(st))));
                    }
                }
            }
            lines << QStringLiteral("%1   %2").arg(tr.label.isEmpty() ? seriesTag(tr.series) : tr.label, val);
            colors << tr.color.lighter(130);
        }
        double w = 0;
        for (const QString& s : lines) w = std::max(w, static_cast<double>(p.fontMetrics().horizontalAdvance(s)));
        w += 20;
        const double h = lines.size() * 16 + 8;
        double bx = mouse_.x() + 14, by = mouse_.y() + 10;
        if (bx + w > width() - 4) bx = mouse_.x() - w - 14;
        if (by + h > height() - 4) by = height() - h - 4;
        p.fillRect(QRectF(bx, by, w, h), QColor(0x26, 0x2c, 0x33, 235));
        p.setPen(kGrid);
        p.drawRect(QRectF(bx, by, w, h));
        for (int i = 0; i < lines.size(); ++i) {
            p.setPen(colors[i]);
            p.setFont(i == 0 ? bold : small);
            p.drawText(QRectF(bx + 10, by + 4 + i * 16, w - 12, 16), Qt::AlignLeft | Qt::AlignVCenter, lines[i]);
        }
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
        emit viewChanged(x0_, x1_);
    }
    update();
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

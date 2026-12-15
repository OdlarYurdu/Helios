#include "XYPlot.h"

#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <algorithm>
#include <cmath>
#include <limits>

#include "../gui/Format.h"
#include "LogData.h"

using namespace helios;

namespace viewer {

namespace {
constexpr double kLeft = 74, kRight = 18, kTop = 16, kBottom = 50;
constexpr int kMaxDots = 40000;  // more are thinned evenly (a 1 kHz burn of 40 s)

double niceStep(double span, int n) {
    if (!(span > 0)) return 1;
    const double raw = span / n;
    const double p = std::pow(10.0, std::floor(std::log10(raw)));
    const double m = raw / p;
    return (m < 1.5 ? 1 : m < 3.5 ? 2 : m < 7.5 ? 5 : 10) * p;
}

QString valueText(int series, double v) {
    if (!std::isfinite(v)) return QStringLiteral("—");
    if (series >= 0 && series < kChannelCount) return fmt::value(series, static_cast<float>(v));
    return QStringLiteral("%1 %2").arg(v, 0, 'f', 2).arg(seriesUnit(series));
}

QString axisTitle(int s) { return QStringLiteral("%1  (%2)").arg(seriesLabel(s), seriesUnit(s)); }

// A colour of its own for every state (the console groups them: START and
// MAINSTAGE share one red, which would make them one cloud here).
QColor dotColor(State s) {
    switch (s) {
        case State::Safe: return QColor(0x43, 0xa0, 0x47);
        case State::Armed: return QColor(0xf9, 0xa8, 0x25);
        case State::Pressurize: return QColor(0xef, 0x6c, 0x00);
        case State::Chilldown: return QColor(0x00, 0x97, 0xa7);
        case State::Ready: return QColor(0x00, 0x89, 0x7b);
        case State::Terminal: return QColor(0x8d, 0x6e, 0x63);
        case State::Ignition: return QColor(0xd8, 0x1b, 0x60);
        case State::Start: return QColor(0xff, 0x8f, 0x00);
        case State::Mainstage: return QColor(0xe5, 0x39, 0x35);
        case State::Shutdown: return QColor(0x8e, 0x24, 0xaa);
        case State::Purge: return QColor(0x39, 0x49, 0xab);
        case State::Safing: return QColor(0x78, 0x90, 0x9c);
        case State::COUNT: break;
    }
    return Qt::gray;
}
}  // namespace

XYPlot::XYPlot(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
}

void XYPlot::invalidate() {
    dirty_ = true;
    update();
}

void XYPlot::setLog(const LogData* log) {
    log_ = log;
    invalidate();
}

void XYPlot::setSeries(int x, int y) {
    x_ = x;
    y_ = y;
    invalidate();
}

void XYPlot::setSpan(double t0, double t1) {
    t0_ = std::min(t0, t1);
    t1_ = std::max(t0, t1);
    invalidate();
}

void XYPlot::setDiagonal(bool on) {
    diagonal_ = on;
    invalidate();
}

void XYPlot::resizeEvent(QResizeEvent* e) {
    dirty_ = true;
    QWidget::resizeEvent(e);
}

QImage XYPlot::render(const QSize& size, double scale, Theme theme) {
    const QSizeF keep = canvas_;
    const QVector<QPointF> keepDots = dots_;
    const QVector<quint32> keepSamples = dotSample_;
    canvas_ = size;
    QImage img(QSize(qRound(size.width() * scale), qRound(size.height() * scale)), QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(scale);
    {
        QPainter p(&img);
        QFont f = font();
        f.setPointSizeF(9);
        drawBase(p, theme == Theme::Print, f);
    }
    canvas_ = keep;
    dots_ = keepDots;
    dotSample_ = keepSamples;
    return img;
}

void XYPlot::paintEvent(QPaintEvent*) {
    canvas_ = size();
    const qreal dpr = devicePixelRatioF();
    const QSize px(qRound(width() * dpr), qRound(height() * dpr));
    if (dirty_ || base_.size() != px) {
        base_ = QPixmap(px);
        base_.setDevicePixelRatio(dpr);
        QPainter bp(&base_);
        drawBase(bp, false, font());
        dirty_ = false;
    }
    QPainter p(this);
    p.drawPixmap(0, 0, base_);
    drawOverlay(p, font());
}

void XYPlot::drawBase(QPainter& p, bool print, const QFont& font) {
    const QColor bg = print ? QColor(Qt::white) : QColor(0x14, 0x18, 0x1d);
    const QColor panel = print ? QColor(0xfa, 0xfb, 0xfc) : QColor(0x19, 0x1e, 0x24);
    const QColor grid = print ? QColor(0xe3, 0xe7, 0xeb) : QColor(0x2a, 0x31, 0x39);
    const QColor frame = print ? QColor(0xb8, 0xc0, 0xc8) : QColor(0x33, 0x3c, 0x46);
    const QColor text = print ? QColor(0x45, 0x4e, 0x57) : QColor(0xa8, 0xb2, 0xbc);
    const QColor title = print ? QColor(0x1b, 0x1f, 0x24) : QColor(0xe6, 0xeb, 0xf0);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(QRectF(QPointF(0, 0), canvas_), bg);
    QFont small = font;
    small.setPointSizeF(font.pointSizeF() * 0.9);
    QFont bold = small;
    bold.setBold(true);
    p.setFont(small);
    const QFontMetricsF fm(small, p.device());
    dots_.clear();
    dotSample_.clear();

    const QRectF r(kLeft, kTop, canvas_.width() - kLeft - kRight, canvas_.height() - kTop - kBottom);
    p.fillRect(r, panel);
    if (!log_ || !log_->size() || x_ < 0 || y_ < 0 || x_ >= kSeriesCount || y_ >= kSeriesCount) {
        p.setPen(text);
        p.drawText(r, Qt::AlignCenter, QStringLiteral("Pick what to plot against what above"));
        return;
    }

    // The samples of the span with both values.
    const auto& vx = log_->v[static_cast<size_t>(x_)];
    const auto& vy = log_->v[static_cast<size_t>(y_)];
    const size_t i0 = log_->indexAt(t0_), i1 = std::min(log_->indexAt(t1_), log_->size() - 1);
    double xlo = 1e300, xhi = -1e300, ylo = 1e300, yhi = -1e300;
    size_t n = 0;
    for (size_t i = i0; i <= i1; ++i) {
        const float a = vx[i], b = vy[i];
        if (!std::isfinite(a) || !std::isfinite(b)) continue;
        xlo = std::min(xlo, static_cast<double>(a));
        xhi = std::max(xhi, static_cast<double>(a));
        ylo = std::min(ylo, static_cast<double>(b));
        yhi = std::max(yhi, static_cast<double>(b));
        ++n;
    }
    if (!n) {
        p.setPen(text);
        p.drawText(r, Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("No sample has both %1 and %2 in this time span.\nZoom the time plot to where both were measured.")
                       .arg(seriesTag(x_), seriesTag(y_)));
        p.setPen(QPen(frame, 0));
        p.drawRect(r);
        return;
    }
    if (diagonal_) {
        xlo = ylo = std::min(xlo, ylo);
        xhi = yhi = std::max(xhi, yhi);
    }
    auto pad = [](double& lo, double& hi) {
        if (hi - lo < 1e-9) {
            const double d = std::max(std::fabs(hi) * 0.1, 0.5);
            lo -= d;
            hi += d;
        } else {
            const double d = (hi - lo) * 0.06;
            lo -= d;
            hi += d;
        }
    };
    pad(xlo, xhi);
    pad(ylo, yhi);
    auto px = [&](double v) { return r.left() + (v - xlo) / (xhi - xlo) * r.width(); };
    auto py = [&](double v) { return r.bottom() - (v - ylo) / (yhi - ylo) * r.height(); };

    // Grid, numbers and axis titles.
    const double xs = niceStep(xhi - xlo, std::max(2, static_cast<int>(r.width() / 90)));
    const double ys = niceStep(yhi - ylo, std::max(2, static_cast<int>(r.height() / 40)));
    // Counted, not summed: a sum of steps drifts off the round numbers.
    const double firstX = std::ceil(xlo / xs) * xs, firstY = std::ceil(ylo / ys) * ys;
    for (int k = 0; k < 1000 && firstX + k * xs <= xhi; ++k) {
        const double v = firstX + k * xs;
        p.setPen(QPen(grid, 0));
        p.drawLine(QPointF(px(v), r.top()), QPointF(px(v), r.bottom()));
        p.setPen(text);
        p.drawText(QRectF(px(v) - 40, r.bottom() + 3, 80, 16), Qt::AlignCenter, QString::number(std::fabs(v) < xs / 1000 ? 0.0 : v, 'g', 5));
    }
    for (int k = 0; k < 1000 && firstY + k * ys <= yhi; ++k) {
        const double v = firstY + k * ys;
        p.setPen(QPen(grid, 0));
        p.drawLine(QPointF(r.left(), py(v)), QPointF(r.right(), py(v)));
        p.setPen(text);
        p.drawText(QRectF(20, py(v) - 8, kLeft - 26, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(std::fabs(v) < ys / 1000 ? 0.0 : v, 'g', 5));
    }
    p.setFont(bold);
    p.setPen(title);
    // The whole title if it fits, else in a smaller font, else the tag and unit.
    auto drawTitle = [&](const QRectF& box, int s) {
        QFont f = bold;
        QString t = axisTitle(s);
        if (QFontMetricsF(f, p.device()).horizontalAdvance(t) > box.width()) {
            f.setPointSizeF(bold.pointSizeF() * 0.88);
            if (QFontMetricsF(f, p.device()).horizontalAdvance(t) > box.width()) {
                f = bold;
                t = QStringLiteral("%1  (%2)").arg(seriesTag(s), seriesUnit(s));
            }
        }
        p.setFont(f);
        p.drawText(box, Qt::AlignCenter, QFontMetricsF(f, p.device()).elidedText(t, Qt::ElideMiddle, box.width()));
    };
    drawTitle(QRectF(r.left(), r.bottom() + 22, r.width(), 18), x_);
    p.save();
    p.translate(10, r.center().y());
    p.rotate(-90);
    drawTitle(QRectF(-r.height() / 2, -8, r.height(), 16), y_);
    p.restore();
    p.setFont(small);

    if (diagonal_) {
        const double a = std::max(xlo, ylo), b = std::min(xhi, yhi);
        p.setPen(QPen(text, 1.2, Qt::DashLine));
        p.drawLine(QPointF(px(a), py(a)), QPointF(px(b), py(b)));
    }

    // The dots, oldest first, in the colour of their state.
    const size_t stride = std::max<size_t>(1, (n + kMaxDots - 1) / kMaxDots);
    const double dot = print ? 1.6 : 2.2;
    bool seen[static_cast<int>(State::COUNT)] = {};
    p.save();
    p.setClipRect(r);
    p.setPen(Qt::NoPen);
    size_t k = 0;
    for (size_t i = i0; i <= i1; ++i) {
        const float a = vx[i], b = vy[i];
        if (!std::isfinite(a) || !std::isfinite(b)) continue;
        if (k++ % stride) continue;
        const int st = log_->state[i] < static_cast<uint8_t>(State::COUNT) ? log_->state[i] : 0;
        seen[st] = true;
        QColor c = dotColor(static_cast<State>(st));
        if (print) c = c.darker(115);
        c.setAlpha(print ? 200 : 170);
        const QPointF q(px(a), py(b));
        p.fillRect(QRectF(q.x() - dot / 2, q.y() - dot / 2, dot, dot), c);
        dots_ << q;
        dotSample_ << static_cast<quint32>(i);
    }
    p.restore();
    p.setPen(QPen(frame, 0));
    p.drawRect(r);

    // The y = x label beside the line, never on it: above and left of a
    // point of the line or below and right of it, where the fewest dots are.
    QRectF yxBox;
    if (diagonal_) {
        const double a = std::max(xlo, ylo), b = std::min(xhi, yhi);
        const QString yx = QStringLiteral("y = x");
        const double w = fm.horizontalAdvance(yx) + 6;
        int fewest = std::numeric_limits<int>::max();
        for (int step = 0; step <= 16; ++step) {
            const int place = step / 2;  // above-left, then below-right of the same place
            const double v = b - (b - a) * (0.08 + 0.05 * place);
            const QRectF c = step % 2 == 0 ? QRectF(px(v) - 4 - w, py(v) - 4 - 15, w, 15) : QRectF(px(v) + 4, py(v) + 4, w, 15);
            if (!r.adjusted(2, 2, -2, -2).contains(c)) continue;
            const int hits = static_cast<int>(std::count_if(dots_.begin(), dots_.end(), [&](const QPointF& q) { return c.contains(q); }));
            if (hits < fewest) {
                fewest = hits;
                yxBox = c;
            }
            if (hits == 0) break;
        }
        if (!yxBox.isNull()) {
            p.fillRect(yxBox, print ? QColor(255, 255, 255, 200) : QColor(0x19, 0x1e, 0x24, 200));
            p.setPen(text);
            p.drawText(yxBox, Qt::AlignCenter, yx);
        }
    }

    // Which colour is which state, and how many samples.
    QStringList names;
    QVector<QColor> colors;
    for (int s = 0; s < static_cast<int>(State::COUNT); ++s)
        if (seen[s]) {
            names << QString::fromUtf8(stateName(static_cast<State>(s)));
            colors << dotColor(static_cast<State>(s));
        }
    double lw = 0;
    for (const QString& s : names) lw = std::max(lw, fm.horizontalAdvance(s));
    const QString count = stride > 1 ? QStringLiteral("%1 samples (every %2th drawn)").arg(n).arg(stride) : QStringLiteral("%1 samples").arg(n);
    lw = std::max(lw + 22, fm.horizontalAdvance(count) + 8);
    // In the corner with the fewest dots.
    const QSizeF bs(lw + 6, names.size() * 16 + 26);
    const QRectF corners[4] = {QRectF(QPointF(r.right() - bs.width() - 8, r.top() + 8), bs), QRectF(QPointF(r.left() + 8, r.top() + 8), bs),
                               QRectF(QPointF(r.right() - bs.width() - 8, r.bottom() - bs.height() - 8), bs),
                               QRectF(QPointF(r.left() + 8, r.bottom() - bs.height() - 8), bs)};
    int hits[4] = {};
    QVector<QPointF> avoid = dots_;
    if (diagonal_)  // and the y = x line with its label
        for (int i = 0; i <= 40; ++i) {
            const double v = std::max(xlo, ylo) + (std::min(xhi, yhi) - std::max(xlo, ylo)) * i / 40.0;
            for (int rep = 0; rep < 50; ++rep) avoid << QPointF(px(v), py(v));
        }
    if (!yxBox.isNull())
        for (int rep = 0; rep < 200; ++rep) avoid << yxBox.center();
    for (const QPointF& q : avoid)
        for (int c = 0; c < 4; ++c)
            if (corners[c].contains(q)) ++hits[c];
    const QRectF box = corners[std::min_element(hits, hits + 4) - hits];
    p.fillRect(box, print ? QColor(255, 255, 255, 230) : QColor(0x14, 0x18, 0x1d, 220));
    for (int i = 0; i < names.size(); ++i) {
        p.fillRect(QRectF(box.left() + 6, box.top() + 7 + i * 16, 10, 10), colors[i]);
        p.setPen(title);
        p.drawText(QRectF(box.left() + 22, box.top() + 4 + i * 16, lw, 16), Qt::AlignLeft | Qt::AlignVCenter, names[i]);
    }
    p.setPen(text);
    p.drawText(QRectF(box.left() + 4, box.bottom() - 20, lw, 16), Qt::AlignLeft | Qt::AlignVCenter, count);
}

void XYPlot::drawOverlay(QPainter& p, const QFont& font) {
    if (!hover_ || dots_.isEmpty() || !log_) return;
    // The nearest dot within 14 px.
    int best = -1;
    double bestD = 14 * 14;
    for (int i = 0; i < dots_.size(); ++i) {
        const double dx = dots_[i].x() - mouse_.x(), dy = dots_[i].y() - mouse_.y();
        const double d = dx * dx + dy * dy;
        if (d < bestD) {
            bestD = d;
            best = i;
        }
    }
    if (best < 0) return;
    const size_t s = dotSample_[best];
    const QPointF q = dots_[best];
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(Qt::white, 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(q, 5, 5);
    QFont small = font;
    small.setPointSizeF(font.pointSizeF() * 0.9);
    QFont bold = small;
    bold.setBold(true);
    const QStringList lines = {
        QStringLiteral("%1   %2").arg(log_->timeText(log_->t[s]), QString::fromUtf8(stateName(static_cast<State>(log_->state[s])))),
        QStringLiteral("%1   %2").arg(seriesTag(x_), valueText(x_, log_->v[static_cast<size_t>(x_)][s])),
        QStringLiteral("%1   %2").arg(seriesTag(y_), valueText(y_, log_->v[static_cast<size_t>(y_)][s])),
    };
    const QFontMetricsF fm(bold, p.device());
    double w = 0;
    for (const QString& l : lines) w = std::max(w, fm.horizontalAdvance(l));
    w += 22;
    const double h = lines.size() * 17 + 10;
    double bx = q.x() + 12, by = q.y() + 12;
    if (bx + w > width() - 4) bx = q.x() - w - 12;
    if (by + h > height() - 4) by = q.y() - h - 12;
    p.setPen(QPen(QColor(0x3d, 0x47, 0x52), 1));
    p.setBrush(QColor(0x20, 0x26, 0x2d, 240));
    p.drawRoundedRect(QRectF(bx, by, w, h), 6, 6);
    for (int i = 0; i < lines.size(); ++i) {
        p.setFont(i == 0 ? bold : small);
        p.setPen(i == 0 ? QColor(0xe6, 0xeb, 0xf0) : QColor(0xb8, 0xc2, 0xcc));
        p.drawText(QRectF(bx + 11, by + 5 + i * 17, w - 14, 17), Qt::AlignLeft | Qt::AlignVCenter, lines[i]);
    }
}

void XYPlot::mouseMoveEvent(QMouseEvent* e) {
    mouse_ = e->position();
    hover_ = true;
    update();
}

void XYPlot::leaveEvent(QEvent*) {
    hover_ = false;
    update();
}

}  // namespace viewer

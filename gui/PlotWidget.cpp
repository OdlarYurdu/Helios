#include "PlotWidget.h"

#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

#include "Format.h"
#include "History.h"
#include "helios/channels.h"

PlotWidget::PlotWidget(const QString& title, const History* history, QWidget* parent)
    : QWidget(parent), title_(title), history_(history) {
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void PlotWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), QColor(0x1b, 0x1f, 0x24));

    const QRectF area(52, 24, width() - 60, height() - 46);
    const QColor grid(0x33, 0x3a, 0x42);
    const QColor text(0xb0, 0xb8, 0xc0);
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);

    // Title
    p.setPen(QColor(0xe0, 0xe6, 0xec));
    QFont bold = font();
    bold.setBold(true);
    p.setFont(bold);
    p.drawText(QRectF(8, 2, width() - 16, 20), Qt::AlignLeft | Qt::AlignVCenter, title_);

    // Grid and y labels
    p.setFont(small);
    const double span = hi_ - lo_;
    auto yOf = [&](double v) { return area.bottom() - (v - lo_) / span * area.height(); };
    for (int i = 0; i <= 4; ++i) {
        const double v = lo_ + span * i / 4.0;
        const double y = yOf(v);
        p.setPen(grid);
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        p.setPen(text);
        p.drawText(QRectF(0, y - 8, area.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(v, 'g', 4));
    }

    // x labels: seconds before now
    const double tNow = history_->newestTime();
    auto xOf = [&](double t) { return area.right() - (tNow - t) / window_ * area.width(); };
    for (int i = 0; i <= 3; ++i) {
        const double back = window_ * i / 3.0;
        const double x = area.right() - back / window_ * area.width();
        p.setPen(grid);
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        p.setPen(text);
        p.drawText(QRectF(x - 30, area.bottom() + 2, 60, 16), Qt::AlignCenter,
                   i == 0 ? QStringLiteral("now") : QStringLiteral("-%1 s").arg(back, 0, 'f', 0));
    }

    // Limits: dashed lines here; their number tags last, where they hide
    // nothing (see below).
    auto limitColor = [](const Line& l) { return l.target ? QColor(0x4d, 0xd0, 0xe1) : QColor(0xff, 0x52, 0x52); };
    for (const Line& l : limits_) {
        if (l.value < lo_ || l.value > hi_) continue;
        const double y = yOf(l.value);
        p.setPen(QPen(limitColor(l), 1.2, Qt::DashLine));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
    }
    QVector<QRectF> taken;  // legend, abort tag and limit tags: no overlaps

    // Abort marker
    if (haveMarker_ && tNow - marker_ <= window_ && marker_ <= tNow) {
        const double x = xOf(marker_);
        p.setPen(QPen(QColor(0xff, 0x52, 0x52), 2));
        p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        QFont b = small;
        b.setBold(true);
        p.setFont(b);
        const double w = p.fontMetrics().horizontalAdvance(markerLabel_) + 8;
        const QRectF box(x - w - 2 > area.left() ? x - w - 2 : x + 2, area.top() + 2, w, 15);
        taken << box;
        p.fillRect(box, QColor(0xb7, 0x1c, 0x1c));
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, markerLabel_);
        p.setFont(small);
    }

    // Series
    p.save();
    p.setClipRect(area);
    const int n = history_->size();
    for (const Series& s : series_) {
        QPolygonF line;
        line.reserve(n);
        p.setPen(QPen(s.color, 1.6));
        for (int i = 0; i < n; ++i) {
            const double t = history_->time(i);
            if (tNow - t > window_) continue;
            const float v = history_->value(s.channel, i);
            if (!std::isfinite(v)) {  // a gap: one NaN point makes Qt fill the whole plot
                p.drawPolyline(line);
                line.clear();
                continue;
            }
            line << QPointF(xOf(t), yOf(v));
        }
        p.drawPolyline(line);
    }
    p.restore();

    // Legend with the newest value. Beside the title if it fits, otherwise
    // in a box inside the plot area.
    p.setFont(small);
    QStringList labels;
    double total = 0;
    for (const Series& s : series_) {
        labels << QStringLiteral("%1  %2").arg(
            QString::fromUtf8(helios::kChannels[s.channel].tag),
            !n       ? QStringLiteral("—")
            : shown_ ? fmt::value(s.channel, shown_[s.channel])
                     : fmt::value(s.channel, history_->value(s.channel, n - 1)));
        total += p.fontMetrics().horizontalAdvance(labels.back()) + 18;
    }
    p.setFont(bold);
    const double titleW = p.fontMetrics().horizontalAdvance(title_) + 24;
    p.setFont(small);
    const bool inside = total > width() - 16 - titleW;
    double x = inside ? area.left() + 6 : area.right() - total;
    double y = inside ? area.top() + 4 : 0;
    for (int k = 0; k < series_.size(); ++k) {
        const double w = p.fontMetrics().horizontalAdvance(labels[k]) + 18;
        if (inside && x + w > area.right() && x > area.left() + 6) {  // wrap to the next row
            x = area.left() + 6;
            y += 18;
        }
        if (inside) {
            p.fillRect(QRectF(x - 4, y, w + 4, 18), QColor(0x1b, 0x1f, 0x24, 220));
            taken << QRectF(x - 4, y, w + 4, 18);
        }
        // Near a limit: amber box; over it: red box (LimitView::Level).
        const uint8_t lv = levels_ ? levels_[series_[k].channel] : 0;
        if (lv) p.fillRect(QRectF(x - 3, y + 1, w + 1, 16), lv == 2 ? QColor(0xb7, 0x1c, 0x1c) : QColor(0x7a, 0x5a, 0x00));
        p.fillRect(QRectF(x, y + 7, 10, 3), series_[k].color);
        p.setPen(lv ? QColor(Qt::white) : series_[k].color.lighter(130));
        p.drawText(QRectF(x + 13, y, w, 18), Qt::AlignLeft | Qt::AlignVCenter, labels[k]);
        x += w;
    }

    p.setPen(grid);
    p.drawRect(area);

    // Limit tags on the left (the newest data is on the right), above the
    // line, else below it, else further right: the first place that is free.
    for (const Line& l : limits_) {
        if (l.value < lo_ || l.value > hi_) continue;
        const double ly = yOf(l.value);
        const double w = p.fontMetrics().horizontalAdvance(l.label) + 8;
        QRectF tag;
        for (double fx : {0.0, 0.3, 0.55}) {
            for (double top : {ly - 15, ly + 1}) {
                const QRectF r(area.left() + 3 + fx * area.width(), top, w, 14);
                if (r.top() < area.top() || r.bottom() > area.bottom()) continue;
                bool free = true;
                for (const QRectF& t : taken) free = free && !t.intersects(r);
                if (free) { tag = r; break; }
            }
            if (!tag.isNull()) break;
        }
        if (tag.isNull()) continue;  // no room: the dashed line alone
        taken << tag;
        p.fillRect(tag, QColor(0x1b, 0x1f, 0x24, 230));
        p.setPen(limitColor(l));
        p.drawText(tag, Qt::AlignCenter, l.label);
    }

    if (!stale_.isEmpty()) {
        p.fillRect(area, QColor(0x15, 0x19, 0x1d, 170));
        QFont b = font();
        b.setBold(true);
        p.setFont(b);
        p.setPen(QColor(0xff, 0x8a, 0x80));
        p.drawText(area, Qt::AlignCenter | Qt::TextWordWrap, stale_);
    }
}

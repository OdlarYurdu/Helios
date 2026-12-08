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

    // Limits (dashed)
    for (const Line& l : limits_) {
        if (l.value < lo_ || l.value > hi_) continue;
        const double y = yOf(l.value);
        p.setPen(QPen(QColor(0xff, 0x52, 0x52), 1.2, Qt::DashLine));
        p.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        p.drawText(QRectF(area.left() + 4, y - 15, area.width(), 14), Qt::AlignLeft, l.label);
    }

    // Series
    p.save();
    p.setClipRect(area);
    const int n = history_->size();
    for (const Series& s : series_) {
        QPolygonF line;
        line.reserve(n);
        for (int i = 0; i < n; ++i) {
            const double t = history_->time(i);
            if (tNow - t > window_) continue;
            line << QPointF(xOf(t), yOf(history_->value(s.channel, i)));
        }
        p.setPen(QPen(s.color, 1.6));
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
            n ? fmt::value(s.channel, history_->value(s.channel, n - 1)) : QStringLiteral("—"));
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
        if (inside) p.fillRect(QRectF(x - 4, y, w + 4, 18), QColor(0x1b, 0x1f, 0x24, 220));
        p.fillRect(QRectF(x, y + 7, 10, 3), series_[k].color);
        p.setPen(series_[k].color.lighter(130));
        p.drawText(QRectF(x + 13, y, w, 18), Qt::AlignLeft | Qt::AlignVCenter, labels[k]);
        x += w;
    }

    p.setPen(grid);
    p.drawRect(area);
}

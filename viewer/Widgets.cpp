#include "Widgets.h"

#include <QEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

#include "../gui/Format.h"
#include "LogData.h"

using namespace helios;

namespace viewer {

QColor seriesColor(int index) {
    static const QColor kPalette[] = {
        QColor(0x4f, 0xc3, 0xf7), QColor(0xff, 0xb7, 0x4d), QColor(0x81, 0xc7, 0x84), QColor(0xf0, 0x62, 0x92),
        QColor(0xba, 0x68, 0xc8), QColor(0xff, 0xf1, 0x76), QColor(0x4d, 0xb6, 0xac), QColor(0xff, 0x8a, 0x65),
        QColor(0x95, 0x75, 0xcd), QColor(0xae, 0xd5, 0x81), QColor(0x90, 0xa4, 0xae), QColor(0xe5, 0x73, 0x73),
    };
    constexpr int n = sizeof kPalette / sizeof kPalette[0];
    return kPalette[((index % n) + n) % n];
}

// ------------------------------------------------------------ ChannelPicker

namespace {
int groupOfSeries(int s) {
    if (s >= kChannelCount) return s == kTvc1Cmd || s == kTvc2Cmd ? 4 : 2;
    switch (kChannels[s].unit) {
        case Unit::Bar:
        case Unit::BarA:
        case Unit::BarRms: return 0;
        case Unit::DegC: return 1;
        case Unit::Krpm:
        case Unit::Lps: return 2;
        case Unit::A:
        case Unit::V: return 3;
        default: return 4;
    }
}
const char* kGroupNames[] = {"Pressures", "Temperatures", "Pump speeds and flows", "Electrical", "Levels, thrust, TVC, other"};
}  // namespace

ChannelPicker::ChannelPicker(QWidget* parent) : QWidget(parent) {
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(4);
    search_ = new QLineEdit;
    search_->setPlaceholderText(QStringLiteral("Search: PT-28, pump, temperature …"));
    search_->setClearButtonEnabled(true);
    tree_ = new QTreeWidget;
    tree_->setHeaderHidden(true);
    tree_->setRootIsDecorated(true);
    tree_->setUniformRowHeights(true);
    tree_->setIconSize(QSize(14, 14));
    l->addWidget(search_);
    l->addWidget(tree_, 1);

    QTreeWidgetItem* groups[5];
    for (int g = 0; g < 5; ++g) {
        groups[g] = new QTreeWidgetItem(tree_, {QString::fromUtf8(kGroupNames[g])});
        groups[g]->setFlags(Qt::ItemIsEnabled);
        QFont f = groups[g]->font(0);
        f.setBold(true);
        groups[g]->setFont(0, f);
    }
    items_.resize(kSeriesCount);
    for (int s = 0; s < kSeriesCount; ++s) {
        auto* it = new QTreeWidgetItem(groups[groupOfSeries(s)]);
        it->setText(0, QStringLiteral("%1   %2").arg(seriesTag(s), seriesName(s)));
        it->setToolTip(0, QStringLiteral("%1 — %2%3").arg(seriesLabel(s), seriesUnit(s),
                                                         s < kChannelCount ? QStringLiteral(", wired to %1 (%2)").arg(QString::fromUtf8(kChannels[s].daq), QString::fromUtf8(busText(kChannels[s].daq)))
                                                                           : QString()));
        it->setData(0, Qt::UserRole, s);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
        it->setCheckState(0, Qt::Unchecked);
        items_[s] = it;
    }
    tree_->expandAll();
    connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int) { itemChanged(it); });
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [](QTreeWidgetItem* it, int) {
        if (it->flags() & Qt::ItemIsUserCheckable) it->setCheckState(0, it->checkState(0) == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    connect(search_, &QLineEdit::textChanged, this, &ChannelPicker::filter);
}

void ChannelPicker::setLog(const LogData* log) {
    for (int s = 0; s < kChannelCount; ++s) {
        const bool nf = log && log->stats.size() == kChannelCount && log->stats[static_cast<size_t>(s)].allNotFitted &&
                        log->stats[static_cast<size_t>(s)].notFitted;
        items_[s]->setForeground(0, nf ? QColor(0x66, 0x70, 0x7a) : QColor(0xe0, 0xe6, 0xec));
        items_[s]->setText(0, QStringLiteral("%1   %2%3").arg(seriesTag(s), seriesName(s), nf ? QStringLiteral("  (not fitted)") : QString()));
    }
}

void ChannelPicker::setChecked(const QVector<int>& series) {
    updating_ = true;
    order_.clear();
    for (QTreeWidgetItem* it : items_) it->setCheckState(0, Qt::Unchecked);
    for (int s : series) {
        if (s < 0 || s >= kSeriesCount || order_.contains(s)) continue;
        items_[s]->setCheckState(0, Qt::Checked);
        order_ << s;
    }
    updating_ = false;
    refreshIcons();
    emit changed();
}

QColor ChannelPicker::color(int series) const {
    const int i = static_cast<int>(order_.indexOf(series));
    return seriesColor(i < 0 ? 0 : i);
}

void ChannelPicker::itemChanged(QTreeWidgetItem* it) {
    if (updating_) return;
    const QVariant d = it->data(0, Qt::UserRole);
    if (!d.isValid()) return;
    const int s = d.toInt();
    if (it->checkState(0) == Qt::Checked) {
        if (!order_.contains(s)) order_ << s;
    } else {
        order_.removeAll(s);
    }
    refreshIcons();
    emit changed();
}

void ChannelPicker::refreshIcons() {
    updating_ = true;
    for (int s = 0; s < kSeriesCount; ++s) {
        const int i = static_cast<int>(order_.indexOf(s));
        QPixmap px(14, 14);
        px.fill(Qt::transparent);
        if (i >= 0) {
            QPainter p(&px);
            p.setRenderHint(QPainter::Antialiasing);
            p.setBrush(seriesColor(i));
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(QRectF(1, 4, 12, 6), 2, 2);
        }
        items_[s]->setIcon(0, QIcon(px));
    }
    updating_ = false;
}

void ChannelPicker::filter(const QString& text) {
    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int g = 0; g < tree_->topLevelItemCount(); ++g) {
        QTreeWidgetItem* group = tree_->topLevelItem(g);
        int shown = 0;
        for (int i = 0; i < group->childCount(); ++i) {
            QTreeWidgetItem* it = group->child(i);
            bool match = true;
            for (const QString& w : words) match = match && it->text(0).contains(w, Qt::CaseInsensitive);
            it->setHidden(!match);
            shown += match;
        }
        group->setHidden(shown == 0);
    }
}

// ------------------------------------------------------------ StateTimeline

StateTimeline::StateTimeline(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
}

void StateTimeline::setLog(const LogData* log) {
    log_ = log;
    update();
}

// Each state gets a box at least minW wide; the rest of the width is shared by
// duration, so a minute of SAFE does not squeeze a 3 s burn to nothing.
QVector<QRectF> StateTimeline::boxes() const {
    QVector<QRectF> out;
    if (!log_ || log_->spans.empty()) return out;
    const int n = static_cast<int>(log_->spans.size());
    const double W = width() - 2, minW = std::min(46.0, W / n);
    double total = 0;
    for (const StateSpan& s : log_->spans) total += std::sqrt(std::max(s.t1 - s.t0, 0.0));
    double x = 1;
    for (const StateSpan& s : log_->spans) {
        const double share = total > 0 ? std::sqrt(std::max(s.t1 - s.t0, 0.0)) / total : 1.0 / n;
        const double w = minW + (W - minW * n) * share;
        out << QRectF(x, 4, w - 2, 30);
        x += w;
    }
    return out;
}

void StateTimeline::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.85);
    QFont bold = small;
    bold.setBold(true);
    if (!log_ || log_->spans.empty()) return;
    const QVector<QRectF> b = boxes();
    for (int i = 0; i < b.size(); ++i) {
        const StateSpan& s = log_->spans[static_cast<size_t>(i)];
        QColor c = fmt::stateColor(s.state);
        p.setBrush(c.darker(115));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(b[i], 4, 4);
        p.setFont(bold);
        p.setPen(Qt::white);
        QString name = QString::fromUtf8(stateName(s.state));
        if (p.fontMetrics().horizontalAdvance(name) > b[i].width() - 6) name = name.left(4);
        p.drawText(b[i], Qt::AlignCenter, name);
        p.setFont(small);
        p.setPen(QColor(0xb0, 0xb8, 0xc0));
        const double d = s.t1 - s.t0;
        const QString len = d < 10 ? QStringLiteral("%1 s").arg(d, 0, 'f', 2) : QStringLiteral("%1 s").arg(d, 0, 'f', 0);
        p.drawText(QRectF(b[i].left(), b[i].bottom() + 2, b[i].width(), 16), Qt::AlignCenter, len);
    }
}

void StateTimeline::mousePressEvent(QMouseEvent* e) {
    const QVector<QRectF> b = boxes();
    for (int i = 0; i < b.size(); ++i) {
        if (!b[i].adjusted(0, 0, 0, 18).contains(e->position())) continue;
        const StateSpan& s = log_->spans[static_cast<size_t>(i)];
        emit spanClicked(s.t0, s.t1);
        return;
    }
}

bool StateTimeline::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip && log_) {
        auto* h = static_cast<QHelpEvent*>(e);
        const QVector<QRectF> b = boxes();
        for (int i = 0; i < b.size(); ++i) {
            if (!b[i].adjusted(0, 0, 0, 18).contains(h->pos())) continue;
            const StateSpan& s = log_->spans[static_cast<size_t>(i)];
            QToolTip::showText(h->globalPos(), QStringLiteral("<b>%1</b><br>%2 → %3 (%4 s)<br><i>click: plot it</i>")
                                                   .arg(QString::fromUtf8(stateName(s.state)), log_->timeText(s.t0), log_->timeText(s.t1))
                                                   .arg(s.t1 - s.t0, 0, 'f', 3),
                               this);
            return true;
        }
        QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}

// --------------------------------------------------------------------- Tile

Tile::Tile(const QString& caption, QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("tile"));
    setStyleSheet(QStringLiteral("QFrame#tile { background:#1a2027; border:1px solid #232b34; border-radius:8px; }"));
    auto* l = new QVBoxLayout(this);
    l->setContentsMargins(14, 10, 14, 10);
    l->setSpacing(2);
    auto* cap = new QLabel(caption.toUpper());
    cap->setStyleSheet(QStringLiteral("color:#7d8894; font-size:11px; font-weight:bold; letter-spacing:1px; background:transparent;"));
    value_ = new QLabel(QStringLiteral("—"));
    value_->setStyleSheet(QStringLiteral("font-size:24px; font-weight:bold;"));
    value_->setTextFormat(Qt::RichText);
    sub_ = new QLabel;
    sub_->setStyleSheet(QStringLiteral("color:#a8b2bc; font-size:12px; background:transparent;"));
    sub_->setWordWrap(true);
    l->addWidget(cap);
    l->addWidget(value_);
    l->addWidget(sub_);
    l->addStretch(1);
}

void Tile::set(const QString& value, const QString& sub, const QColor& accent) {
    value_->setText(value);
    value_->setStyleSheet(QStringLiteral("font-size:25px; font-weight:bold; color:%1; background:transparent;").arg(accent.name()));
    // A stripe in the colour of the number on the left.
    setStyleSheet(QStringLiteral("QFrame#tile { background:#1a2027; border:1px solid #232b34; border-left:3px solid %1; border-radius:8px; }")
                      .arg(accent.name()));
    sub_->setText(sub);
}

}  // namespace viewer

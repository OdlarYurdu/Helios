#include "ChannelModel.h"

#include <QBrush>
#include <QColor>

#include "Format.h"

using namespace helios;

ChannelModel::ChannelModel(QObject* parent) : QAbstractTableModel(parent) {}

void ChannelModel::setTelemetry(const Telemetry& t) {
    t_ = t;
    have_ = true;
    emit dataChanged(index(0, Value), index(kChannelCount - 1, Status));
}

int ChannelModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : kChannelCount; }
int ChannelModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : ColumnCount; }

QVariant ChannelModel::headerData(int section, Qt::Orientation o, int role) const {
    if (o != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case Tag: return QStringLiteral("Tag");
        case Name: return QStringLiteral("Measurement");
        case Value: return QStringLiteral("Value");
        case Status: return QStringLiteral("Status");
        case Range: return QStringLiteral("Range");
        case Daq: return QStringLiteral("Wired to");
        case Bus: return QStringLiteral("Chip / bus");
    }
    return {};
}

QVariant ChannelModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    const int r = index.row();
    const ChannelInfo& c = kChannels[r];
    const bool ok = have_ && t_.status[r] == static_cast<uint8_t>(ChannelStatus::Ok);
    const bool outOfRange = have_ && ok && (t_.value[r] < c.min || t_.value[r] > c.max);

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case Tag: return QString::fromUtf8(c.tag);
            case Name: return QString::fromUtf8(c.name);
            case Value: return have_ ? fmt::value(r, t_.value[r]) : QStringLiteral("—");
            case Status:
                return have_ ? QString::fromUtf8(statusText(static_cast<ChannelStatus>(t_.status[r]))) : QStringLiteral("—");
            case Range:
                return QStringLiteral("%1 … %2 %3").arg(static_cast<double>(c.min)).arg(static_cast<double>(c.max)).arg(QString::fromUtf8(unitText(c.unit)));
            case Daq: return QString::fromUtf8(c.daq);
            case Bus: return QString::fromUtf8(busText(c.daq));
        }
    }
    if (role == Qt::TextAlignmentRole && index.column() == Value) {
        return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
    }
    if (role == Qt::BackgroundRole && have_) {
        if (!ok) return QBrush(QColor(0x5d, 0x1f, 0x1f));
        if (outOfRange) return QBrush(QColor(0x5d, 0x4a, 0x1f));
    }
    if (role == Qt::ToolTipRole) {
        if (outOfRange) return QStringLiteral("Outside the sensor's range");
        const char* role_ = c.role == Role::Monitor ? "Shown and logged only"
                            : c.role == Role::Control ? "Used by the sequencer"
                                                      : "Can stop the test (abort channel)";
        return QString::fromUtf8(role_);
    }
    return {};
}

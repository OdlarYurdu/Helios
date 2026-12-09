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

void ChannelModel::setLimits(const Limits* l) {
    limits_ = l;
    emit dataChanged(index(0, Range), index(kChannelCount - 1, Nominal));
}

void ChannelModel::setStale(bool stale) {
    if (stale == stale_) return;
    stale_ = stale;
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
        case Nominal: return QStringLiteral("Nominal");
        case Daq: return QStringLiteral("Wired to");
        case Bus: return QStringLiteral("Chip / bus");
    }
    return {};
}

QVariant ChannelModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    const int r = index.row();
    const ChannelInfo& c = kChannels[r];
    const ChannelSetup setup = limits_ ? limits_->chan[r] : builtInChannel(static_cast<uint8_t>(r));
    const bool ok = have_ && t_.status[r] == static_cast<uint8_t>(ChannelStatus::Ok);
    const bool outOfRange = have_ && ok && (t_.value[r] < setup.min || t_.value[r] > setup.max);
    const uint8_t nom = have_ && ok && nom_ ? nom_[r] : static_cast<uint8_t>(NomNone);
    const bool offNominal = nom == NomLow || nom == NomHigh;
    auto nominalText = [&]() {
        if (setup.nomStates == 0) return QStringLiteral("—");
        char states[120];
        formatStates(setup.nomStates, states, sizeof states);
        return QStringLiteral("%1 … %2 (%3)")
            .arg(static_cast<double>(setup.nomLow))
            .arg(static_cast<double>(setup.nomHigh))
            .arg(QString::fromUtf8(states));
    };

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case Tag: return QString::fromUtf8(c.tag);
            case Name: return QString::fromUtf8(c.name);
            case Value: return have_ ? fmt::value(r, t_.value[r]) : QStringLiteral("—");
            case Status:
                return have_ ? QString::fromUtf8(statusText(static_cast<ChannelStatus>(t_.status[r]))) : QStringLiteral("—");
            case Range:
                return QStringLiteral("%1 … %2 %3").arg(static_cast<double>(setup.min)).arg(static_cast<double>(setup.max)).arg(QString::fromUtf8(unitText(c.unit)));
            case Nominal: return nominalText();
            case Daq: return QString::fromUtf8(c.daq);
            case Bus: return QString::fromUtf8(busText(c.daq));
        }
    }
    if (role == Qt::TextAlignmentRole && index.column() == Value) {
        return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
    }
    const uint8_t lv = have_ && ok && levels_ ? levels_[r] : 0;
    if (role == Qt::ForegroundRole && stale_ && (index.column() == Value || index.column() == Status)) {
        return QBrush(QColor(0x66, 0x70, 0x7a));
    }
    if (role == Qt::ForegroundRole && offNominal && (index.column() == Value || index.column() == Nominal)) {
        return QBrush(QColor(0xff, 0xd5, 0x4f));
    }
    if (role == Qt::BackgroundRole && have_) {
        if (!ok) return QBrush(QColor(0x5d, 0x1f, 0x1f));
        if (lv == 2) return QBrush(QColor(0x7a, 0x1c, 0x1c));
        if (lv == 1) return QBrush(QColor(0x4a, 0x3a, 0x05));
        if (outOfRange) return QBrush(QColor(0x5d, 0x4a, 0x1f));
    }
    if (role == Qt::ToolTipRole) {
        if (stale_) return QStringLiteral("LINK DOWN: this value is old");
        if (lv == 2) return QStringLiteral("Over its abort limit now");
        if (lv == 1) return QStringLiteral("Close to its abort limit (within 5 % of the sensor range)");
        if (outOfRange) return QStringLiteral("Outside the sensor's range");
        if (offNominal)
            return QStringLiteral("%1 its nominal band %2 in this state: a warning only, no abort")
                .arg(nom == NomLow ? QStringLiteral("Below") : QStringLiteral("Above"), nominalText());
        if (index.column() == Nominal)
            return setup.nomStates ? QStringLiteral("Where the value should be in these states (limits file: nominal.%1). "
                                                    "Outside it for 0.5 s: amber and a log line. Never an abort.")
                                         .arg(QString::fromUtf8(c.tag))
                                   : QStringLiteral("No nominal band for this channel");
        const char* role_ = c.role == Role::Monitor ? "Shown and logged only"
                            : c.role == Role::Control ? "Used by the sequencer"
                                                      : "Can stop the test (abort channel)";
        return QString::fromUtf8(role_);
    }
    return {};
}

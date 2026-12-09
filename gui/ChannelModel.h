// Table of all channels: tag, name, value, status, range, where it lands.
#pragma once

#include <QAbstractTableModel>

#include "helios/protocol.h"

class ChannelModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Tag, Name, Value, Status, Range, Daq, Bus, ColumnCount };

    explicit ChannelModel(QObject* parent = nullptr);
    void setTelemetry(const helios::Telemetry& t);
    // Per channel 0 clear, 1 near a limit, 2 over it (LimitView::Level); may be null.
    void setLevels(const uint8_t* levels) { levels_ = levels; }
    // LINK DOWN: values are old, shown grey.
    void setStale(bool stale);

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    helios::Telemetry t_;
    bool have_ = false;
    bool stale_ = false;
    const uint8_t* levels_ = nullptr;
};

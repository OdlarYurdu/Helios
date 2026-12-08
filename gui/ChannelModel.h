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

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation o, int role) const override;

private:
    helios::Telemetry t_;
    bool have_ = false;
};

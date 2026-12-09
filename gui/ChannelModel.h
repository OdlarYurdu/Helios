// Table of all channels: tag, name, value, status, the redundant group's
// voted value, range (gauge / absolute in the tooltip), nominal band, where
// it lands (chip and signal).
#pragma once

#include <QAbstractTableModel>

#include "helios/limits.h"
#include "helios/protocol.h"

class ChannelModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { Tag, Name, Value, Status, Group, Range, Nominal, Daq, Bus, ColumnCount };

    // Nominal check of one channel (MainWindow keeps it up to date).
    enum Nom : uint8_t { NomNone = 0, NomInside, NomSettling, NomLow, NomHigh };

    explicit ChannelModel(QObject* parent = nullptr);
    void setTelemetry(const helios::Telemetry& t);
    // Per channel 0 clear, 1 near a limit, 2 over it (LimitView::Level); may be null.
    void setLevels(const uint8_t* levels) { levels_ = levels; }
    // The limits in use (ranges and nominal bands); null = not known here:
    // the built-in ranges are shown.
    void setLimits(const helios::Limits* l);
    // Per channel a Nom value (warned: NomLow / NomHigh); may be null.
    void setNominal(const uint8_t* nom) { nom_ = nom; }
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
    const uint8_t* nom_ = nullptr;
    const helios::Limits* limits_ = nullptr;
};

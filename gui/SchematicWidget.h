// Simplified flow diagram of the stand (after helios1diagram.pdf):
// He bottle -> V1 -> regulator -> LOX and fuel tanks -> pumps -> mains ->
// chamber. Valves show green when open, grey when closed.
#pragma once

#include <QWidget>

#include "helios/protocol.h"

class SchematicWidget : public QWidget {
    Q_OBJECT
public:
    explicit SchematicWidget(QWidget* parent = nullptr);
    void setTelemetry(const helios::Telemetry& t);
    void setLinkUp(bool up) { linkUp_ = up; update(); }

    QSize sizeHint() const override { return {560, 520}; }
    QSize minimumSizeHint() const override { return {420, 380}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    helios::Telemetry t_;
    bool have_ = false;
    bool linkUp_ = false;
};

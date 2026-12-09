// Simplified flow diagram of the stand (after helios1diagram.pdf):
// He bottle -> V1 -> regulator -> LOX and fuel tanks -> pumps -> mains ->
// chamber. Valves show green when open, grey when closed.
#pragma once

#include <QString>
#include <QWidget>

#include "helios/protocol.h"

class SchematicWidget : public QWidget {
    Q_OBJECT
public:
    explicit SchematicWidget(QWidget* parent = nullptr);
    void setTelemetry(const helios::Telemetry& t);
    void setLinkUp(bool up) { linkUp_ = up; update(); }
    // "no data for 3.2 s", shown while the link is down.
    void setStaleText(const QString& s) { stale_ = s; update(); }
    // Per channel 0 clear, 1 near a limit, 2 over it (LimitView::Level); may be null.
    void setLevels(const uint8_t* levels) { levels_ = levels; }
    // Sensor(s) that caused the last abort; they blink until acknowledged.
    void setAbortChannels(int a, int b, bool blink) { abortA_ = a; abortB_ = b; blink_ = blink; update(); }

    QSize sizeHint() const override { return {560, 520}; }
    QSize minimumSizeHint() const override { return {360, 340}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    helios::Telemetry t_;
    bool have_ = false;
    bool linkUp_ = false;
    QString stale_;
    const uint8_t* levels_ = nullptr;
    int abortA_ = -1, abortB_ = -1;
    bool blink_ = false;
};

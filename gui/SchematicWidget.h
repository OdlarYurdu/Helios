// Simplified flow diagram of the stand (after helios1diagram.pdf):
// He bottle -> V1 -> regulator -> LOX and fuel tanks -> pumps -> mains ->
// chamber. Valves show green when open, grey when closed.
#pragma once

#include <QString>
#include <QWidget>

#include "helios/protocol.h"
#include "helios/redlines.h"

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
    // Sensor that caused the last abort (with its whole redundant group);
    // it blinks until acknowledged.
    void setAbortChannel(int c, bool blink) { abort_ = c; blink_ = blink; update(); }
    // Vote tolerance for the group values (limits file vote.*).
    void setVoteTolerance(const helios::VoteTolerance& tol) { tol_ = tol; update(); }

    QSize sizeHint() const override { return {560, 520}; }
    QSize minimumSizeHint() const override { return {360, 340}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    // c is the abort channel or in the abort channel's group.
    bool isCulprit(int c) const {
        if (abort_ < 0 || c < 0) return false;
        if (c == abort_) return true;
        const uint8_t g = helios::groupOf(static_cast<uint8_t>(abort_));
        return g != helios::kNoGroup && g == helios::groupOf(static_cast<uint8_t>(c));
    }

    helios::Telemetry t_;
    bool have_ = false;
    bool linkUp_ = false;
    QString stale_;
    const uint8_t* levels_ = nullptr;
    int abort_ = -1;
    helios::VoteTolerance tol_;
    bool blink_ = false;
};

// Big red box under the header after an abort: what stopped the test,
// which sensor, its value against the limit, and when. Its border blinks
// until the operator presses "Got it"; the short form stays in the header.
#pragma once

#include <QDateTime>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

#include "helios/protocol.h"

struct AbortInfo {
    helios::AbortReason reason = helios::AbortReason::None;
    uint8_t channel = helios::kNoChannel;
    QString valueText;          // "1.07 bar(a)" in the first telemetry after the abort
    QString limit;              // "below 18.2 bar(a) for 20 ms", or why it is not known; empty: none
    helios::State before = helios::State::Safe;  // state the abort came from
    helios::State after = helios::State::Safe;   // SHUTDOWN (hot) or SAFING (cold)
    qint32 tMs = 0;
    bool countdown = false;     // tMs is meaningful (count or burn running)
    QDateTime wall;
};

class AbortPanel : public QFrame {
    Q_OBJECT
public:
    explicit AbortPanel(QWidget* parent = nullptr);
    void showAbort(const AbortInfo& a);
    void clear();  // new ARM: the abort is history
    bool acknowledged() const { return acked_; }

signals:
    void acknowledgedNow();

private:
    void setBorder(bool bright);

    QLabel* title_;
    QLabel* sensor_;
    QLabel* when_;
    QPushButton* ack_;
    QTimer blink_;
    bool bright_ = false;
    bool acked_ = true;
};

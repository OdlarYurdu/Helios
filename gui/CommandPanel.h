// Right-hand panel: commands with two-step confirm, the go/no-go list,
// hardware switches (read only) and manual valve checkout.
#pragma once

#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "helios/limits.h"
#include "helios/propellant.h"
#include "helios/protocol.h"

// Every two-click confirm in the panel: the second click counts only from
// kConfirmMinMs to kConfirmMaxMs after the first. A faster second click (a
// double click, a hand that hits the mouse twice) is ignored.
constexpr int kConfirmMinMs = 500;
constexpr int kConfirmMaxMs = 3000;

// A button that needs two clicks, the second 0.5 .. 3 s after the first.
// The first click turns it amber and asks "Confirm?".
class ConfirmButton : public QPushButton {
    Q_OBJECT
public:
    ConfirmButton(const QString& text, const QString& color, QWidget* parent = nullptr);
    void reset();

signals:
    void confirmed();

private:
    void clickedOnce();
    QString text_;
    QString color_;
    bool armed_ = false;
    QTimer timeout_;
    QElapsedTimer armedAt_;
};

class CommandPanel : public QWidget {
    Q_OBJECT
public:
    explicit CommandPanel(QWidget* parent = nullptr);
    void setTelemetry(const helios::Telemetry& t);
    void setLinkUp(bool up);
    // Replay of a recorded test: every button off, ABORT too (there is no
    // PCU to send to). Cannot be undone: a replay window stays one.
    void setReplay();
    // The limits the PCU uses (nullptr = not known here): for the burn-time
    // warning (tank.* and burn.* keys, LT-06 / LT-09 limits).
    void setLimits(const helios::Limits* l);

signals:
    void command(helios::Cmd cmd, quint32 arg);
    // Something worth a line in the event log (e.g. a warning overridden).
    void note(const QString& text);

private:
    void updateEnabled();
    void updateHint();
    void updateBurnWarning();
    void resetSetStage();
    // Empty if the burn time fits the propellant (or it cannot be told).
    QString burnProblem(int stageSeconds) const;
    int selectedStage() const;
    QWidget* buildChecks();
    QWidget* buildSwitches();
    QWidget* buildManual();

    helios::Telemetry t_;
    bool have_ = false;
    bool linkUp_ = false;
    bool replay_ = false;

    QComboBox* stage_ = nullptr;
    QPushButton* setStage_ = nullptr;
    ConfirmButton* arm_ = nullptr;
    ConfirmButton* pressurize_ = nullptr;
    ConfirmButton* fire_ = nullptr;
    QPushButton* hold_ = nullptr;
    ConfirmButton* safe_ = nullptr;
    QPushButton* abort_ = nullptr;
    QLabel* hint_ = nullptr;  // why the next step's button is grey, or what the PCU waits for
    QLabel* burn_ = nullptr;  // propellant for about N s (amber if the burn time does not fit)
    bool setArmed_ = false;   // Set clicked once with a burn-time warning: next click sends
    QTimer setTimeout_;
    const helios::Limits* limits_ = nullptr;

    QVector<QLabel*> checkLabels_;
    QVector<quint16> checkBits_;
    QVector<QLabel*> switchLabels_;
    QVector<QPushButton*> manual_;
    QWidget* manualBox_ = nullptr;
    // Valve check-out: ON needs a second click on the same button within 3 s.
    QPushButton* manualAsk_ = nullptr;
    QLabel* manualHint_ = nullptr;
    QTimer manualTimeout_;
    QElapsedTimer manualAskAt_;
    QElapsedTimer setArmedAt_;
    void askManualConfirm(QPushButton* b);
    void cancelManualConfirm();
};

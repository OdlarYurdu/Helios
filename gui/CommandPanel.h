// Right-hand panel: commands with two-step confirm, the go/no-go list,
// hardware switches, manual valve checkout and (simulator only) switch and
// fault controls.
#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include "helios/protocol.h"

// A button that needs two clicks within 3 s. The first click turns it
// amber and asks "Confirm?".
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
};

class CommandPanel : public QWidget {
    Q_OBJECT
public:
    explicit CommandPanel(QWidget* parent = nullptr);
    void setTelemetry(const helios::Telemetry& t);
    void setLinkUp(bool up);

signals:
    void command(helios::Cmd cmd, quint32 arg);

private:
    void updateEnabled();
    void updateHint();
    QWidget* buildChecks();
    QWidget* buildSwitches();
    QWidget* buildManual();
    QWidget* buildSim();

    helios::Telemetry t_;
    bool have_ = false;
    bool linkUp_ = false;

    QComboBox* stage_ = nullptr;
    QPushButton* setStage_ = nullptr;
    ConfirmButton* arm_ = nullptr;
    ConfirmButton* pressurize_ = nullptr;
    ConfirmButton* fire_ = nullptr;
    QPushButton* hold_ = nullptr;
    ConfirmButton* safe_ = nullptr;
    QPushButton* abort_ = nullptr;
    QLabel* hint_ = nullptr;  // why the next step's button is grey, or what the PCU waits for

    QVector<QLabel*> checkLabels_;
    QVector<quint16> checkBits_;
    QVector<QLabel*> switchLabels_;
    QVector<QPushButton*> manual_;
    QWidget* manualBox_ = nullptr;
    QWidget* simBox_ = nullptr;
    QVector<QCheckBox*> simSwitches_;
    QVector<QCheckBox*> simFaults_;
};

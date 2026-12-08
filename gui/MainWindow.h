#pragma once

#include <QElapsedTimer>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QTimer>
#include <QVector>

#include "ChannelModel.h"
#include "History.h"
#include "Recorder.h"
#include "helios/protocol.h"

class Link;
class SchematicWidget;
class PlotWidget;
class CommandPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(Link* link, const QString& recordDir, QWidget* parent = nullptr);

private:
    QWidget* buildHeader();
    QWidget* buildPlots();
    QWidget* buildRedlineTable();
    static QString limitsText(const helios::Telemetry& t);
    void onTelemetry(const helios::Telemetry& t, quint32 pcuMs);
    void onEvent(const helios::Event& e, quint32 pcuMs);
    void onAck(const helios::Ack& a);
    void onLink(bool up);
    void sendCommand(helios::Cmd cmd, quint32 arg);
    void log(const QString& text, const QString& color = QStringLiteral("#d0d6dc"));
    void refreshHeader();

    Link* link_;
    History history_;
    ChannelModel channels_;
    Recorder recorder_;
    QElapsedTimer clock_;
    QTimer repaint_;

    helios::Telemetry last_;
    bool have_ = false;

    SchematicWidget* schematic_ = nullptr;
    CommandPanel* panel_ = nullptr;
    QVector<PlotWidget*> plots_;
    QPlainTextEdit* log_ = nullptr;

    QLabel* state_ = nullptr;
    QLabel* clockLabel_ = nullptr;
    QLabel* abort_ = nullptr;
    QLabel* linkLabel_ = nullptr;
    QLabel* sim_ = nullptr;
    QLabel* rec_ = nullptr;
    QLabel* warn_ = nullptr;
    QLabel* limits_ = nullptr;  // limits file and SD card state
};

#pragma once

#include <QComboBox>
#include <QElapsedTimer>
#include <QLabel>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVector>
#include <deque>

#include "AbortPanel.h"
#include "ChannelModel.h"
#include "History.h"
#include "LimitView.h"
#include "Recorder.h"
#include "helios/protocol.h"

class Link;
class Replay;
class QLabel;
class QPushButton;
class QSlider;
class SchematicWidget;
class PlotWidget;
class CommandPanel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // Live: link set, replay null. Replay of a recorded test: replay set,
    // link null (no socket, nothing is sent, nothing recorded).
    MainWindow(Link* link, Replay* replay, const QString& recordDir, const LimitView& limits, QWidget* parent = nullptr);

private:
    // Event log severity: what the filter keeps.
    enum Level { Info = 0, Command = 1, Warning = 2, Error = 3, Abort = 4 };

    QWidget* buildHeader();
    QWidget* buildPlots();
    QWidget* buildRedlineTable();
    void fillRedlineTable(const helios::Limits* l);
    void checkActuators(const helios::Telemetry& t, bool first);
    uint16_t actProblems(const helios::Telemetry& t) const;
    QWidget* buildLog();
    QString limitsText(const helios::Telemetry& t) const;
    void onTelemetry(const helios::Telemetry& t, quint32 pcuMs);
    void onEvent(const helios::Event& e, quint32 pcuMs);
    void onAck(const helios::Ack& a);
    void onLink(bool up);
    void sendCommand(helios::Cmd cmd, quint32 arg);
    void log(const QString& text, const QString& color = QStringLiteral("#d0d6dc"), Level level = Info);
    void appendLogLine(const QString& html);
    void rebuildLog();
    void refreshHeader();
    void updateLimitLines(const helios::Limits* l);
    // Nominal bands (console only): amber value and a log line once a value
    // has been outside its band for kNominalWarnMs.
    void checkNominal(const helios::Telemetry& t, const helios::Limits* l);
    void newAbort(const helios::Telemetry& t, helios::State before, double now);
    void clearAbort();
    // Live: ms since the console started. Replay: the log time shown now.
    qint64 nowMs() const;
    QWidget* buildReplayBar();
    void updateReplayBar();
    // Replay starts again from the beginning: forget everything shown.
    void resetView();

    Link* link_;
    Replay* replay_;
    QPushButton* playButton_ = nullptr;
    QSlider* replaySlider_ = nullptr;
    QLabel* replayTime_ = nullptr;
    LimitView limitView_;
    History history_;
    ChannelModel channels_;
    Recorder recorder_;
    QTimer recFlush_;
    QWidget* recPage_ = nullptr;
    QLabel* recInfo_ = nullptr;
    QTableWidget* recFiles_ = nullptr;
    QWidget* buildRecording();
    void updateRecording();
    void refreshRecordingFiles();
    void checkDiskSpace();
    bool lowDisk_ = false;
    // About 50 rows a second of ~800 bytes: what an hour of recording takes.
    static constexpr double kRecordBytesPerHour = 145e6;
    QElapsedTimer clock_;
    QTimer repaint_;
    // Numbers, tables, schematic and lamps: at most kDisplayMs apart (5 per
    // second), so noisy readings stay readable and the 78-row table does not
    // load the console 50 times a second. A change of state, abort, checks,
    // switches, outputs or flags is shown at once. Abort detection, limit
    // colours, warnings, plots and the recording still take every packet.
    static constexpr int kDisplayMs = 200;
    QTimer display_;
    bool displayDirty_ = false;
    void pushDisplay();
    // Each number shown is the mean of the healthy readings since the last
    // redraw (about 10 packets): sensor noise averages out, a real change
    // still shows within 200 ms. The plots and the recording keep every raw value.
    double sum_[helios::kChannelCount] = {};
    uint16_t count_[helios::kChannelCount] = {};
    // Dead band: the number shown moves only once the mean is a whole
    // display step (fmt::step) away from it, so the last digit does not
    // wander with the noise. A sensor coming back healthy shows at once.
    float shownValue_[helios::kChannelCount] = {};
    bool shownValid_[helios::kChannelCount] = {};
    // Every number as last pushed to the screen, for the plot legends.
    float legend_[helios::kChannelCount] = {};

    helios::Telemetry last_;
    bool have_ = false;
    const helios::Limits* known_ = nullptr;  // limits the PCU uses, if known here
    bool knownSet_ = false;
    uint8_t levels_[helios::kChannelCount] = {};  // LimitView::Level per channel
    uint8_t nom_[helios::kChannelCount] = {};     // ChannelModel::Nom per channel
    qint64 nomOutSinceMs_[helios::kChannelCount] = {};  // 0 = inside (clock_ ms + 1)
    qint64 stateSinceMs_ = 0;
    helios::State nomState_ = helios::State::Safe;
    bool nomStateSet_ = false;
    QStringList offNominal_;  // tags, for the header

    // Abort shown in the panel, the plots and the schematic.
    bool abortShown_ = false;
    bool abortEventSeen_ = false;
    helios::State abortEventState_ = helios::State::Safe;

    SchematicWidget* schematic_ = nullptr;
    CommandPanel* panel_ = nullptr;
    AbortPanel* abortPanel_ = nullptr;
    QVector<PlotWidget*> plots_;
    PlotWidget* coldPlot_ = nullptr;

    struct LogLine {
        QString html;
        Level level;
    };
    std::deque<LogLine> logLines_;
    QPlainTextEdit* log_ = nullptr;
    QComboBox* logFilter_ = nullptr;
    QWidget* logPage_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    int unread_ = 0;  // warnings and errors logged while another tab was open

    QLabel* state_ = nullptr;
    QLabel* clockLabel_ = nullptr;
    QLabel* abort_ = nullptr;
    QLabel* linkLabel_ = nullptr;
    QLabel* rec_ = nullptr;
    QLabel* warn_ = nullptr;
    QLabel* limits_ = nullptr;  // limits file and SD card state
    QLabel* act_ = nullptr;     // actuator problems (act:: bits, VESC fault codes)
    QLabel* redlineNote_ = nullptr;
    QTableWidget* redlineTable_ = nullptr;

    // Actuators: a VESC is unpowered while its contactor is open, so
    // "offline" only counts once the contactor has been closed a while.
    qint64 contactorOnSince_[2] = {-1, -1};
    uint16_t actShown_ = 0;  // problems already logged
    uint8_t vescFaultShown_[2] = {0, 0};
    QString lastBypass_;
};

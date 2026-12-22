#include "MainWindow.h"

#include <algorithm>
#include <cmath>
#include <iterator>

#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QUrl>
#include <QTimeZone>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QFileInfo>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSlider>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QVBoxLayout>

#include "AbortPanel.h"
#include "CommandPanel.h"
#include "Format.h"
#include "Link.h"
#include "PlotWidget.h"
#include "Replay.h"
#include "SchematicWidget.h"
#include "helios/io.h"
#include "helios/limits.h"
#include "helios/redlines.h"

using namespace helios;

MainWindow::MainWindow(Link* link, Replay* replay, const QString& recordDir, const LimitView& limits, QWidget* parent)
    : QMainWindow(parent), link_(link), replay_(replay), limitView_(limits), recorder_(recordDir) {
    setWindowTitle(replay_ ? QStringLiteral("HELIOS 1 — REPLAY — %1").arg(QFileInfo(replay_->path()).fileName())
                           : QStringLiteral("HELIOS 1 — Ground Station"));
    clock_.start();

    schematic_ = new SchematicWidget;
    schematic_->setLevels(levels_);
    channels_.setLevels(levels_);
    channels_.setNominal(nom_);
    panel_ = new CommandPanel;
    if (replay_) panel_->setReplay();
    if (replay_) schematic_->setLinkUp(true);  // no link to lose: the values are the log's
    abortPanel_ = new AbortPanel;
    connect(abortPanel_, &AbortPanel::acknowledgedNow, this, [this] {
        const int a = last_.abortChannel < kChannelCount ? last_.abortChannel : -1;
        schematic_->setAbortChannel(a, false);  // steady red until the next ARM
        log(QStringLiteral("Abort acknowledged by the operator"), QStringLiteral("#8a949e"), Command);
    });

    // Centre: schematic + plots on top, tables and log below.
    auto* top = new QSplitter(Qt::Horizontal);
    top->addWidget(schematic_);
    top->addWidget(buildPlots());
    top->setStretchFactor(0, 1);
    top->setStretchFactor(1, 1);
    top->setSizes({600, 640});

    auto* tabs = new QTabWidget;
    tabs_ = tabs;
    auto* table = new QTableView;
    table->setModel(&channels_);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(20);
    table->horizontalHeader()->setSectionResizeMode(ChannelModel::Name, QHeaderView::Stretch);
    table->setColumnWidth(ChannelModel::Tag, 80);
    table->setColumnWidth(ChannelModel::Value, 110);
    table->setColumnWidth(ChannelModel::Status, 90);
    table->setColumnWidth(ChannelModel::Range, 140);
    table->setAlternatingRowColors(true);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    tabs->addTab(buildLog(), QStringLiteral("Event log"));
    connect(tabs, &QTabWidget::currentChanged, this, [this](int i) {
        if (tabs_->widget(i) == recPage_) refreshRecordingFiles();
        if (tabs_->widget(i) != logPage_) return;
        unread_ = 0;
        tabs_->setTabText(0, QStringLiteral("Event log"));
        tabs_->tabBar()->setTabTextColor(0, QColor());
    });
    tabs->addTab(table, QStringLiteral("All channels (%1)").arg(kChannelCount));
    tabs->addTab(buildRedlineTable(), QStringLiteral("Abort limits"));
    tabs->addTab(buildRecording(), QStringLiteral("Recording"));

    auto* centre = new QSplitter(Qt::Vertical);
    centre->addWidget(top);
    centre->addWidget(tabs);
    centre->setStretchFactor(0, 3);
    centre->setStretchFactor(1, 1);
    centre->setSizes({620, 340});  // the log shows ~18 lines; drag the handle to change it

    auto* body = new QWidget;
    auto* bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->addWidget(centre, 1);
    bodyLayout->addWidget(panel_);

    auto* root = new QWidget;
    auto* rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(4, 4, 4, 4);
    rootLayout->addWidget(buildHeader());
    if (replay_) rootLayout->addWidget(buildReplayBar());
    rootLayout->addWidget(abortPanel_);
    rootLayout->addWidget(body, 1);
    setCentralWidget(root);

    auto onLimits = [this](const Limits& l) {
        const bool firstTime = !limitView_.havePcu();
        limitView_.setFromPcu(l);
        knownSet_ = false;  // same storage, new values: redraw on the next packet
        if (firstTime) {
            log(QStringLiteral("Limits received from the PCU: %1 version %2, CRC %3")
                    .arg(l.info.source == LimitsSource::File ? QStringLiteral("file") : QStringLiteral("built-in"))
                    .arg(l.info.version)
                    .arg(QString::number(l.info.crc, 16).toUpper().rightJustified(8, QLatin1Char('0'))),
                QStringLiteral("#80cbc4"));
        }
        const QString bypass = LimitView::bypassText(l);
        if (!bypass.isEmpty() && (firstTime || bypass != lastBypass_)) {
            log(QStringLiteral("BYPASS in the PCU's limits file: abort limit OFF for %1 (sensor not fitted)").arg(bypass),
                QStringLiteral("#ffb74d"), Warning);
        }
        lastBypass_ = bypass;
    };
    connect(panel_, &CommandPanel::note, this, [this](const QString& text) { log(text, QStringLiteral("#ffd54f"), Warning); });
    if (link_) {
        auto* where = new QLabel(QStringLiteral("PCU at %1   ·   recording every packet to %2")
                                     .arg(link_->pcuText(), QDir::toNativeSeparators(recorder_.directory())));
        statusBar()->addPermanentWidget(where, 1);
        connect(link_, &Link::telemetryReceived, this, &MainWindow::onTelemetry);
        connect(link_, &Link::eventReceived, this, &MainWindow::onEvent);
        connect(link_, &Link::ackReceived, this, &MainWindow::onAck);
        connect(link_, &Link::linkChanged, this, &MainWindow::onLink);
        connect(link_, &Link::commandUnanswered, this, [this](Cmd c, quint32) {
            log(QStringLiteral("No answer from the PCU to %1").arg(cmdName(c)), QStringLiteral("#ff8a80"), Error);
        });
        connect(panel_, &CommandPanel::command, this, &MainWindow::sendCommand);
        connect(link_, &Link::limitsReceived, this, onLimits);
        connect(link_, &Link::pcuRestarted, this, [this](quint32 before, quint32 now) {
            log(QStringLiteral("The PCU RESTARTED: its time since boot went back from %1 s to %2 s (power dip, "
                               "crash or reset). A restart switches every output off in hardware: a running test "
                               "stopped without the controlled shutdown, and the state shown now is the new boot's. "
                               "Check the PCU's power and its SD log (a new file) before going on.")
                    .arg(before / 1000.0, 0, 'f', 1)
                    .arg(now / 1000.0, 0, 'f', 1),
                QStringLiteral("#ff8a80"), Error);
        });
        connect(link_, &Link::foreignSender, this, [this](const QString& from) {
            log(QStringLiteral("Packets from %1 dropped: this console listens only to its PCU, %2. Is a simulator or "
                               "another stand running?")
                    .arg(from, link_->pcuText()),
                QStringLiteral("#ffd54f"), Warning);
        });
        connect(link_, &Link::versionMismatch, this, [this](int v) {
            log(QStringLiteral("The PCU speaks protocol v%1, this ground station v%2: its packets are ignored. "
                               "Flash the PCU and install the ground station from the same release.")
                    .arg(v)
                    .arg(kProtocolVersion),
                QStringLiteral("#ff8a80"), Error);
        });
    } else {
        // Replay: the same screens, fed from the file. No command connection
        // at all: the panel's buttons are off and there is no socket.
        statusBar()->showMessage(QStringLiteral("REPLAY of %1   ·   %2").arg(replay_->path(), replay_->summary()));
        connect(replay_, &Replay::telemetryReceived, this, &MainWindow::onTelemetry);
        connect(replay_, &Replay::eventReceived, this, &MainWindow::onEvent);
        connect(replay_, &Replay::limitsReceived, this, onLimits);
        connect(replay_, &Replay::commandLogged, this, [this](const QString& text, bool accepted) {
            log(text, accepted ? QStringLiteral("#90caf9") : QStringLiteral("#ffd54f"), accepted ? Command : Warning);
        });
        connect(replay_, &Replay::pcuText, this, [this](const QString& text) { log(text, QStringLiteral("#b0b8c0")); });
        connect(replay_, &Replay::rewound, this, &MainWindow::resetView);
        connect(replay_, &Replay::positionChanged, this, [this] { updateReplayBar(); });
        connect(replay_, &Replay::playingChanged, this, [this] { updateReplayBar(); });
    }

    repaint_.setInterval(40);  // 25 fps
    connect(&repaint_, &QTimer::timeout, this, [this] {
        if (link_) link_->guiAlive();  // the heartbeat stops if this window hangs
        for (PlotWidget* p : plots_) p->update();
        refreshHeader();
    });
    repaint_.start();

    display_.setInterval(kDisplayMs);
    connect(&display_, &QTimer::timeout, this, [this] {
        if (displayDirty_) pushDisplay();
    });
    display_.start();

    // The recording reaches the disk at least once a second, packets or not;
    // the Recording tab shows how it goes.
    recFlush_.setInterval(1000);
    connect(&recFlush_, &QTimer::timeout, this, [this] {
        if (!replay_) {
            const Recorder::Change c = recorder_.sync();  // to the disk itself, and catch a write that failed
            if (!c.error.isEmpty()) log(QStringLiteral("CANNOT RECORD: %1").arg(c.error), QStringLiteral("#ff8a80"), Error);
            checkDiskSpace();
        }
        updateRecording();
        if (tabs_ && tabs_->currentWidget() == recPage_) refreshRecordingFiles();  // sizes grow while it writes
    });
    recFlush_.start();

    if (link_) log(QStringLiteral("Ground station started. Waiting for the PCU at %1.").arg(link_->pcuText()));
    else log(QStringLiteral("REPLAY: %1 (%2). Nothing is sent to any PCU.").arg(replay_->path(), replay_->summary()),
             QStringLiteral("#80cbc4"));
    refreshHeader();
}

qint64 MainWindow::nowMs() const { return replay_ ? replay_->positionMs() : clock_.elapsed(); }

namespace {
QString logSeconds(qint64 ms) { return QStringLiteral("%1 s").arg(static_cast<double>(ms) / 1000.0, 0, 'f', 3); }
}  // namespace

QWidget* MainWindow::buildReplayBar() {
    auto* w = new QWidget;
    w->setStyleSheet(QStringLiteral("QWidget#replayBar { background:#263238; border-radius:4px; }"));
    w->setObjectName(QStringLiteral("replayBar"));
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(6, 3, 6, 3);
    auto* tag = new QLabel(QStringLiteral("<b style='color:#80cbc4'>REPLAY</b>"));
    tag->setToolTip(replay_->summary());
    l->addWidget(tag);

    auto* start = new QPushButton(QStringLiteral("⏮"));
    start->setToolTip(QStringLiteral("Back to the start of the log"));
    connect(start, &QPushButton::clicked, replay_, [this] { replay_->seek(0); });
    l->addWidget(start);
    playButton_ = new QPushButton;
    playButton_->setMinimumWidth(80);
    connect(playButton_, &QPushButton::clicked, replay_, [this] { replay_->playing() ? replay_->pause() : replay_->play(); });
    l->addWidget(playButton_);
    auto* space = new QShortcut(QKeySequence(Qt::Key_Space), this);
    connect(space, &QShortcut::activated, playButton_, &QPushButton::click);

    auto* speed = new QComboBox;
    for (double x : {0.25, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0}) speed->addItem(QStringLiteral("%1×").arg(x), x);
    speed->setCurrentIndex(2);
    speed->setToolTip(QStringLiteral("Playing speed"));
    connect(speed, &QComboBox::currentIndexChanged, replay_, [this, speed](int i) { replay_->setSpeed(speed->itemData(i).toDouble()); });
    l->addWidget(speed);

    replaySlider_ = new QSlider(Qt::Horizontal);
    replaySlider_->setRange(0, static_cast<int>(replay_->durationMs()));
    replaySlider_->setPageStep(5000);
    // Dragging moves only the handle; the jump happens on release (a jump
    // back replays the log from its start).
    connect(replaySlider_, &QSlider::sliderReleased, replay_, [this] { replay_->seek(replaySlider_->value()); });
    connect(replaySlider_, &QSlider::valueChanged, replay_, [this](int v) {
        if (!replaySlider_->isSliderDown()) replay_->seek(v);
    });
    l->addWidget(replaySlider_, 1);
    replayTime_ = new QLabel;
    replayTime_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    l->addWidget(replayTime_);

    if (replay_->t0Ms() >= 0) {
        auto* t0 = new QPushButton(QStringLiteral("T0 − 10 s"));
        t0->setToolTip(QStringLiteral("Jump to 10 s before the first START (T0)"));
        connect(t0, &QPushButton::clicked, replay_, [this] { replay_->seek(replay_->t0Ms() - 10000); });
        l->addWidget(t0);
    }
    if (replay_->abortMs() >= 0) {
        auto* ab = new QPushButton(QStringLiteral("Abort − 5 s"));
        ab->setStyleSheet(QStringLiteral("color:#ff8a80;"));
        ab->setToolTip(QStringLiteral("Jump to 5 s before the first abort"));
        connect(ab, &QPushButton::clicked, replay_, [this] { replay_->seek(replay_->abortMs() - 5000); });
        l->addWidget(ab);
    }
    updateReplayBar();
    return w;
}

void MainWindow::updateReplayBar() {
    if (!replay_ || !playButton_) return;
    playButton_->setText(replay_->playing() ? QStringLiteral("⏸ Pause") : QStringLiteral("▶ Play"));
    {
        const QSignalBlocker block(replaySlider_);
        if (!replaySlider_->isSliderDown()) replaySlider_->setValue(static_cast<int>(replay_->positionMs()));
    }
    replayTime_->setText(QStringLiteral("%1 / %2").arg(logSeconds(replay_->positionMs()), logSeconds(replay_->durationMs())));
}

void MainWindow::resetView() {
    history_.clear();
    last_ = Telemetry{};
    have_ = false;
    known_ = nullptr;
    knownSet_ = false;
    limitView_.clearPcu();
    for (int c = 0; c < kChannelCount; ++c) {
        levels_[c] = 0;
        nom_[c] = 0;
        nomOutSinceMs_[c] = 0;
        sum_[c] = 0;
        count_[c] = 0;
        shownValid_[c] = false;
    }
    nomStateSet_ = false;
    offNominal_.clear();
    abortEventSeen_ = false;
    clearAbort();
    contactorOnSince_[0] = contactorOnSince_[1] = -1;
    actShown_ = 0;
    vescFaultShown_[0] = vescFaultShown_[1] = 0;
    lastBypass_.clear();
    logLines_.clear();
    log_->clear();
    unread_ = 0;
    tabs_->setTabText(0, QStringLiteral("Event log"));
    tabs_->tabBar()->setTabTextColor(0, QColor());
    log(QStringLiteral("REPLAY from the start of %1").arg(QFileInfo(replay_->path()).fileName()), QStringLiteral("#80cbc4"));
}

QWidget* MainWindow::buildHeader() {
    auto* w = new QWidget;
    w->setStyleSheet(QStringLiteral("QLabel { font-size:15px; }"));
    auto* l = new QHBoxLayout(w);
    l->setContentsMargins(4, 2, 4, 2);

    state_ = new QLabel;
    state_->setMinimumWidth(240);
    state_->setAlignment(Qt::AlignCenter);
    clockLabel_ = new QLabel;
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSize(20);
    mono.setBold(true);
    clockLabel_->setFont(mono);
    clockLabel_->setMinimumWidth(200);
    abort_ = new QLabel;
    abort_->setStyleSheet(QStringLiteral("color:#ff8a80; font-weight:bold;"));
    abort_->setWordWrap(true);
    warn_ = new QLabel;
    warn_->setStyleSheet(QStringLiteral("color:#ffd54f;"));
    rec_ = new QLabel;
    linkLabel_ = new QLabel;

    l->addWidget(state_);
    l->addWidget(clockLabel_);
    l->addWidget(abort_, 1);
    limits_ = new QLabel;
    limits_->setTextFormat(Qt::RichText);
    l->addWidget(limits_);
    act_ = new QLabel;
    act_->setTextFormat(Qt::RichText);
    l->addWidget(act_);
    l->addWidget(warn_);
    l->addWidget(rec_);
    l->addWidget(linkLabel_);
    return w;
}

QWidget* MainWindow::buildPlots() {
    auto* w = new QWidget;
    auto* g = new QGridLayout(w);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(4);
    const QColor red(0xef, 0x53, 0x50), orange(0xff, 0xa7, 0x26), blue(0x4f, 0xc3, 0xf7), cyan(0x80, 0xde, 0xea),
        amber(0xff, 0xd5, 0x4f), yellow(0xff, 0xee, 0x58), green(0x81, 0xc7, 0x84);

    // Limit lines come from the limits the PCU uses (updateLimitLines).
    auto add = [&](PlotWidget* p, int row, int col) {
        p->setLevels(levels_);
        p->setShown(legend_);
        plots_.push_back(p);
        g->addWidget(p, row, col);
    };

    auto* pc = new PlotWidget(QStringLiteral("Chamber pressure"), &history_);
    pc->addSeries(ch::PT28, red);
    pc->addSeries(ch::PT29_1, orange);
    pc->addSeries(ch::PT29_2, yellow);
    pc->setRange(0, 30);
    add(pc, 0, 0);

    auto* tanks = new PlotWidget(QStringLiteral("Tank pressure"), &history_);
    tanks->addSeries(ch::PT04, blue);
    tanks->addSeries(ch::PT07_1, amber);
    tanks->addSeries(ch::PT07_2, yellow);
    tanks->setRange(0, 6);
    add(tanks, 0, 1);

    auto* speed = new PlotWidget(QStringLiteral("Pump speed"), &history_);
    speed->addSeries(ch::ST12_1, blue);
    speed->addSeries(ch::ST12_2, cyan);
    speed->addSeries(ch::ST19_1, amber);
    speed->addSeries(ch::ST19_2, yellow);
    speed->setRange(0, 35);  // set point 26 krpm, overspeed limit 30
    add(speed, 1, 0);

    auto* outlet = new PlotWidget(QStringLiteral("Pump outlet pressure"), &history_);
    outlet->addSeries(ch::PT13, blue);
    outlet->addSeries(ch::PT20_1, amber);
    outlet->addSeries(ch::PT20_2, yellow);
    outlet->setRange(0, 40);
    add(outlet, 1, 1);

    auto* thrust = new PlotWidget(QStringLiteral("Thrust"), &history_);
    thrust->addSeries(ch::WT34, green);
    thrust->setRange(0, 3);
    add(thrust, 2, 0);

    auto* cold = new PlotWidget(QStringLiteral("LOX pump inlet temperature"), &history_);
    cold->addSeries(ch::TT10_1, blue);
    cold->addSeries(ch::TT10_2, cyan);
    cold->setRange(-200, 40);
    add(cold, 2, 1);
    coldPlot_ = cold;

    return w;
}

// Header text: which limits the PCU uses, and the SD card.
QString MainWindow::limitsText(const Telemetry& t) const {
    const QString sd = (t.flags & flag::SdOk) ? QStringLiteral("<span style='color:#43a047'>SD ✓</span>")
                                              : QStringLiteral("<span style='color:#ffd54f'>SD ✗ no log</span>");
    if (!(t.flags & flag::LimitsOk)) {
        const auto e = static_cast<LimitsError>(t.limitsError);
        const QString why = QString::fromUtf8(limitsErrorText(e < LimitsError::COUNT ? e : LimitsError::COUNT));
        const QString line = t.limitsLine ? QStringLiteral(", line %1").arg(t.limitsLine) : QString();
        return QStringLiteral("<span style='color:#ff8a80; font-weight:bold;'>⛔ LIMITS: %1%2 — ARM refused</span>  %3")
            .arg(why.toHtmlEscaped(), line, sd);
    }
    // A limit switched off by the file: always in sight while it is so.
    QString bypass;
    if (t.flags & flag::LimitBypass) {
        const QString which = known_ ? LimitView::bypassShort(*known_) : QStringLiteral("?");
        bypass = QStringLiteral(" <span style='background:#e65100; color:white; font-weight:bold;'>"
                                "&nbsp;BYPASS %1&nbsp;</span>")
                     .arg(which.toHtmlEscaped());
    }
    if (t.limitsSource == static_cast<uint8_t>(LimitsSource::BuiltIn)) {
        return QStringLiteral("<span style='color:#b0b8c0'>Limits: built-in</span>%1  %2").arg(bypass, sd);
    }
    // The values of an unknown file are not shown anywhere (no limit lines,
    // no near-limit colours): say so instead of guessing. Since protocol v4
    // the PCU sends them within a second of the link coming up.
    if (!known_ && replay_ && replay_->kind() == Replay::Kind::ConsoleCsv) {
        return QStringLiteral("<span style='color:#b0b8c0'>Limits: not in a console recording (--limits FILE shows them)</span>%1  %2")
            .arg(bypass, sd);
    }
    const QString unknown = known_ ? QString()
                                   : QStringLiteral(" <span style='color:#ffd54f'>· values not received yet</span>");
    return QStringLiteral("<span style='color:#b0b8c0'>Limits: file v%1 · CRC %2</span>%3%4  %5")
        .arg(t.limitsVersion)
        .arg(QString::number(t.limitsCrc, 16).toUpper().rightJustified(8, QLatin1Char('0')), unknown, bypass, sd);
}

QWidget* MainWindow::buildLog() {
    logPage_ = new QWidget;
    auto* v = new QVBoxLayout(logPage_);
    v->setContentsMargins(2, 2, 2, 2);
    v->setSpacing(2);
    auto* bar = new QHBoxLayout;
    bar->addWidget(new QLabel(QStringLiteral("Show:")));
    logFilter_ = new QComboBox;
    logFilter_->addItem(QStringLiteral("Everything"), Info);
    logFilter_->addItem(QStringLiteral("Warnings and errors"), Warning);
    logFilter_->addItem(QStringLiteral("Errors and aborts only"), Error);
    connect(logFilter_, &QComboBox::currentIndexChanged, this, [this] { rebuildLog(); });
    bar->addWidget(logFilter_);
    auto* key = new QLabel(QStringLiteral("<span style='color:#ff8a80'>■</span> error  "
                                          "<span style='color:#ffd54f'>■</span> warning  "
                                          "<span style='color:#90caf9'>■</span> command"));
    bar->addWidget(key);
    bar->addStretch(1);
    v->addLayout(bar);
    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setMaximumBlockCount(5000);
    log_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    v->addWidget(log_, 1);
    return logPage_;
}

// ------------------------------------------------------------ Recording --

// Free space where the recordings go: a warning when it gets low (once,
// and again after it was fine), checked every second.
void MainWindow::checkDiskSpace() {
    const qint64 free = recorder_.freeBytes();
    if (free < 0) return;
    const bool low = free < Recorder::kLowDiskBytes;
    if (low && !lowDisk_) {
        log(QStringLiteral("Disk almost full: %1 GB left in %2, about %3 hours of recording. Free space or move the "
                           "recordings now: when the disk is full the console cannot record.")
                .arg(static_cast<double>(free) / 1e9, 0, 'f', 2)
                .arg(QDir::toNativeSeparators(recorder_.directory()))
                .arg(static_cast<double>(free) / kRecordBytesPerHour, 0, 'f', 1),
            QStringLiteral("#ffd54f"), Warning);
    }
    lowDisk_ = low;
}

QWidget* MainWindow::buildRecording() {
    // Two columns: what is recorded where (scrolls when the pane is low),
    // and the files with their buttons, the full height of the pane.
    auto* split = new QSplitter(Qt::Horizontal);
    recPage_ = split;
    recInfo_ = new QLabel;
    recInfo_->setTextFormat(Qt::RichText);
    recInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    recInfo_->setWordWrap(true);
    recInfo_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    recInfo_->setContentsMargins(6, 4, 6, 4);
    auto* scroll = new QScrollArea;
    scroll->setWidget(recInfo_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    split->addWidget(scroll);

    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    auto* open = new QPushButton(QStringLiteral("Open the recordings folder"));
    open->setEnabled(!replay_);
    connect(open, &QPushButton::clicked, this, [this] {
        QDir().mkpath(recorder_.directory());
        QDesktopServices::openUrl(QUrl::fromLocalFile(recorder_.directory()));
    });
    auto* refresh = new QPushButton(QStringLiteral("Refresh the list"));
    connect(refresh, &QPushButton::clicked, this, &MainWindow::refreshRecordingFiles);
    row->addWidget(open);
    row->addWidget(refresh);
    row->addStretch(1);
    v->addLayout(row);

    recFiles_ = new QTableWidget(0, 3);
    recFiles_->setHorizontalHeaderLabels({QStringLiteral("File (double-click opens it)"), QStringLiteral("Size"),
                                          QStringLiteral("Last written")});
    recFiles_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    recFiles_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    recFiles_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    recFiles_->verticalHeader()->setDefaultSectionSize(20);
    recFiles_->verticalHeader()->setVisible(false);
    recFiles_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    recFiles_->setSelectionBehavior(QAbstractItemView::SelectRows);
    connect(recFiles_, &QTableWidget::cellDoubleClicked, this, [this](int r, int) {
        const QString path = QDir(recorder_.directory()).filePath(recFiles_->item(r, 0)->text());
        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    });
    v->addWidget(recFiles_, 1);
    split->addWidget(w);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    split->setSizes({740, 480});
    refreshRecordingFiles();
    updateRecording();
    return split;
}

void MainWindow::updateRecording() {
    if (!recInfo_) return;
    const QString grey = QStringLiteral("#8a949e");
    auto line = [](const QString& k, const QString& val) {
        return QStringLiteral("<tr><td style='color:#8a949e; padding-right:12px'>%1</td><td>%2</td></tr>").arg(k, val);
    };
    QString html;
    if (replay_) {
        html = QStringLiteral("<b>REPLAY</b>: nothing is recorded. The file played back is %1.")
                   .arg(QDir::toNativeSeparators(replay_->path()).toHtmlEscaped());
    } else {
        html += QStringLiteral("<b>This computer</b>: every telemetry packet from the PCU (50 a second, all %1 channels, "
                               "state, valves, switches) goes to a CSV file, SAFE included.<table>")
                    .arg(kChannelCount);
        if (recorder_.isRecording()) {
            const qint64 sec = (nowMs() - recorder_.startedMs()) / 1000;  // the console's clock, not the PC clock
            const qint64 quiet = nowMs() - recorder_.lastRowMs();
            html += line(QStringLiteral("Now writing"),
                         QStringLiteral("<span style='color:#ef5350'>●</span> <b>%1</b> (%2 file)")
                             .arg(QDir::toNativeSeparators(recorder_.fileName()).toHtmlEscaped(),
                                  recorder_.kind() == Recorder::Kind::Test ? QStringLiteral("TEST") : QStringLiteral("SAFE")));
            html += line(QStringLiteral("So far"),
                         QStringLiteral("%1 rows · %2 MB · started %3 · %4 min %5 s")
                             .arg(recorder_.rows())
                             .arg(static_cast<double>(recorder_.bytes()) / 1e6, 0, 'f', 1)
                             .arg(QDateTime::fromMSecsSinceEpoch(recorder_.startedWallMs()).toString(QStringLiteral("HH:mm:ss")))
                             .arg(sec / 60)
                             .arg(sec % 60));
            if (recorder_.rows() > 0 && quiet > 1000) {
                html += line(QStringLiteral("Gap"),
                             QStringLiteral("<span style='color:#ffd54f'>no packet for %1 s: the link is down, the file waits "
                                            "for it (the row times show the gap)</span>")
                                 .arg(quiet / 1000));
            }
        } else if (!recorder_.lastError().isEmpty()) {
            html += line(QStringLiteral("Now writing"),
                         QStringLiteral("<span style='color:#ff8a80'><b>NOTHING — %1</b> (a new file is tried every %2 s)</span>")
                             .arg(recorder_.lastError().toHtmlEscaped())
                             .arg(Recorder::kRetryMs / 1000));
        } else {
            html += line(QStringLiteral("Now writing"),
                         QStringLiteral("<span style='color:%1'>nothing yet: the first packet from the PCU opens the file</span>").arg(grey));
        }
        html += line(QStringLiteral("Event log"),
                     recorder_.eventsFileName().isEmpty() ? QStringLiteral("—")
                                                          : QDir::toNativeSeparators(recorder_.eventsFileName()).toHtmlEscaped());
        html += line(QStringLiteral("Folder"), QDir::toNativeSeparators(recorder_.directory()).toHtmlEscaped());
        const qint64 free = recorder_.freeBytes();
        if (free >= 0) {
            const double hours = static_cast<double>(free) / kRecordBytesPerHour;
            html += line(QStringLiteral("Free space"),
                         QStringLiteral("<span style='color:%1'>%2 GB, about %3 hours of recording</span>")
                             .arg(free < Recorder::kLowDiskBytes ? QStringLiteral("#ff8a80") : QStringLiteral("#d0d6dc"))
                             .arg(static_cast<double>(free) / 1e9, 0, 'f', 1)
                             .arg(hours < 100 ? QString::number(hours, 'f', 1) : QString::number(qRound64(hours))));
        }
        html += line(QStringLiteral("New file"),
                     QStringLiteral("when the stand leaves SAFE (a TEST file, kept until 10 s after SAFE again, so the end "
                                    "of an abort is in it); in SAFE one file an hour. Never overwrites a file. On the disk "
                                    "itself every second, so a crash or a power cut loses at most the last second."));
        html += QStringLiteral("</table>");
    }
    // The PCU's own log, on its SD card.
    const bool sd = have_ && (last_.flags & flag::SdOk);
    html += QStringLiteral("<br><b>PCU SD card</b> (on the stand): %1<table>")
                .arg(!have_ ? QStringLiteral("<span style='color:#8a949e'>no telemetry yet</span>")
                     : sd   ? QStringLiteral("<span style='color:#43a047'>● writing</span>")
                            : QStringLiteral("<span style='color:#ff8a80'>● NOT WRITING</span>"));
    html += line(QStringLiteral("Rate"), QStringLiteral("1000 rows a second outside SAFE (and 10 s after), 50 a second in SAFE"));
    html += line(QStringLiteral("Files"), QStringLiteral("LOG0001.H1L, LOG0002.H1L … on the card"));
    html += line(QStringLiteral("Read it"),
                 QStringLiteral("helios1-logdecode LOGnnnn.H1L (to CSV), or this console: helios1-ground --replay LOGnnnn.H1L"));
    html += QStringLiteral("</table>");
    recInfo_->setText(html);
}

void MainWindow::refreshRecordingFiles() {
    if (!recFiles_) return;
    const QFileInfoList files =
        QDir(recorder_.directory())
            .entryInfoList({QStringLiteral("helios1_*.csv"), QStringLiteral("helios1_*.txt")}, QDir::Files, QDir::Time);
    const int n = static_cast<int>(std::min<qsizetype>(files.size(), 200));
    recFiles_->setRowCount(n);
    for (int r = 0; r < n; ++r) {
        const QFileInfo& f = files[r];
        recFiles_->setItem(r, 0, new QTableWidgetItem(f.fileName()));
        auto* size = new QTableWidgetItem(QStringLiteral("%1 MB").arg(static_cast<double>(f.size()) / 1e6, 0, 'f', 1));
        size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        recFiles_->setItem(r, 1, size);
        recFiles_->setItem(r, 2, new QTableWidgetItem(f.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    }
}

QWidget* MainWindow::buildRedlineTable() {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(4, 4, 4, 4);
    redlineNote_ = new QLabel;
    redlineNote_->setWordWrap(true);
    redlineNote_->setStyleSheet(QStringLiteral("color:#b0b8c0;"));
    v->addWidget(redlineNote_);
    redlineTable_ = new QTableWidget(0, 5);
    redlineTable_->setHorizontalHeaderLabels({QStringLiteral("Sensor"), QStringLiteral("Stops the test when"),
                                              QStringLiteral("Active in"), QStringLiteral("For at least"),
                                              QStringLiteral("Number from")});
    redlineTable_->verticalHeader()->setVisible(false);
    redlineTable_->verticalHeader()->setDefaultSectionSize(20);
    redlineTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    redlineTable_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    v->addWidget(redlineTable_);
    fillRedlineTable(nullptr);
    return box;
}

// The limits the PCU uses, or the built-in ones (marked so) if those are
// not known here.
void MainWindow::fillRedlineTable(const Limits* l) {
    static const Limits builtIn = builtInLimits();
    const Limits& use = l ? *l : builtIn;
    if (!l) {
        redlineNote_->setText(QStringLiteral(
            "Built-in values: the PCU's own are not known here yet. The PCU uses the limits file on its SD card "
            "(helios1-limits.txt, see docs/LIMITS.md) and sends its values within a second of the link coming up."));
    } else {
        redlineNote_->setText(QStringLiteral("The values the PCU uses: %1. \"?\" after a limit on the plots marks a "
                                             "placeholder number. BYPASS = switched off in the limits file (sensor not fitted).")
                                  .arg(use.info.source == LimitsSource::File
                                           ? QStringLiteral("limits file version %1, CRC %2")
                                                 .arg(use.info.version)
                                                 .arg(QString::number(use.info.crc, 16).toUpper().rightJustified(8, QLatin1Char('0')))
                                           : QStringLiteral("built-in")));
    }
    auto* t = redlineTable_;
    t->setRowCount(use.redlineCount);
    for (int row = 0; row < use.redlineCount; ++row) {
        const Redline& r = use.redlines[row];
        QString sensor = QString::fromUtf8(redlineTag(r));
        const uint8_t g = groupOf(r.channel);
        if (g != kNoGroup) {
            QStringList m;
            for (uint8_t k = 0; k < kGroups[g].count; ++k) m << QString::fromUtf8(kChannels[kGroups[g].member[k]].tag);
            sensor += QStringLiteral(" (%1 of %2)").arg(kGroups[g].count == 3 ? QStringLiteral("median") : QStringLiteral("vote"),
                                                       m.join(QStringLiteral(", ")));
        }
        const QString unit = QString::fromUtf8(unitText(kChannels[r.channel].unit));
        QString when;
        if (r.low > -kNoLimit) when = QStringLiteral("below %1 %2").arg(static_cast<double>(r.low)).arg(unit);
        if (r.high < kNoLimit) when += (when.isEmpty() ? QString() : QStringLiteral(" or ")) +
                                       QStringLiteral("above %1 %2").arg(static_cast<double>(r.high)).arg(unit);
        if (r.bypassed) when = QStringLiteral("BYPASS: never (limit off, sensor not fitted)");
        QStringList states;
        for (int s = 0; s < static_cast<int>(State::COUNT); ++s) {
            if (r.states & stateBit(static_cast<State>(s))) states << QString::fromUtf8(stateName(static_cast<State>(s)));
        }
        const int all = static_cast<int>(State::COUNT);
        const bool notSafe = !(r.states & stateBit(State::Safe));
        const QString active = states.size() == all                   ? QStringLiteral("always")
                               : (notSafe && states.size() == all - 1) ? QStringLiteral("not SAFE")
                                                                      : states.join(QStringLiteral(", "));
        const QString ownerName = QString::fromUtf8(r.owner ? r.owner : "");
        auto* owner = new QTableWidgetItem(r.placeholder ? QStringLiteral("PLACEHOLDER — owed by %1").arg(ownerName)
                                                         : QStringLiteral("Set — %1").arg(ownerName));
        if (r.placeholder) owner->setForeground(QColor(0xff, 0xd5, 0x4f));
        auto* whenItem = new QTableWidgetItem(when);
        if (r.bypassed) whenItem->setForeground(QColor(0xff, 0xb7, 0x4d));
        t->setItem(row, 0, new QTableWidgetItem(sensor));
        t->setItem(row, 1, whenItem);
        t->setItem(row, 2, new QTableWidgetItem(active));
        t->setItem(row, 3, new QTableWidgetItem(QStringLiteral("%1 ms").arg(r.persistMs)));
        t->setItem(row, 4, owner);
    }
    t->resizeColumnsToContents();
}

// Actuator problems worth showing: every act:: bit, except "VESC offline"
// while its contactor is open or closed less than 2 s (the VESC is
// unpowered or still booting then).
uint16_t MainWindow::actProblems(const Telemetry& t) const {
    uint16_t bits = t.actHealth;
    const qint64 now = nowMs();
    const uint16_t offline[2] = {act::Vesc1Offline, act::Vesc2Offline};
    for (int i = 0; i < 2; ++i) {
        if (contactorOnSince_[i] < 0 || now - contactorOnSince_[i] < 2000) bits &= static_cast<uint16_t>(~offline[i]);
    }
    return bits;
}

void MainWindow::checkActuators(const Telemetry& t, bool first) {
    const qint64 now = nowMs();
    const uint8_t k[2] = {out::K1_CONTACTOR, out::K2_CONTACTOR};
    for (int i = 0; i < 2; ++i) {
        const bool on = t.outputs & bit(k[i]);
        if (!on) contactorOnSince_[i] = -1;
        else if (contactorOnSince_[i] < 0) contactorOnSince_[i] = now;
    }
    const uint16_t bits = actProblems(t);
    auto describe = [&](uint16_t b) {
        QString s = QString::fromUtf8(actuatorBitText(b));
        if (b == act::Vesc1Fault) s += QStringLiteral(": ") + QString::fromUtf8(vescFaultText(t.vescFault[0]));
        if (b == act::Vesc2Fault) s += QStringLiteral(": ") + QString::fromUtf8(vescFaultText(t.vescFault[1]));
        return s;
    };
    // A log line for each problem that appears (or a VESC fault code that changes).
    for (int b = 0; b < act::kBits; ++b) {
        const uint16_t m = static_cast<uint16_t>(1u << b);
        const bool faultChanged = (m == act::Vesc1Fault && t.vescFault[0] != vescFaultShown_[0]) ||
                                  (m == act::Vesc2Fault && t.vescFault[1] != vescFaultShown_[1]);
        if ((bits & m) && (!(actShown_ & m) || faultChanged) && !first) {
            const bool vesc = m == act::Vesc1Fault || m == act::Vesc2Fault || m == act::Vesc1Offline || m == act::Vesc2Offline;
            const bool stage = m == act::OutputsLost || m == act::WdtLatched;
            log(QStringLiteral("Actuator: %1 (%2)")
                    .arg(describe(m), vesc    ? QStringLiteral("blocks FIRE; from the count on the PCU aborts on it")
                                      : stage ? QStringLiteral("every output is off: the PCU aborts a running test")
                                              : QStringLiteral("report only, the PCU does not abort on it")),
                QStringLiteral("#ffd54f"), Warning);
        }
        if (!(bits & m) && (actShown_ & m)) log(QStringLiteral("Actuator OK again: %1").arg(QString::fromUtf8(actuatorBitText(m))));
    }
    actShown_ = bits;
    vescFaultShown_[0] = t.vescFault[0];
    vescFaultShown_[1] = t.vescFault[1];

    if (!bits) {
        act_->setText(QString());  // QLabel::setText does nothing when the text is the same; clear() always repaints
        act_->setToolTip(QString());
        return;
    }
    QStringList all;
    for (int b = 0; b < act::kBits; ++b)
        if (bits & (1u << b)) all << describe(static_cast<uint16_t>(1u << b));
    // Short in the header, everything in the tooltip and the log.
    QString first1;
    for (int b = 0; b < act::kBits && first1.isEmpty(); ++b) {
        const uint16_t m = static_cast<uint16_t>(1u << b);
        if (!(bits & m)) continue;
        if (m == act::Vesc1Fault || m == act::Vesc2Fault)
            first1 = QStringLiteral("VESC %1: %2").arg(m == act::Vesc1Fault ? 1 : 2)
                         .arg(QString::fromUtf8(vescFaultText(t.vescFault[m == act::Vesc1Fault ? 0 : 1])));
        else
            first1 = all.first();
    }
    if (all.size() > 1) first1 += QStringLiteral(" (+%1)").arg(all.size() - 1);
    act_->setText(QStringLiteral("<span style='color:#ffd54f'>⚠ %1</span>").arg(first1.toHtmlEscaped()));
    act_->setToolTip(QStringLiteral("Actuator health from the PCU:\n") + all.join(QLatin1Char('\n')));
}

void MainWindow::onTelemetry(const Telemetry& t, quint32 pcuMs) {
    const bool first = !have_;
    const Telemetry last = last_;
    last_ = t;
    have_ = true;
    const double now = static_cast<double>(nowMs()) / 1000.0;
    history_.add(now, t.value);

    // Limits the PCU uses (if known here) -> limit lines and near-limit colours.
    const Limits* l = limitView_.active(t);
    if (!knownSet_ || l != known_) {
        known_ = l;
        knownSet_ = true;
        updateLimitLines(l);
        fillRedlineTable(l);
        panel_->setLimits(l);
        channels_.setLimits(l);
        schematic_->setVoteTolerance(l ? voteToleranceOf(*l) : VoteTolerance{});
    }
    checkActuators(t, first);
    // The PCU stopped hearing our heartbeat while its telemetry still comes in.
    if (!replay_ && !first && (last.flags & flag::LinkAlive) != (t.flags & flag::LinkAlive)) {
        if (t.flags & flag::LinkAlive) log(QStringLiteral("The PCU hears our heartbeat again."), QStringLiteral("#a5d6a7"), Info);
        else log(QStringLiteral("The PCU hears no heartbeat from this console (telemetry still arrives): it aborts a "
                                "running test by itself after link.heartbeat_timeout_ms."),
                 QStringLiteral("#ffb74d"), Warning);
    }
    // The PCU's SD log stopped: before ignition the PCU aborts by itself
    // (SdLogLost); from IGNITION on the burn goes on and this console's CSV is
    // the only record.
    if (!first && (last.flags & flag::SdOk) && !(t.flags & flag::SdOk)) {
        const bool burning = t.state >= State::Ignition && t.state <= State::Purge;
        log(burning ? QStringLiteral("SD card log STOPPED on the PCU during the burn: the burn goes on; this console's "
                                     "recording (50 Hz) is now the only record.")
                    : QStringLiteral("SD card log stopped on the PCU."),
            QStringLiteral("#ffd54f"), Warning);
    }
    if ((t.flags & flag::ContactorStuck) && (first || !(last.flags & flag::ContactorStuck)))
        log(QStringLiteral("A battery contactor (K1/K2) reads closed although the PCU holds it open: welded, or its aux "
                           "contact is stuck. The pump controller may have battery voltage. ARM is refused. Disconnect the "
                           "battery before anyone goes near the pumps."),
            QStringLiteral("#ff8a80"), Error);
    for (int c = 0; c < kChannelCount; ++c) levels_[c] = l ? LimitView::level(*l, t, c) : 0;
    checkNominal(t, l);

    // A new abort: the reason appears (it is cleared by the next ARM). Not on
    // the first packet: that abort is older than this ground station.
    if (!first && t.abortReason != AbortReason::None && last.abortReason == AbortReason::None) newAbort(t, last.state, now);
    if (abortShown_ && t.abortReason == AbortReason::None) clearAbort();

    // The display: discrete changes at once, readings at most 5 times a second,
    // each the mean of the healthy readings since the last redraw.
    for (int c = 0; c < kChannelCount; ++c) {
        if (t.status[c] != static_cast<uint8_t>(ChannelStatus::Ok) || !std::isfinite(t.value[c])) continue;
        sum_[c] += static_cast<double>(t.value[c]);
        ++count_[c];
    }
    displayDirty_ = true;
    if (first || t.state != last.state || t.abortReason != last.abortReason || t.checks != last.checks ||
        t.inputs != last.inputs || t.outputs != last.outputs || t.flags != last.flags || t.actHealth != last.actHealth)
        pushDisplay();

    // Every packet goes to a file, SAFE included (see Recorder.h for when a
    // new file starts). Not in a replay: the file is the record.
    if (replay_) return;
    const Recorder::Change c = recorder_.write(QDateTime::currentMSecsSinceEpoch(), now, pcuMs, t);
    if (!c.saved.isEmpty()) log(QStringLiteral("Recording saved: %1").arg(c.saved), QStringLiteral("#80cbc4"));
    if (!c.opened.isEmpty()) {
        log(QStringLiteral("Recording %1 to %2")
                .arg(recorder_.kind() == Recorder::Kind::Test ? QStringLiteral("the TEST") : QStringLiteral("SAFE"),
                     c.opened),
            QStringLiteral("#80cbc4"));
        refreshRecordingFiles();
    }
    if (!c.error.isEmpty()) log(QStringLiteral("CANNOT RECORD: %1").arg(c.error), QStringLiteral("#ff8a80"), Error);
}

void MainWindow::checkNominal(const Telemetry& t, const Limits* l) {
    const qint64 now = nowMs();
    if (!nomStateSet_ || t.state != nomState_) {
        nomState_ = t.state;
        nomStateSet_ = true;
        stateSinceMs_ = now;
    }
    const bool settled = now - stateSinceMs_ >= static_cast<qint64>(kNominalSettleMs);
    offNominal_.clear();
    for (int c = 0; c < kChannelCount; ++c) {
        const uint8_t was = nom_[c];
        uint8_t next = ChannelModel::NomNone;
        const bool warnedBefore = was == ChannelModel::NomLow || was == ChannelModel::NomHigh;
        if (l && nominalActive(l->chan[c], t.state) && t.status[c] == static_cast<uint8_t>(ChannelStatus::Ok) &&
            std::isfinite(t.value[c])) {
            const ChannelSetup& cs = l->chan[c];
            const bool low = t.value[c] < cs.nomLow;
            const bool high = t.value[c] > cs.nomHigh;
            if (!settled) {
                next = ChannelModel::NomSettling;
                nomOutSinceMs_[c] = 0;
            } else if (!low && !high) {
                next = ChannelModel::NomInside;
                nomOutSinceMs_[c] = 0;
            } else {
                if (nomOutSinceMs_[c] == 0) nomOutSinceMs_[c] = now + 1;
                if (now + 1 - nomOutSinceMs_[c] >= static_cast<qint64>(kNominalWarnMs))
                    next = low ? ChannelModel::NomLow : ChannelModel::NomHigh;
                else
                    next = warnedBefore ? was : static_cast<uint8_t>(ChannelModel::NomInside);
            }
            const bool warnNow = next == ChannelModel::NomLow || next == ChannelModel::NomHigh;
            char states[120];
            formatStates(cs.nomStates, states, sizeof states);
            const QString band = QStringLiteral("%1 … %2, %3")
                                     .arg(static_cast<double>(cs.nomLow))
                                     .arg(static_cast<double>(cs.nomHigh))
                                     .arg(QString::fromUtf8(states));
            if (warnNow && next != was) {
                log(QStringLiteral("%1 %2 its nominal band: %3 (nominal %4). Warning only, no abort.")
                        .arg(fmt::channelLabel(c), next == ChannelModel::NomLow ? QStringLiteral("below") : QStringLiteral("above"),
                             fmt::value(c, t.value[c]), band),
                    QStringLiteral("#ffd54f"), Warning);
            } else if (warnedBefore && next == ChannelModel::NomInside) {
                log(QStringLiteral("%1 back in its nominal band (%2).").arg(fmt::channelLabel(c), band),
                    QStringLiteral("#a5d6a7"));
            }
            if (warnNow) offNominal_ << QString::fromUtf8(kChannels[c].tag);
        } else {
            nomOutSinceMs_[c] = 0;
        }
        nom_[c] = next;
    }
}

void MainWindow::onEvent(const Event& e, quint32 pcuMs) {
    QString color = QStringLiteral("#d0d6dc");
    Level level = Info;
    if (e.code == EventCode::Aborted) {
        color = QStringLiteral("#ffffff");
        level = Abort;
        // The state the abort came from (the telemetry after it already shows
        // SHUTDOWN or SAFING).
        abortEventSeen_ = true;
        abortEventState_ = static_cast<State>(static_cast<int>(e.value));
    } else if (e.code == EventCode::SensorFault) {
        color = QStringLiteral("#ff8a80");
        level = Error;
    } else if (e.code == EventCode::CommandRejected || e.code == EventCode::PairDisagree ||
               e.code == EventCode::FlowMismatch || e.code == EventCode::HeartbeatLost ||
               e.code == EventCode::ManualOff) {
        color = QStringLiteral("#ffd54f");
        level = Warning;
    } else if (e.code == EventCode::StateChanged) {
        color = fmt::stateColor(static_cast<State>(e.arg)).lighter(150).name();
    }
    log(QStringLiteral("[PCU %1 s] %2").arg(pcuMs / 1000.0, 0, 'f', 3).arg(fmt::event(e)), color, level);
}

void MainWindow::onAck(const Ack& a) {
    if (a.result == AckResult::Ok) {
        log(QStringLiteral("%1 accepted").arg(cmdName(a.cmd)), QStringLiteral("#8a949e"), Command);
    } else if (a.result == AckResult::NotOwner) {
        // Other refusals arrive as a CommandRejected event, but events go to
        // the console that ARMED: on a second laptop this ack is all there is.
        log(QStringLiteral("PCU refused %1: another console ARMED this test. Only its commands run until SAFING; "
                           "ABORT works from here. After the abort (SAFING) this console can take over and send SAFE.")
                .arg(cmdName(a.cmd)),
            QStringLiteral("#ff8a80"), Error);
    } else if (a.result == AckResult::StaleToken) {
        // Replay guard: the command was older than the PCU's last one (sent
        // before its answer arrived, or played back). Nothing ran.
        log(QStringLiteral("PCU refused %1 as an old command (it ran another command just before, or restarted). "
                           "Nothing happened; check the state and press it again.")
                .arg(cmdName(a.cmd)),
            QStringLiteral("#ffcc80"), Error);
    }
}

void MainWindow::onLink(bool up) {
    schematic_->setLinkUp(up);
    panel_->setLinkUp(up);
    log(up ? QStringLiteral("Link up: telemetry from %1").arg(link_->pcuText())
           : QStringLiteral("LINK DOWN: no telemetry for 0.5 s. If the PCU does not hear our heartbeat either, it "
                            "aborts by itself (link.heartbeat_timeout_ms, 250 ms built-in). ABORT still works."),
        up ? QStringLiteral("#a5d6a7") : QStringLiteral("#ff8a80"), up ? Info : Error);
    refreshHeader();
}

void MainWindow::sendCommand(Cmd cmd, quint32 arg) {
    if (!link_) return;  // replay: never connected, kept as a second guard
    link_->sendCommand(cmd, arg);
    log(QStringLiteral("> %1%2").arg(cmdName(cmd), arg && cmd != Cmd::Abort ? QStringLiteral(" (%1)").arg(arg) : QString()),
        QStringLiteral("#90caf9"), Command);
}

void MainWindow::log(const QString& text, const QString& color, Level level) {
    // Replay: the log time instead of the clock on the wall.
    const QString time = replay_ ? QStringLiteral("log %1").arg(logSeconds(replay_->positionMs()), 11)
                                 : QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"));
    // Aborts stand out: white on red, bold.
    const QString body = level == Abort
                             ? QStringLiteral("<span style='background:#b71c1c; color:white; font-weight:bold;'>&nbsp;%1&nbsp;</span>")
                                   .arg(text.toHtmlEscaped())
                             : QStringLiteral("<span style='color:%1'>%2</span>").arg(color, text.toHtmlEscaped());
    const QString html = QStringLiteral("<span style='color:#6b7680'>%1</span>  %2").arg(time, body);
    logLines_.push_back({html, level});
    if (logLines_.size() > 5000) logLines_.pop_front();
    // The whole event log also goes to a text file (not in a replay).
    if (!replay_) {
        static const char* const kLevelNames[] = {"INFO", "COMMAND", "WARNING", "ERROR", "ABORT"};
        const Recorder::Change c = recorder_.event(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
                                                   QString::fromLatin1(kLevelNames[level]), text);
        // Said once per failure, so this call does not come back here again.
        if (!c.error.isEmpty()) log(QStringLiteral("CANNOT RECORD: %1").arg(c.error), QStringLiteral("#ff8a80"), Error);
    }
    if (level >= logFilter_->currentData().toInt()) appendLogLine(html);

    // Warnings and errors while another tab is open: count them on the tab.
    if (level >= Warning && tabs_ && tabs_->currentWidget() != logPage_) {
        ++unread_;
        tabs_->setTabText(0, QStringLiteral("Event log  ● %1 new").arg(unread_));
        tabs_->tabBar()->setTabTextColor(0, QColor(0xff, 0x8a, 0x80));
    }
}

void MainWindow::appendLogLine(const QString& html) { log_->appendHtml(html); }

void MainWindow::rebuildLog() {
    const int min = logFilter_->currentData().toInt();
    log_->clear();
    for (const LogLine& l : logLines_)
        if (l.level >= min) appendLogLine(l.html);
}

// Dashed limit lines from the limits the PCU uses. None if they are not
// known here: a wrong line is worse than no line.
void MainWindow::updateLimitLines(const Limits* l) {
    for (PlotWidget* p : plots_) {
        p->clearLimits();
        if (!l) continue;
        const QVector<int> chans = p->channels();
        QVector<QPair<double, bool>> seen;
        for (uint8_t i = 0; i < l->redlineCount; ++i) {
            const Redline& r = l->redlines[i];
            if (r.bypassed) continue;  // off: no line
            bool covered = false;
            for (int c : chans) covered |= redlineCovers(r, static_cast<uint8_t>(c));
            if (!covered) continue;
            // "< 18.2" / "> 26"; "?" marks a placeholder number.
            const QString ph = r.placeholder ? QStringLiteral(" ?") : QString();
            auto add = [&](float v, bool high) {
                if (seen.contains({v, high})) return;  // LOX and fuel MEOP: one line
                seen.push_back({v, high});
                p->addLimit(v, QStringLiteral("abort %1 %2%3").arg(high ? QStringLiteral(">") : QStringLiteral("<"))
                                  .arg(static_cast<double>(v)).arg(ph));
            };
            if (r.low > -kNoLimit) add(r.low, false);
            if (r.high < kNoLimit) add(r.high, true);
        }
    }
    if (l && coldPlot_) {
        coldPlot_->addLimit(l->cfg.chillTempC, QStringLiteral("cold enough %1").arg(static_cast<double>(l->cfg.chillTempC)), true);
    }
}

void MainWindow::newAbort(const Telemetry& t, State before, double now) {
    AbortInfo a;
    a.reason = t.abortReason;
    a.channel = t.abortChannel;
    a.before = abortEventSeen_ ? abortEventState_ : before;
    abortEventSeen_ = false;
    a.after = t.state;
    a.tMs = t.tMs;
    a.countdown = t.flags & flag::CountdownActive;
    // Replay: the PCU's clock at the log start plus the log time (from
    // 00:00:00 if its clock was not set).
    a.wall = replay_ ? QDateTime::fromMSecsSinceEpoch(replay_->startUnixMs() + replay_->positionMs(),
                                                      replay_->startUnixMs() ? QTimeZone::systemTimeZone() : QTimeZone::utc())
                     : QDateTime::currentDateTime();

    if (a.channel < kChannelCount) {
        const int c = a.channel;
        auto valueOf = [&](int ch) {
            return t.status[ch] == static_cast<uint8_t>(ChannelStatus::Ok)
                       ? fmt::value(ch, t.value[ch])
                       : QString::fromUtf8(statusText(static_cast<ChannelStatus>(t.status[ch])));
        };
        // The groups are fixed in the firmware; the file only changes values.
        const uint8_t g = groupOf(static_cast<uint8_t>(c));
        if (g == kNoGroup) {
            a.valueText = valueOf(c);
        } else {
            const VoteTolerance tol = known_ ? voteToleranceOf(*known_) : VoteTolerance{};
            a.valueText = fmt::groupText(g, t, tol);
        }
        if (a.reason == AbortReason::Redline) {
            if (known_) {
                const Redline* r = LimitView::redlineFor(*known_, c, a.before, t);
                if (r) a.limit = QStringLiteral("%1 for %2 ms").arg(LimitView::limitText(*r)).arg(r->persistMs);
            } else {
                a.limit = QStringLiteral("not known here (start helios1-ground with --limits <the PCU's file>)");
            }
        } else if (a.reason == AbortReason::NoHealthySensor) {
            a.limit = QStringLiteral("no healthy sensor left to check it");
        }
    }
    abortPanel_->showAbort(a);
    abortShown_ = true;
    schematic_->setAbortChannel(a.channel < kChannelCount ? a.channel : -1, true);
    for (PlotWidget* p : plots_) p->setMarker(now, QStringLiteral("ABORT"));
}

void MainWindow::clearAbort() {
    abortShown_ = false;
    abortEventSeen_ = false;
    abortPanel_->clear();
    schematic_->setAbortChannel(-1, false);
    for (PlotWidget* p : plots_) p->clearMarker();
}

void MainWindow::pushDisplay() {
    displayDirty_ = false;
    if (!have_) return;
    Telemetry shown = last_;
    for (int c = 0; c < kChannelCount; ++c) {
        const bool ok = shown.status[c] == static_cast<uint8_t>(ChannelStatus::Ok);
        // A point level (wet / dry) is a state, not a reading: shown as it is.
        if (count_[c] > 0 && ok && kChannels[c].unit != Unit::Wet) {
            const float mean = static_cast<float>(sum_[c] / count_[c]);
            if (!shownValid_[c] || std::fabs(mean - shownValue_[c]) >= fmt::step(c)) {
                shownValue_[c] = mean;
                shownValid_[c] = true;
            }
            shown.value[c] = shownValue_[c];
        } else if (!ok) {
            shownValid_[c] = false;
        }
        sum_[c] = 0;
        count_[c] = 0;
    }
    std::copy(std::begin(shown.value), std::end(shown.value), std::begin(legend_));
    channels_.setTelemetry(shown);
    schematic_->setTelemetry(shown);
    panel_->setTelemetry(shown);
}

namespace {
// setStyleSheet re-styles the widget even when the text is the same: the
// header runs 25 times a second, so only when it changes.
void setCss(QWidget* w, const QString& css) {
    if (w->styleSheet() != css) w->setStyleSheet(css);
}
}  // namespace

void MainWindow::refreshHeader() {
    const State s = last_.state;
    const QColor c = have_ ? fmt::stateColor(s) : QColor(0x45, 0x50, 0x5a);
    state_->setText(have_ ? QString::fromUtf8(stateName(s)) : QStringLiteral("NO DATA"));
    setCss(state_, QStringLiteral("background:%1; color:white; font-size:20px; font-weight:bold; border-radius:4px; padding:6px 14px;")
                              .arg(c.name()));
    clockLabel_->setText(fmt::countdown(have_ && (last_.flags & flag::CountdownActive), last_.tMs));

    if (have_ && last_.abortReason != AbortReason::None && abortShown_ && !abortPanel_->acknowledged()) {
        abort_->setText(QString());  // the abort box below says it all
    } else if (have_ && last_.abortReason != AbortReason::None) {
        abort_->setText(QStringLiteral("Last abort: %1%2")
                            .arg(QString::fromUtf8(abortReasonText(last_.abortReason)))
                            .arg(last_.abortChannel < kChannelCount ? QStringLiteral(" — ") + fmt::channelLabel(last_.abortChannel)
                                                                    : QString()));
    } else {
        abort_->setText(have_ ? QStringLiteral("Burn time: %1 s").arg(last_.stageSeconds) : QString());
        setCss(abort_, QStringLiteral("color:#b0b8c0;"));
    }
    if (have_ && last_.abortReason != AbortReason::None) setCss(abort_, QStringLiteral("color:#ff8a80; font-weight:bold;"));

    limits_->setText(have_ ? limitsText(last_) : QString());
    {
        QStringList w;
        if (have_ && (last_.flags & flag::PairWarning)) w << QStringLiteral("⚠ sensor pair disagrees");
        if (have_ && (last_.flags & flag::ContactorStuck)) w << QStringLiteral("⛔ K1/K2 CLOSED WITHOUT A COMMAND");
        if (lowDisk_) w << QStringLiteral("⚠ disk almost full");
        if (have_ && !offNominal_.isEmpty()) {
            w << (offNominal_.size() == 1 ? QStringLiteral("⚠ %1 off nominal").arg(offNominal_.first())
                                          : QStringLiteral("⚠ %1 channels off nominal").arg(offNominal_.size()));
        }
        warn_->setText(w.join(QStringLiteral("   ")));
        warn_->setToolTip(offNominal_.isEmpty() ? QString()
                                                : QStringLiteral("Outside their nominal band (warning only, no abort): ") +
                                                      offNominal_.join(QStringLiteral(", ")));
    }
    if (replay_) {
        rec_->clear();
    } else if (recorder_.isRecording()) {
        const qint64 sec = (nowMs() - recorder_.startedMs()) / 1000;
        rec_->setText(QStringLiteral("<span style='color:#ef5350'>● REC</span> %1 %2")
                          .arg(recorder_.kind() == Recorder::Kind::Test ? QStringLiteral("TEST") : QStringLiteral("SAFE"))
                          .arg(QStringLiteral("%1:%2:%3")
                                   .arg(sec / 3600, 2, 10, QLatin1Char('0'))
                                   .arg(sec / 60 % 60, 2, 10, QLatin1Char('0'))
                                   .arg(sec % 60, 2, 10, QLatin1Char('0'))));
        rec_->setToolTip(QDir::toNativeSeparators(recorder_.fileName()));
    } else {
        rec_->setText(recorder_.lastError().isEmpty() ? QStringLiteral("<span style='color:#8a949e'>REC: waiting for the PCU</span>")
                                                      : QStringLiteral("<span style='color:#ff8a80'>● NOT RECORDING</span>"));
        rec_->setToolTip(recorder_.lastError());
    }

    if (replay_) {
        setCss(linkLabel_, QStringLiteral("background:#00695c; color:white; font-weight:bold; border-radius:4px; padding:4px 10px;"));
        linkLabel_->setText(QStringLiteral("REPLAY %1 %2×").arg(replay_->playing() ? QStringLiteral("▶") : QStringLiteral("⏸"))
                                .arg(replay_->speed()));
        return;
    }
    const qint64 age = link_->msSinceTelemetry();
    if (link_->isUp() && have_ && !(last_.flags & flag::LinkAlive)) {
        // Telemetry comes in, but the PCU says it hears no heartbeat from us
        // (our sending side is broken): it aborts a running test by itself.
        setCss(linkLabel_, QStringLiteral("background:#ef6c00; color:white; font-weight:bold; border-radius:4px; padding:4px 10px;"));
        linkLabel_->setText(QStringLiteral("PCU HEARS NO HEARTBEAT · telemetry %1 ms").arg(age));
        for (PlotWidget* p : plots_) p->setStale(QString());
        schematic_->setStaleText(QString());
        channels_.setStale(false);
    } else if (link_->isUp()) {
        setCss(linkLabel_, QString());
        linkLabel_->setText(QStringLiteral("<span style='color:#43a047'>●</span> LINK %1 ms").arg(age));
        for (PlotWidget* p : plots_) p->setStale(QString());
        schematic_->setStaleText(QString());
        channels_.setStale(false);
    } else if (!have_) {
        // Not connected yet: no alarm, just say we wait.
        setCss(linkLabel_, QString());
        linkLabel_->setText(QStringLiteral("<span style='color:#e53935'>●</span> no link yet"));
    } else {
        // Blinks once a second, with the age of the last data.
        const bool on = (clock_.elapsed() / 500) % 2;
        setCss(linkLabel_, QStringLiteral("background:%1; color:white; font-weight:bold; border-radius:4px; padding:4px 10px;")
                                      .arg(on ? QStringLiteral("#c62828") : QStringLiteral("#7a1c1c")));
        const QString ageText = have_ && age >= 0 ? QStringLiteral("no data for %1 s").arg(static_cast<double>(age) / 1000.0, 0, 'f', 1)
                                                  : QStringLiteral("no data yet");
        linkLabel_->setText(QStringLiteral("LINK DOWN · %1").arg(ageText));
        if (have_) {
            for (PlotWidget* p : plots_) p->setStale(QStringLiteral("LINK DOWN\n%1").arg(ageText));
            schematic_->setStaleText(ageText);
            channels_.setStale(true);
        }
    }
}

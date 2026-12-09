#include "MainWindow.h"

#include <QDateTime>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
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
#include "SchematicWidget.h"
#include "helios/io.h"
#include "helios/limits.h"
#include "helios/redlines.h"

using namespace helios;

MainWindow::MainWindow(Link* link, const QString& recordDir, const LimitView& limits, QWidget* parent)
    : QMainWindow(parent), link_(link), limitView_(limits), recorder_(recordDir) {
    setWindowTitle(QStringLiteral("HELIOS 1 — Ground Station"));
    clock_.start();

    schematic_ = new SchematicWidget;
    schematic_->setLevels(levels_);
    channels_.setLevels(levels_);
    channels_.setNominal(nom_);
    panel_ = new CommandPanel;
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
        if (tabs_->widget(i) != logPage_) return;
        unread_ = 0;
        tabs_->setTabText(0, QStringLiteral("Event log"));
        tabs_->tabBar()->setTabTextColor(0, QColor());
    });
    tabs->addTab(table, QStringLiteral("All channels (%1)").arg(kChannelCount));
    tabs->addTab(buildRedlineTable(), QStringLiteral("Abort limits"));

    auto* centre = new QSplitter(Qt::Vertical);
    centre->addWidget(top);
    centre->addWidget(tabs);
    centre->setStretchFactor(0, 3);
    centre->setStretchFactor(1, 1);

    auto* body = new QWidget;
    auto* bodyLayout = new QHBoxLayout(body);
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->addWidget(centre, 1);
    bodyLayout->addWidget(panel_);

    auto* root = new QWidget;
    auto* rootLayout = new QVBoxLayout(root);
    rootLayout->setContentsMargins(4, 4, 4, 4);
    rootLayout->addWidget(buildHeader());
    rootLayout->addWidget(abortPanel_);
    rootLayout->addWidget(body, 1);
    setCentralWidget(root);

    statusBar()->showMessage(QStringLiteral("PCU at %1   ·   recordings go to %2").arg(link_->pcuText(), recorder_.directory()));

    connect(link_, &Link::telemetryReceived, this, &MainWindow::onTelemetry);
    connect(link_, &Link::eventReceived, this, &MainWindow::onEvent);
    connect(link_, &Link::ackReceived, this, &MainWindow::onAck);
    connect(link_, &Link::linkChanged, this, &MainWindow::onLink);
    connect(link_, &Link::commandUnanswered, this, [this](Cmd c, quint32) {
        log(QStringLiteral("No answer from the PCU to %1").arg(cmdName(c)), QStringLiteral("#ff8a80"), Error);
    });
    connect(panel_, &CommandPanel::command, this, &MainWindow::sendCommand);
    connect(panel_, &CommandPanel::note, this, [this](const QString& text) { log(text, QStringLiteral("#ffd54f"), Warning); });
    connect(link_, &Link::limitsReceived, this, [this](const Limits& l) {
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
    });
    connect(link_, &Link::versionMismatch, this, [this](int v) {
        log(QStringLiteral("The PCU speaks protocol v%1, this ground station v%2: its packets are ignored. "
                           "Flash the PCU and install the ground station from the same release.")
                .arg(v)
                .arg(kProtocolVersion),
            QStringLiteral("#ff8a80"), Error);
    });

    repaint_.setInterval(40);  // 25 fps
    connect(&repaint_, &QTimer::timeout, this, [this] {
        for (PlotWidget* p : plots_) p->update();
        refreshHeader();
    });
    repaint_.start();

    log(QStringLiteral("Ground station started. Waiting for the PCU at %1.").arg(link_->pcuText()));
    refreshHeader();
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
    sim_ = new QLabel(QStringLiteral(" SIMULATOR "));
    sim_->setStyleSheet(QStringLiteral("background:#6a1b9a; color:white; font-weight:bold; border-radius:3px; padding:4px;"));
    sim_->setToolTip(QStringLiteral("Data comes from helios1-sim, not from the stand."));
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
    l->addWidget(sim_);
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
    speed->setRange(0, 70);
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
    const qint64 now = clock_.elapsed();
    const uint16_t offline[2] = {act::Vesc1Offline, act::Vesc2Offline};
    for (int i = 0; i < 2; ++i) {
        if (contactorOnSince_[i] < 0 || now - contactorOnSince_[i] < 2000) bits &= static_cast<uint16_t>(~offline[i]);
    }
    return bits;
}

void MainWindow::checkActuators(const Telemetry& t, bool first) {
    const qint64 now = clock_.elapsed();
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
    const bool faultChanged = t.vescFault[0] != vescFaultShown_[0] || t.vescFault[1] != vescFaultShown_[1];
    for (int b = 0; b < act::kBits; ++b) {
        const uint16_t m = static_cast<uint16_t>(1u << b);
        const bool isFault = m == act::Vesc1Fault || m == act::Vesc2Fault;
        if ((bits & m) && (!(actShown_ & m) || (isFault && faultChanged)) && !first) {
            log(QStringLiteral("Actuator: %1 (report only, the PCU does not abort on it)").arg(describe(m)),
                QStringLiteral("#ffd54f"), Warning);
        }
        if (!(bits & m) && (actShown_ & m)) log(QStringLiteral("Actuator OK again: %1").arg(QString::fromUtf8(actuatorBitText(m))));
    }
    actShown_ = bits;
    vescFaultShown_[0] = t.vescFault[0];
    vescFaultShown_[1] = t.vescFault[1];

    if (!bits) {
        act_->clear();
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
    act_->setToolTip(QStringLiteral("Actuator health from the PCU (reports, no abort):\n") + all.join(QLatin1Char('\n')));
}

void MainWindow::onTelemetry(const Telemetry& t, quint32 pcuMs) {
    const bool first = !have_;
    const State before = last_.state;
    const Telemetry last = last_;
    last_ = t;
    have_ = true;
    const double now = clock_.elapsed() / 1000.0;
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
        schematic_->setVoteTolerance(l ? VoteTolerance{l->cfg.votePct, l->cfg.voteSpanPct} : VoteTolerance{});
    }
    checkActuators(t, first);
    for (int c = 0; c < kChannelCount; ++c) levels_[c] = l ? LimitView::level(*l, t, c) : 0;
    checkNominal(t, l);

    // A new abort: the reason appears (it is cleared by the next ARM). Not on
    // the first packet: that abort is older than this ground station.
    if (!first && t.abortReason != AbortReason::None && last.abortReason == AbortReason::None) newAbort(t, last.state, now);
    if (abortShown_ && t.abortReason == AbortReason::None) clearAbort();

    channels_.setTelemetry(t);
    schematic_->setTelemetry(t);
    panel_->setTelemetry(t);

    // Record from the moment the stand leaves SAFE until it is SAFE again.
    if (t.state != State::Safe && !recorder_.isRecording()) {
        QString err;
        if (recorder_.start(&err)) log(QStringLiteral("Recording to %1").arg(recorder_.fileName()), QStringLiteral("#80cbc4"));
        else log(QStringLiteral("Cannot record: %1").arg(err), QStringLiteral("#ff8a80"), Error);
    }
    recorder_.write(now, pcuMs, t);
    if (!first && t.state == State::Safe && before != State::Safe && recorder_.isRecording()) {
        log(QStringLiteral("Recording saved: %1").arg(recorder_.fileName()), QStringLiteral("#80cbc4"));
        recorder_.stop();
    }
}

void MainWindow::checkNominal(const Telemetry& t, const Limits* l) {
    const qint64 now = clock_.elapsed();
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
               e.code == EventCode::FlowMismatch || e.code == EventCode::HeartbeatLost) {
        color = QStringLiteral("#ffd54f");
        level = Warning;
    } else if (e.code == EventCode::StateChanged) {
        color = fmt::stateColor(static_cast<State>(e.arg)).lighter(150).name();
    }
    log(QStringLiteral("[PCU %1 s] %2").arg(pcuMs / 1000.0, 0, 'f', 3).arg(fmt::event(e)), color, level);
}

void MainWindow::onAck(const Ack& a) {
    if (a.result == AckResult::Ok) {
        if (a.cmd != Cmd::SimSwitch && a.cmd != Cmd::SimFault) {
            log(QStringLiteral("%1 accepted").arg(cmdName(a.cmd)), QStringLiteral("#8a949e"), Command);
        }
    } else if (a.cmd == Cmd::SimSwitch || a.cmd == Cmd::SimFault) {
        log(QStringLiteral("%1 refused: %2").arg(cmdName(a.cmd), ackResultText(a.result)), QStringLiteral("#ffd54f"), Warning);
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
    link_->sendCommand(cmd, arg);
    if (cmd == Cmd::SimSwitch || cmd == Cmd::SimFault) return;
    log(QStringLiteral("> %1%2").arg(cmdName(cmd), arg && cmd != Cmd::Abort ? QStringLiteral(" (%1)").arg(arg) : QString()),
        QStringLiteral("#90caf9"), Command);
}

void MainWindow::log(const QString& text, const QString& color, Level level) {
    const QString time = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz"));
    // Aborts stand out: white on red, bold.
    const QString body = level == Abort
                             ? QStringLiteral("<span style='background:#b71c1c; color:white; font-weight:bold;'>&nbsp;%1&nbsp;</span>")
                                   .arg(text.toHtmlEscaped())
                             : QStringLiteral("<span style='color:%1'>%2</span>").arg(color, text.toHtmlEscaped());
    const QString html = QStringLiteral("<span style='color:#6b7680'>%1</span>  %2").arg(time, body);
    logLines_.push_back({html, level});
    if (logLines_.size() > 5000) logLines_.pop_front();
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
    a.wall = QDateTime::currentDateTime();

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
            const VoteTolerance tol = known_ ? VoteTolerance{known_->cfg.votePct, known_->cfg.voteSpanPct} : VoteTolerance{};
            a.valueText = fmt::groupText(g, t, tol);
        }
        if (a.reason == AbortReason::Redline) {
            if (known_) {
                const Redline* r = LimitView::redlineFor(*known_, c, a.before, t.value[c]);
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
    abortPanel_->clear();
    schematic_->setAbortChannel(-1, false);
    for (PlotWidget* p : plots_) p->clearMarker();
}

void MainWindow::refreshHeader() {
    const State s = last_.state;
    const QColor c = have_ ? fmt::stateColor(s) : QColor(0x45, 0x50, 0x5a);
    state_->setText(have_ ? QString::fromUtf8(stateName(s)) : QStringLiteral("NO DATA"));
    state_->setStyleSheet(QStringLiteral("background:%1; color:white; font-size:20px; font-weight:bold; border-radius:4px; padding:6px 14px;")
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
        abort_->setStyleSheet(QStringLiteral("color:#b0b8c0;"));
    }
    if (have_ && last_.abortReason != AbortReason::None) abort_->setStyleSheet(QStringLiteral("color:#ff8a80; font-weight:bold;"));

    limits_->setText(have_ ? limitsText(last_) : QString());
    {
        QStringList w;
        if (have_ && (last_.flags & flag::PairWarning)) w << QStringLiteral("⚠ sensor pair disagrees");
        if (have_ && !offNominal_.isEmpty()) {
            w << (offNominal_.size() == 1 ? QStringLiteral("⚠ %1 off nominal").arg(offNominal_.first())
                                          : QStringLiteral("⚠ %1 channels off nominal").arg(offNominal_.size()));
        }
        warn_->setText(w.join(QStringLiteral("   ")));
        warn_->setToolTip(offNominal_.isEmpty() ? QString()
                                                : QStringLiteral("Outside their nominal band (warning only, no abort): ") +
                                                      offNominal_.join(QStringLiteral(", ")));
    }
    sim_->setVisible(have_ && (last_.flags & flag::SimMode));
    rec_->setText(recorder_.isRecording() ? QStringLiteral("<span style='color:#ef5350'>● REC</span>") : QString());

    const qint64 age = link_->msSinceTelemetry();
    if (link_->isUp()) {
        linkLabel_->setStyleSheet(QString());
        linkLabel_->setText(QStringLiteral("<span style='color:#43a047'>●</span> LINK %1 ms").arg(age));
        for (PlotWidget* p : plots_) p->setStale(QString());
        schematic_->setStaleText(QString());
        channels_.setStale(false);
    } else if (!have_) {
        // Not connected yet: no alarm, just say we wait.
        linkLabel_->setStyleSheet(QString());
        linkLabel_->setText(QStringLiteral("<span style='color:#e53935'>●</span> no link yet"));
    } else {
        // Blinks once a second, with the age of the last data.
        const bool on = (clock_.elapsed() / 500) % 2;
        linkLabel_->setStyleSheet(QStringLiteral("background:%1; color:white; font-weight:bold; border-radius:4px; padding:4px 10px;")
                                      .arg(on ? QStringLiteral("#c62828") : QStringLiteral("#7a1c1c")));
        const QString ageText = have_ && age >= 0 ? QStringLiteral("no data for %1 s").arg(age / 1000.0, 0, 'f', 1)
                                                  : QStringLiteral("no data yet");
        linkLabel_->setText(QStringLiteral("LINK DOWN · %1").arg(ageText));
        if (have_) {
            for (PlotWidget* p : plots_) p->setStale(QStringLiteral("LINK DOWN\n%1").arg(ageText));
            schematic_->setStaleText(ageText);
            channels_.setStale(true);
        }
    }
}

#include "CommandPanel.h"

#include <algorithm>

#include <QGridLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include "helios/io.h"

using namespace helios;

namespace {

QString buttonStyle(const QString& bg) {
    return QStringLiteral(
               "QPushButton { background:%1; color:white; font-weight:bold; padding:8px; border-radius:4px; }"
               "QPushButton:disabled { background:#2b3138; color:#66707a; }")
        .arg(bg);
}

void setLamp(QLabel* l, bool on, const QString& text) {
    l->setText(QStringLiteral("<span style='color:%1'>●</span> %2").arg(on ? "#43a047" : "#e53935", text));
}

}  // namespace

// ---------------------------------------------------------- ConfirmButton --

ConfirmButton::ConfirmButton(const QString& text, const QString& color, QWidget* parent)
    : QPushButton(text, parent), text_(text), color_(color) {
    setStyleSheet(buttonStyle(color_));
    setMinimumHeight(38);
    timeout_.setSingleShot(true);
    timeout_.setInterval(kConfirmMaxMs);
    connect(&timeout_, &QTimer::timeout, this, &ConfirmButton::reset);
    connect(this, &QPushButton::clicked, this, &ConfirmButton::clickedOnce);
}

void ConfirmButton::clickedOnce() {
    if (!armed_) {
        armed_ = true;
        armedAt_.start();
        setText(QStringLiteral("Confirm %1?").arg(text_));
        setStyleSheet(buttonStyle(QStringLiteral("#f9a825")));
        timeout_.start();
        return;
    }
    if (armedAt_.elapsed() < kConfirmMinMs) return;  // too fast: a double click, not a confirm
    reset();
    emit confirmed();
}

void ConfirmButton::reset() {
    armed_ = false;
    timeout_.stop();
    setText(text_);
    setStyleSheet(buttonStyle(color_));
}

// ----------------------------------------------------------- CommandPanel --

CommandPanel::CommandPanel(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(300);
    setMaximumWidth(360);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);

    // ABORT: one click, always on top.
    abort_ = new QPushButton(QStringLiteral("ABORT"));
    abort_->setMinimumHeight(64);
    abort_->setStyleSheet(QStringLiteral(
        "QPushButton { background:#c62828; color:white; font-size:22px; font-weight:bold; border-radius:6px; }"
        "QPushButton:hover { background:#e53935; }"
        "QPushButton:disabled { background:#4a2020; color:#a07070; }"));
    abort_->setToolTip(QStringLiteral("Stops the test at once. One click, no confirm.\n"
                                      "Hot: controlled shutdown (LOX first). Cold: back to a safe state.\n"
                                      "Always enabled: even with LINK DOWN the PCU may still hear us."));
    connect(abort_, &QPushButton::clicked, this, [this] {
        // Sent three times: UDP can lose a packet, ABORT must arrive.
        for (int i = 0; i < 3; ++i) emit command(Cmd::Abort, 0);
    });
    layout->addWidget(abort_);

    // Everything below ABORT scrolls when the screen is too short (a laptop at
    // 768 or 1000 px), so ABORT itself never scrolls out of sight.
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget;
    auto* outer = layout;
    layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    // Sequence commands.
    auto* seqBox = new QGroupBox(QStringLiteral("Sequence"));
    auto* g = new QGridLayout(seqBox);
    stage_ = new QComboBox;
    for (int s : {1, 3, 5, 10}) stage_->addItem(QStringLiteral("%1 s burn").arg(s), s);
    setStage_ = new QPushButton(QStringLiteral("Set"));
    setTimeout_.setSingleShot(true);
    setTimeout_.setInterval(kConfirmMaxMs);
    connect(&setTimeout_, &QTimer::timeout, this, &CommandPanel::resetSetStage);
    // A burn time that does not fit the propellant needs a second click.
    connect(setStage_, &QPushButton::clicked, this, [this] {
        const int s = selectedStage();
        const QString problem = burnProblem(s);
        if (!problem.isEmpty() && !setArmed_) {
            setArmed_ = true;
            setArmedAt_.start();
            setStage_->setText(QStringLiteral("Set anyway?"));
            setStage_->setStyleSheet(QStringLiteral("background:#f9a825; color:black; font-weight:bold;"));
            setTimeout_.start();
            return;
        }
        if (!problem.isEmpty() && setArmedAt_.elapsed() < kConfirmMinMs) return;  // too fast
        if (!problem.isEmpty()) emit note(QStringLiteral("Burn time %1 s set against the warning: %2.").arg(s).arg(problem));
        resetSetStage();
        emit command(Cmd::SetStage, static_cast<quint32>(s));
    });
    connect(stage_, &QComboBox::currentIndexChanged, this, [this] {
        resetSetStage();
        updateBurnWarning();
    });
    g->addWidget(new QLabel(QStringLiteral("Test stage")), 0, 0);
    g->addWidget(stage_, 0, 1);
    g->addWidget(setStage_, 0, 2);
    burn_ = new QLabel;
    burn_->setWordWrap(true);
    burn_->setTextFormat(Qt::RichText);
    g->addWidget(burn_, 1, 0, 1, 3);

    arm_ = new ConfirmButton(QStringLiteral("ARM"), QStringLiteral("#ef6c00"));
    pressurize_ = new ConfirmButton(QStringLiteral("PRESSURIZE"), QStringLiteral("#ef6c00"));
    fire_ = new ConfirmButton(QStringLiteral("FIRE"), QStringLiteral("#b71c1c"));
    hold_ = new QPushButton(QStringLiteral("HOLD"));
    hold_->setStyleSheet(buttonStyle(QStringLiteral("#455a64")));
    hold_->setMinimumHeight(38);
    safe_ = new ConfirmButton(QStringLiteral("SAFE"), QStringLiteral("#2e7d32"));
    arm_->setProperty("tip0", QStringLiteral("Closes the contactors after pre-charge. Beacon on."));
    arm_->setToolTip(arm_->property("tip0").toString());
    pressurize_->setToolTip(QStringLiteral("Closes the vents and opens He. Chill-down follows by itself."));
    fire_->setToolTip(QStringLiteral("Starts the T-10 s count. Needs every go/no-go check green."));
    hold_->setToolTip(QStringLiteral("Stops the count before ignition and goes back to READY."));
    safe_->setToolTip(QStringLiteral("From ARMED or SAFING back to SAFE."));
    connect(arm_, &ConfirmButton::confirmed, this, [this] { emit command(Cmd::Arm, 0); });
    connect(pressurize_, &ConfirmButton::confirmed, this, [this] { emit command(Cmd::Pressurize, 0); });
    connect(fire_, &ConfirmButton::confirmed, this, [this] { emit command(Cmd::Fire, 0); });
    connect(hold_, &QPushButton::clicked, this, [this] { emit command(Cmd::Hold, 0); });
    connect(safe_, &ConfirmButton::confirmed, this, [this] { emit command(Cmd::Safe, 0); });
    g->addWidget(arm_, 2, 0, 1, 3);
    g->addWidget(pressurize_, 3, 0, 1, 3);
    g->addWidget(fire_, 4, 0, 1, 2);
    g->addWidget(hold_, 4, 2);
    g->addWidget(safe_, 5, 0, 1, 3);
    hint_ = new QLabel;
    hint_->setWordWrap(true);
    hint_->setTextFormat(Qt::RichText);
    hint_->setMinimumHeight(34);
    g->addWidget(hint_, 6, 0, 1, 3);
    layout->addWidget(seqBox);

    layout->addWidget(buildChecks());
    layout->addWidget(buildSwitches());
    layout->addWidget(buildManual());
    layout->addStretch(1);

    // Wide enough for the content plus the scroll bar: nothing is cut off.
    const int scrollBar = scroll->verticalScrollBar()->sizeHint().width();
    setMinimumWidth(std::max(300, content->minimumSizeHint().width() + scrollBar + 12));
    setMaximumWidth(std::max(maximumWidth(), minimumWidth() + 20));

    updateEnabled();
}

QWidget* CommandPanel::buildChecks() {
    auto* box = new QGroupBox(QStringLiteral("Go / no-go before FIRE"));
    auto* l = new QGridLayout(box);
    l->setVerticalSpacing(2);
    const QVector<QPair<quint16, QString>> items = {
        {check::SafeChain, QStringLiteral("E-stop chain")},    {check::ArmKey, QStringLiteral("ARM key")},
        {check::ValvesSw, QStringLiteral("VALVES switch")},    {check::IgniterSw, QStringLiteral("IGNITER switch")},
        {check::Precharge, QStringLiteral("Pre-charge done")}, {check::TanksInBand, QStringLiteral("Tanks in pressure band")},
        {check::LoxChilled, QStringLiteral("LOX pump cold")},  {check::SensorsOk, QStringLiteral("Abort sensors OK")},
        {check::Link, QStringLiteral("PCU hears us")},         {check::PumpsStopped, QStringLiteral("Pumps stopped")},
        {check::TvcInPosition, QStringLiteral("TVC servos at hold angle")}, {check::SdLog, QStringLiteral("SD card log")},
        {check::VescOk, QStringLiteral("Pump controllers OK")},
    };
    for (int i = 0; i < items.size(); ++i) {
        auto* lab = new QLabel;
        setLamp(lab, false, items[i].second);
        lab->setProperty("text0", items[i].second);
        l->addWidget(lab, i / 2, i % 2);
        checkLabels_.push_back(lab);
        checkBits_.push_back(items[i].first);
    }
    return box;
}

QWidget* CommandPanel::buildSwitches() {
    auto* box = new QGroupBox(QStringLiteral("Operator box switches"));
    auto* l = new QGridLayout(box);
    const int ins[] = {in::SAFE_CHAIN, in::ARM_KEY, in::VALVES_SW, in::IGNITER_SW};
    for (int i = 0; i < 4; ++i) {
        auto* lab = new QLabel;
        lab->setProperty("text0", QString::fromUtf8(kInputs[ins[i]].name));
        lab->setProperty("input", ins[i]);
        setLamp(lab, false, QString::fromUtf8(kInputs[ins[i]].name));
        l->addWidget(lab, i / 2, i % 2);
        switchLabels_.push_back(lab);
    }
    return box;
}

namespace {
const QString kManualStyle = QStringLiteral("QPushButton:checked { background:#2e7d32; color:white; }");
const QString kManualAskStyle =
    QStringLiteral("QPushButton { background:#f9a825; color:black; font-weight:bold; }");
}  // namespace

QWidget* CommandPanel::buildManual() {
    auto* box = new QGroupBox(QStringLiteral("Valve check-out (SAFE only)"));
    box->setToolTip(QStringLiteral(
        "Click test from HEL1-ELEC-002 §7.5 step 4: one output at a time.\n"
        "ON needs two clicks, the second 0.5 .. 3 s after the first; OFF is one click.\n"
        "The PCU switches an output off by itself 60 s after its last ON,\n"
        "on ABORT, and when it stops hearing the console."));
    auto* v = new QVBoxLayout(box);
    auto* l = new QGridLayout;
    l->setSpacing(3);
    v->addLayout(l);
    int k = 0;
    for (uint8_t i = 0; i < out::COUNT; ++i) {
        if (!kOutputs[i].manualAllowed) continue;
        auto* b = new QPushButton(QString::fromUtf8(kOutputs[i].tag));
        b->setCheckable(true);
        b->setToolTip(QString::fromUtf8(kOutputs[i].name));
        b->setStyleSheet(kManualStyle);
        b->setProperty("output", i);
        connect(b, &QPushButton::clicked, this, [this, b, i](bool on) {
            b->setChecked(!on);  // telemetry sets the real state
            if (!on) {  // OFF: one click, it is the safe way
                cancelManualConfirm();
                emit command(Cmd::SetOutput, static_cast<quint32>(i) << 1);
                return;
            }
            // ON: the first click only asks, like ARM. A hand that slips
            // onto a valve button opens nothing.
            if (manualAsk_ != b) {
                askManualConfirm(b);
                return;
            }
            if (manualAskAt_.elapsed() < kConfirmMinMs) return;  // too fast: a double click, not a confirm
            cancelManualConfirm();
            emit command(Cmd::SetOutput, (static_cast<quint32>(i) << 1) | 1u);
        });
        l->addWidget(b, k / 5, k % 5);
        manual_.push_back(b);
        ++k;
    }
    manualHint_ = new QLabel(QStringLiteral("ON: two clicks. Off by itself after 60 s."));
    manualHint_->setWordWrap(true);
    manualHint_->setStyleSheet(QStringLiteral("color:#8a949e;"));
    v->addWidget(manualHint_);
    manualTimeout_.setSingleShot(true);
    manualTimeout_.setInterval(kConfirmMaxMs);
    connect(&manualTimeout_, &QTimer::timeout, this, &CommandPanel::cancelManualConfirm);
    manualBox_ = box;
    return box;
}

void CommandPanel::askManualConfirm(QPushButton* b) {
    cancelManualConfirm();
    manualAsk_ = b;
    manualAskAt_.start();
    const int o = b->property("output").toInt();
    b->setText(QStringLiteral("%1 ?").arg(QString::fromUtf8(kOutputs[o].tag)));
    b->setStyleSheet(kManualAskStyle);
    manualHint_->setText(QStringLiteral("<span style='color:#f9a825'><b>Open %1 (%2)?</b> Click it again (after ½ s, within 3 s).</span>")
                             .arg(QString::fromUtf8(kOutputs[o].tag), QString::fromUtf8(kOutputs[o].name).toHtmlEscaped()));
    manualTimeout_.start();
}

void CommandPanel::cancelManualConfirm() {
    manualTimeout_.stop();
    if (manualAsk_) {
        const int o = manualAsk_->property("output").toInt();
        manualAsk_->setText(QString::fromUtf8(kOutputs[o].tag));
        manualAsk_->setStyleSheet(kManualStyle);
        manualAsk_ = nullptr;
    }
    if (manualHint_) manualHint_->setText(QStringLiteral("ON: two clicks. Off by itself after 60 s."));
}

void CommandPanel::setLinkUp(bool up) {
    linkUp_ = up;
    updateEnabled();
}

void CommandPanel::setReplay() {
    replay_ = true;
    updateEnabled();
}

void CommandPanel::setTelemetry(const Telemetry& t) {
    const bool stateChanged = !have_ || t.state != t_.state;
    t_ = t;
    have_ = true;

    for (int i = 0; i < checkLabels_.size(); ++i) {
        setLamp(checkLabels_[i], t.checks & checkBits_[i], checkLabels_[i]->property("text0").toString());
    }
    for (QLabel* lab : switchLabels_) {
        const int input = lab->property("input").toInt();
        setLamp(lab, t.inputs & bit(static_cast<uint8_t>(input)), lab->property("text0").toString());
    }
    for (QPushButton* b : manual_) {
        const int o = b->property("output").toInt();
        b->setChecked(t.state == State::Safe && (t.outputs & bit(static_cast<uint8_t>(o))));
    }
    {
        QSignalBlocker block(stage_);
        if (t.state != State::Safe || stateChanged) stage_->setCurrentIndex(stage_->findData(t.stageSeconds));
    }
    if (stateChanged) {
        arm_->reset();
        pressurize_->reset();
        fire_->reset();
        safe_->reset();
        resetSetStage();
        cancelManualConfirm();
    }
    updateBurnWarning();
    updateEnabled();
}

void CommandPanel::setLimits(const Limits* l) {
    limits_ = l;
    updateBurnWarning();
    updateHint();
}

int CommandPanel::selectedStage() const {
    // In SAFE the combo is what Set would send; later it is what the PCU has.
    return have_ && t_.state == State::Safe ? stage_->currentData().toInt() : (have_ ? t_.stageSeconds : 0);
}

QString CommandPanel::burnProblem(int stageSeconds) const {
    if (!have_ || !limits_) return QString();
    const BurnFit f = burnTimeAvailable(*limits_, t_.state, t_.value, t_.status);
    if (!burnTooLong(f, static_cast<float>(stageSeconds))) return QString();
    return QStringLiteral("propellant for about %1 s above the %2 low-level limit: expect an %3 abort near T+%4 s")
        .arg(static_cast<double>(f.seconds), 0, 'f', 1)
        .arg(f.tank == 0 ? QStringLiteral("LT-06 (LOX)") : QStringLiteral("LT-09 (fuel)"))
        .arg(f.tank == 0 ? QStringLiteral("LT-06") : QStringLiteral("LT-09"))
        .arg(static_cast<int>(f.seconds));
}

void CommandPanel::resetSetStage() {
    setArmed_ = false;
    setTimeout_.stop();
    setStage_->setText(QStringLiteral("Set"));
    setStage_->setStyleSheet(QString());
}

// "Propellant for about 7.2 s" under the burn time; amber, with what to do,
// when the burn time set (or chosen) does not fit.
void CommandPanel::updateBurnWarning() {
    const State s = t_.state;
    const bool before = have_ && static_cast<uint8_t>(s) < static_cast<uint8_t>(State::Ignition);
    if (!before) {
        burn_->clear();
        burn_->setVisible(false);
        return;
    }
    burn_->setVisible(true);
    if (!limits_) {
        burn_->setText(QStringLiteral("<span style='color:#9aa4ae'>ⓘ Propellant check: waiting for the PCU's limits.</span>"));
        burn_->setToolTip(QString());
        return;
    }
    const BurnFit f = burnTimeAvailable(*limits_, s, t_.value, t_.status);
    if (!f.known) {
        burn_->setText(QStringLiteral("<span style='color:#9aa4ae'>ⓘ Propellant check: LT-06 / LT-09 not OK.</span>"));
        return;
    }
    burn_->setToolTip(QStringLiteral(
        "Estimate from the limits file (tank.*_litres, burn.*_lps, burn.chill_lox_litres, burn.start_litres)\n"
        "and the tank levels now. PLACEHOLDER numbers until S3 and P3/P4 confirm them."));
    const int stage = selectedStage();
    const QString problem = burnProblem(stage);
    if (problem.isEmpty()) {
        burn_->setText(QStringLiteral("<span style='color:#9aa4ae'>ⓘ Propellant for about %1 s of burn.</span>")
                           .arg(static_cast<double>(f.seconds), 0, 'f', 1));
    } else {
        burn_->setText(QStringLiteral("<span style='color:#ffd54f'>⚠ %1 s burn: %2.%3</span>")
                           .arg(stage)
                           .arg(problem.toHtmlEscaped())
                           .arg(s == State::Safe ? QStringLiteral(" Pick a shorter burn, or click Set twice.") : QString()));
    }
}

void CommandPanel::updateEnabled() {
    const bool ok = !replay_ && linkUp_ && have_;
    const State s = t_.state;
    // ABORT is never greyed out. "LINK DOWN" only means no telemetry reaches
    // us: the PCU may still hear our heartbeat and keep running the test.
    // In a replay there is no PCU at all.
    abort_->setEnabled(!replay_);
    stage_->setEnabled(ok && s == State::Safe);
    setStage_->setEnabled(ok && s == State::Safe);
    // The PCU refuses ARM without a good limits file (AckResult::NoLimits);
    // the header says why.
    const bool limitsOk = t_.flags & flag::LimitsOk;
    const bool sdOk = t_.flags & flag::SdOk;
    arm_->setEnabled(ok && s == State::Safe && limitsOk && sdOk);
    const QString tip = arm_->property("tip0").toString();
    arm_->setToolTip(limitsOk ? tip : tip + QStringLiteral("\nARM refused: no valid limits file on the PCU's SD card"));
    pressurize_->setEnabled(ok && s == State::Armed && (t_.checks & check::Precharge));
    fire_->setEnabled(ok && s == State::Ready && (t_.checks & check::kAllForFire) == check::kAllForFire);
    // TERMINAL ends at the spark time (ignition.spark_at_ms in the limits file).
    hold_->setEnabled(ok && s == State::Terminal);
    safe_->setEnabled(ok && (s == State::Armed || s == State::Safing));
    manualBox_->setEnabled(ok && s == State::Safe);
    if (!manualBox_->isEnabled()) cancelManualConfirm();
    updateHint();
}

// One line under the buttons: what the next step needs, so the operator does
// not have to hover over a grey button to find out.
void CommandPanel::updateHint() {
    auto show = [this](const QString& text, bool blocked) {
        hint_->setText(QStringLiteral("<span style='color:%1'>%2 %3</span>")
                           .arg(blocked ? QStringLiteral("#ffd54f") : QStringLiteral("#9aa4ae"),
                                blocked ? QStringLiteral("⚠") : QStringLiteral("ⓘ"), text.toHtmlEscaped()));
    };
    if (replay_) return show(QStringLiteral("REPLAY of a recorded test: no PCU, nothing is sent."), false);
    if (!have_) return show(QStringLiteral("Waiting for the PCU. Commands are off until telemetry arrives."), true);
    if (!linkUp_) return show(QStringLiteral("LINK DOWN: commands are off. ABORT still works."), true);
    const uint16_t in = t_.inputs;
    QStringList missing;
    switch (t_.state) {
        case State::Safe:
            if (!(t_.flags & flag::LimitsOk)) return show(QStringLiteral("ARM: no valid limits file on the PCU's SD card (see the header)."), true);
            if (!(t_.flags & flag::SdOk)) return show(QStringLiteral("ARM: the PCU is not writing its SD card log (no card, or a write failed)."), true);
            if (!(in & bit(in::SAFE_CHAIN))) missing << QStringLiteral("E-stop chain closed");
            if (!(in & bit(in::ARM_KEY))) missing << QStringLiteral("ARM key on");
            if (!missing.isEmpty()) return show(QStringLiteral("ARM needs: %1.").arg(missing.join(QStringLiteral(", "))), true);
            return show(QStringLiteral("Set the burn time, then ARM."), false);
        case State::Armed:
            if (!(t_.checks & check::Precharge)) return show(QStringLiteral("PRESSURIZE: waiting for pre-charge of both motor controllers."), true);
            if (!(in & bit(in::VALVES_SW))) return show(QStringLiteral("PRESSURIZE needs the VALVES switch on."), true);
            return show(QStringLiteral("Ready to PRESSURIZE."), false);
        case State::Pressurize:
            return show(QStringLiteral("Filling the tanks: the PCU waits until both hold the pressure band, then chills down."), false);
        case State::Chilldown:
            return show(QStringLiteral("Chill-down: the PCU waits until the LOX pump inlet is cold."), false);
        case State::Ready:
            for (int i = 0; i < checkLabels_.size(); ++i) {
                if ((checkBits_[i] & check::kAllForFire) && !(t_.checks & checkBits_[i])) {
                    missing << checkLabels_[i]->property("text0").toString();
                }
            }
            if (!missing.isEmpty()) return show(QStringLiteral("FIRE needs: %1.").arg(missing.join(QStringLiteral(", "))), true);
            if (!burnProblem(t_.stageSeconds).isEmpty())
                return show(QStringLiteral("All checks green, but the burn time does not fit the propellant (see above)."), true);
            return show(QStringLiteral("All checks green: FIRE starts the T-10 s count."), false);
        case State::Terminal:
            return show(QStringLiteral("Count running. HOLD stops it before ignition."), false);
        case State::Ignition:
        case State::Start:
        case State::Mainstage:
            return show(QStringLiteral("Burn in progress. ABORT stops it at once."), false);
        case State::Shutdown:
        case State::Purge:
            return show(QStringLiteral("Shutting down: wait until the PCU is in SAFING."), false);
        case State::Safing:
            if (!(t_.checks & check::PumpsStopped)) return show(QStringLiteral("SAFING: wait for the pumps to stop, then SAFE."), false);
            return show(QStringLiteral("Pumps stopped: SAFE returns the stand to SAFE."), false);
        default:
            break;
    }
    hint_->clear();
}

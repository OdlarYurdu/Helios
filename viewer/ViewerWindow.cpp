#include "ViewerWindow.h"

#include <QAction>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QToolBar>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>
#include <cstdio>

#include "../gui/Format.h"
#include "LogData.h"
#include "Presets.h"
#include "Report.h"
#include "TimePlot.h"
#include "Widgets.h"
#include "XYPlot.h"

using namespace helios;
using namespace viewer;

namespace {

const QColor kCritical(0xef, 0x53, 0x50);
const QColor kWarning(0xff, 0xb3, 0x00);
const QColor kInfo(0x64, 0xb5, 0xf6);
const QColor kGood(0x66, 0xbb, 0x6a);
const QColor kMuted(0x8a, 0x94, 0x9e);

QColor severityColor(Severity s) {
    switch (s) {
        case Severity::Critical: return kCritical;
        case Severity::Warning: return kWarning;
        case Severity::Info: return kInfo;
    }
    return kMuted;
}

QString pill(const QString& text, const QColor& c) {
    return QStringLiteral("<span style='background-color:%1; color:#101418; font-weight:bold;'>&nbsp;%2&nbsp;</span>")
        .arg(c.name(), text.toHtmlEscaped());
}

QString esc(const QString& s) { return s.toHtmlEscaped(); }

QString number(double v, int decimals, const QString& unit = {}) {
    if (!std::isfinite(v)) return QStringLiteral("—");
    return QStringLiteral("%1%2").arg(v, 0, 'f', decimals).arg(unit.isEmpty() ? QString() : QStringLiteral(" ") + unit);
}

QString roleText(Role r) {
    switch (r) {
        case Role::Monitor: return QStringLiteral("monitor");
        case Role::Control: return QStringLiteral("control");
        case Role::Abort: return QStringLiteral("abort");
        case Role::ControlAbort: return QStringLiteral("control + abort");
    }
    return {};
}

// A tree row that sorts numbers as numbers (Qt::UserRole + column).
class Row : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    void setNumber(int column, double v, const QString& text) {
        setText(column, text);
        setData(column, Qt::UserRole + 1, v);
        setTextAlignment(column, Qt::AlignRight | Qt::AlignVCenter);
    }
    bool operator<(const QTreeWidgetItem& other) const override {
        const int c = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant a = data(c, Qt::UserRole + 1), b = other.data(c, Qt::UserRole + 1);
        if (a.isValid() && b.isValid()) return a.toDouble() < b.toDouble();
        return QTreeWidgetItem::operator<(other);
    }
};

QTreeWidget* makeTree(const QStringList& headers) {
    auto* t = new QTreeWidget;
    t->setHeaderLabels(headers);
    t->setRootIsDecorated(false);
    t->setUniformRowHeights(true);
    t->setAlternatingRowColors(true);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->header()->setStretchLastSection(true);
    t->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return t;
}

QPushButton* flatButton(const QString& text, const QString& tip = {}) {
    auto* b = new QPushButton(text);
    b->setToolTip(tip);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QLabel* heading(const QString& text) {
    auto* l = new QLabel(text);
    l->setStyleSheet(QStringLiteral("color:#8a949e; font-size:12px; font-weight:bold; letter-spacing:1px; margin-top:6px;"));
    return l;
}

}  // namespace

// ----------------------------------------------------------------- window

ViewerWindow::ViewerWindow(const Limits* csvLimits, QWidget* parent) : QMainWindow(parent), csvLimits_(csvLimits) {
    setWindowTitle(QStringLiteral("HELIOS 1 Log Viewer"));
    setAcceptDrops(true);
    // One dark theme for the whole window: flat panels, an underline on the
    // open tab, blue for what can be clicked.
    setStyleSheet(QStringLiteral(
        "QMainWindow, QStackedWidget, QScrollArea, QScrollArea > QWidget > QWidget { background:#111519; }"
        "QTabWidget::pane { border:0; border-top:1px solid #222a32; top:-1px; }"
        "QTabBar { qproperty-drawBase:0; }"
        "QTabBar::tab { background:transparent; color:#8f9aa5; padding:9px 18px 8px 18px; margin-right:4px; font-weight:bold;"
        "  border:0; border-bottom:3px solid transparent; }"
        "QTabBar::tab:selected { color:#ffffff; border-bottom:3px solid #2196f3; }"
        "QTabBar::tab:hover:!selected { color:#dfe6ec; border-bottom:3px solid #2c3640; }"
        "QTreeWidget, QListWidget, QTextBrowser { background:#161b21; alternate-background-color:#1a2027; border:1px solid #232b34;"
        "  border-radius:6px; selection-background-color:#1e5f9e; }"
        "QTreeWidget::item { padding:3px 2px; }"
        "QTreeView::indicator:unchecked { width:12px; height:12px; border:1px solid #4a5663; border-radius:3px; background:#161b21; }"
        "QTreeView::indicator:unchecked:hover { border-color:#2196f3; }"
        "QTreeView::indicator:checked { width:12px; height:12px; border:1px solid #2196f3; border-radius:3px; background:#1e88e5; }"
        "QTreeWidget::item:hover { background:#1f2730; }"
        "QHeaderView::section { background:#1a2027; color:#8f9aa5; padding:6px 6px; border:0; border-bottom:1px solid #2a333d;"
        "  font-weight:bold; }"
        "QPushButton { background:#222a32; color:#dfe6ec; border:1px solid #303a45; border-radius:6px; padding:6px 13px; }"
        "QPushButton:hover { background:#2a3440; border-color:#3d4a57; }"
        "QPushButton:pressed { background:#1b2229; }"
        "QPushButton#segLeft, QPushButton#segRight { padding:7px 16px; font-weight:bold; color:#a8b2bc; }"
        "QPushButton#segLeft { border-top-right-radius:0; border-bottom-right-radius:0; }"
        "QPushButton#segRight { border-top-left-radius:0; border-bottom-left-radius:0; border-left:0; }"
        "QPushButton#segLeft:checked, QPushButton#segRight:checked { background:#1e88e5; border-color:#1e88e5; color:white; }"
        "QLineEdit, QComboBox { background:#161b21; color:#e6ebf0; border:1px solid #303a45; border-radius:6px; padding:5px 8px; }"
        "QLineEdit:focus, QComboBox:focus { border-color:#2196f3; }"
        "QComboBox QAbstractItemView { background:#1a2027; border:1px solid #303a45; selection-background-color:#1e5f9e; }"
        "QCheckBox { spacing:6px; }"
        "QLabel#help { background:#152230; color:#c9d4de; border:0; border-left:3px solid #2196f3; border-radius:4px; padding:8px 10px; }"
        "QToolBar { background:#161b21; border:0; border-bottom:1px solid #222a32; spacing:6px; padding:6px 8px; }"
        "QToolButton { color:#dfe6ec; padding:6px 12px; border-radius:6px; font-weight:bold; }"
        "QToolButton:hover { background:#232c35; }"
        "QToolButton#primary { background:#1e88e5; color:white; }"
        "QToolButton#primary:hover { background:#2196f3; }"
        "QScrollBar:vertical { background:transparent; width:10px; margin:2px; }"
        "QScrollBar::handle:vertical { background:#2f3943; border-radius:4px; min-height:30px; }"
        "QScrollBar::handle:vertical:hover { background:#41505e; }"
        "QScrollBar:horizontal { background:transparent; height:10px; margin:2px; }"
        "QScrollBar::handle:horizontal { background:#2f3943; border-radius:4px; min-width:30px; }"
        "QScrollBar::add-line, QScrollBar::sub-line { width:0; height:0; }"
        "QScrollBar::add-page, QScrollBar::sub-page { background:transparent; }"
        "QSplitter::handle { background:#111519; }"
        "QStatusBar { background:#161b21; color:#8f9aa5; border-top:1px solid #222a32; }"
        "QToolTip { background:#1f2730; color:#e6ebf0; border:1px solid #3d4a57; padding:6px; }"));

    auto* tb = addToolBar(QStringLiteral("File"));
    tb->setMovable(false);
    auto* brand = new QLabel(QStringLiteral("<span style='color:#2196f3; font-weight:900;'>HELIOS 1</span>"
                                            "<span style='color:#8f9aa5;'>&nbsp; LOG VIEWER&nbsp;&nbsp;&nbsp;</span>"));
    tb->addWidget(brand);
    QAction* open = tb->addAction(QStringLiteral("Open log…"), this, &ViewerWindow::openDialog);
    open->setShortcut(QKeySequence::Open);
    open->setToolTip(QStringLiteral("Open an SD log or a CSV recording (Ctrl+O)"));
    QAction* add = tb->addAction(QStringLiteral("Add to Compare…"), this, &ViewerWindow::addCompareDialog);
    add->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
    QAction* save = tb->addAction(QStringLiteral("Save report (PDF)…"), this, &ViewerWindow::saveReport);
    save->setShortcut(QKeySequence::Save);
    save->setToolTip(QStringLiteral("A4 PDF: the result, every problem, the plots, the limits and every channel (Ctrl+S)"));
    if (QWidget* b = tb->widgetForAction(save)) b->setObjectName(QStringLiteral("primary"));
    auto* spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(spacer);
    auto* safe = new QLabel(QStringLiteral("Reads files only · opens no network port  "));
    safe->setStyleSheet(QStringLiteral("color:#6f7b87;"));
    tb->addWidget(safe);

    stack_ = new QStackedWidget;
    stack_->addWidget(buildWelcome());

    auto* page = new QWidget;
    auto* pl = new QVBoxLayout(page);
    pl->setContentsMargins(10, 8, 10, 6);
    pl->setSpacing(8);
    auto* head = new QWidget;
    head->setObjectName(QStringLiteral("head"));
    head_ = head;
    auto* hl = new QHBoxLayout(head);
    hl->setContentsMargins(18, 12, 18, 12);
    auto* titles = new QVBoxLayout;
    headTitle_ = new QLabel;
    headTitle_->setStyleSheet(QStringLiteral("font-size:21px; font-weight:bold; color:#ffffff; background:transparent;"));
    headInfo_ = new QLabel;
    headInfo_->setStyleSheet(QStringLiteral("color:#8f9aa5; background:transparent;"));
    titles->addWidget(headTitle_);
    titles->addWidget(headInfo_);
    hl->addLayout(titles, 1);
    verdict_ = new QLabel;
    verdict_->setWordWrap(true);
    verdict_->setTextFormat(Qt::PlainText);
    verdict_->setMaximumWidth(760);
    verdict_->setAlignment(Qt::AlignCenter);
    hl->addWidget(verdict_, 2);
    pl->addWidget(head);

    tabs_ = new QTabWidget;
    tabs_->addTab(buildSummary(), QStringLiteral("Summary"));
    tabs_->addTab(buildProblems(), QStringLiteral("Problems"));
    tabs_->addTab(buildPlots(), QStringLiteral("Plots"));
    tabs_->addTab(buildEvents(), QStringLiteral("Events"));
    tabs_->addTab(buildChannels(), QStringLiteral("Channels"));
    tabs_->addTab(buildLimits(), QStringLiteral("Limits"));
    tabs_->addTab(buildCompare(), QStringLiteral("Compare"));
    pl->addWidget(tabs_, 1);
    stack_->addWidget(page);
    setCentralWidget(stack_);
    statusBar()->showMessage(QStringLiteral("Open the PCU's SD log (LOGnnnn.H1L) or a console recording (helios1_*.csv)."));
}

ViewerWindow::~ViewerWindow() = default;

QWidget* ViewerWindow::buildWelcome() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->addStretch(2);
    auto* title = new QLabel(QStringLiteral("HELIOS 1 Log Viewer"));
    title->setAlignment(Qt::AlignCenter);
    title->setStyleSheet(QStringLiteral("font-size:30px; font-weight:bold;"));
    auto* text = new QLabel(QStringLiteral(
        "See what happened in a test: the result, every problem, and every channel on zoomable plots.<br>"
        "Open the PCU's SD log <b>LOGnnnn.H1L</b> (every 1 ms sample, events, commands, limits)<br>"
        "or a console recording <b>helios1_*.csv</b> (50 per second)."));
    text->setAlignment(Qt::AlignCenter);
    text->setStyleSheet(QStringLiteral("color:#b0b8c0; font-size:14px;"));
    auto* btn = new QPushButton(QStringLiteral("📂  Open a log…"));
    btn->setStyleSheet(QStringLiteral("QPushButton { font-size:16px; font-weight:bold; padding:12px 30px; background:#1e88e5; border:0; "
                                      "border-radius:8px; color:white; } QPushButton:hover { background:#2196f3; }"));
    btn->setCursor(Qt::PointingHandCursor);
    connect(btn, &QPushButton::clicked, this, &ViewerWindow::openDialog);
    auto* hint = new QLabel(QStringLiteral("… or drag a file onto this window"));
    hint->setAlignment(Qt::AlignCenter);
    hint->setStyleSheet(QStringLiteral("color:#8a949e;"));
    l->addWidget(title);
    l->addSpacing(10);
    l->addWidget(text);
    l->addSpacing(24);
    l->addWidget(btn, 0, Qt::AlignHCenter);
    l->addSpacing(8);
    l->addWidget(hint);
    l->addStretch(3);
    return w;
}

// ------------------------------------------------------------------ files

std::unique_ptr<LogData> ViewerWindow::load(const QString& path, bool interactive) {
    auto d = std::make_unique<LogData>();
    QString why;
    bool ok;
    if (interactive && isVisible()) {
        QProgressDialog dlg(QStringLiteral("Reading %1 …").arg(QFileInfo(path).fileName()), QStringLiteral("Stop"), 0, 100, this);
        dlg.setWindowModality(Qt::WindowModal);
        dlg.setMinimumDuration(300);
        ok = d->load(path, csvLimits_, &why, [&dlg](int pct) {
            dlg.setValue(pct);
            QApplication::processEvents();
            return !dlg.wasCanceled();
        });
    } else {
        ok = d->load(path, csvLimits_, &why);
    }
    if (ok) return d;
    if (interactive) QMessageBox::warning(this, QStringLiteral("HELIOS 1 Log Viewer"), QStringLiteral("Cannot read %1:\n\n%2").arg(path, why));
    else std::fprintf(stderr, "cannot read %s: %s\n", qPrintable(path), qPrintable(why));
    return nullptr;
}

bool ViewerWindow::openFile(const QString& path, bool interactive) {
    auto d = load(path, interactive);
    if (!d) return false;
    if (logs_.empty()) {
        logs_.push_back(std::move(d));
        showMain();
    } else {
        logs_.push_back(std::move(d));
        fillCompareList();
        updateCompare();
    }
    return true;
}

void ViewerWindow::openDialog() {
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Open a HELIOS 1 log"), QString(),
                                                      QStringLiteral("HELIOS 1 logs (*.H1L *.h1l *.csv);;SD logs (*.H1L *.h1l);;"
                                                                     "CSV recordings (*.csv);;All files (*)"));
    if (path.isEmpty()) return;
    auto d = load(path, true);
    if (!d) return;
    if (logs_.empty()) logs_.push_back(std::move(d));
    else logs_[0] = std::move(d);
    showMain();
}

void ViewerWindow::addCompareDialog() {
    const QStringList paths = QFileDialog::getOpenFileNames(this, QStringLiteral("Add logs to Compare"), QString(),
                                                            QStringLiteral("HELIOS 1 logs (*.H1L *.h1l *.csv);;All files (*)"));
    for (const QString& p : paths) openFile(p, true);
    if (!paths.isEmpty() && !logs_.empty()) tabs_->setCurrentIndex(TabCompare);
}

void ViewerWindow::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls()) e->acceptProposedAction();
}

void ViewerWindow::dropEvent(QDropEvent* e) {
    const QList<QUrl> urls = e->mimeData()->urls();
    bool first = true;
    for (const QUrl& u : urls) {
        if (!u.isLocalFile()) continue;
        if (first) {
            auto d = load(u.toLocalFile(), true);
            if (d) {
                if (logs_.empty()) logs_.push_back(std::move(d));
                else logs_[0] = std::move(d);
                showMain();
            }
            first = false;
        } else {
            openFile(u.toLocalFile(), true);
        }
    }
}

void ViewerWindow::showTab(int index) {
    if (logs_.empty()) return;
    if (index == TabCompare + 1) {  // Plots, X–Y (the screenshots in docs/VIEWER.md)
        tabs_->setCurrentIndex(TabPlots);
        plotModes_->button(1)->setChecked(true);
        plotStack_->setCurrentIndex(1);
        xyPreset_->setCurrentIndex(2);
        emit xyPreset_->activated(2);
        return;
    }
    tabs_->setCurrentIndex(index);
}

void ViewerWindow::showMain() {
    const LogData& d = *logs_[0];
    stack_->setCurrentIndex(1);
    const QString name = QFileInfo(d.path).fileName();
    setWindowTitle(QStringLiteral("%1 — HELIOS 1 Log Viewer").arg(name));
    headTitle_->setText(name);
    QString info = d.kindText();
    if (d.kind == LogData::Kind::SdLog)
        info += QStringLiteral(" · session %1 · firmware %2").arg(QString::number(d.sessionId, 16).rightJustified(8, QLatin1Char('0')),
                                                                  d.firmware.isEmpty() ? QStringLiteral("?") : d.firmware);
    info += QStringLiteral(" · %1 s · %2 samples").arg(d.duration(), 0, 'f', 1).arg(d.samplesRead);
    if (d.startUnixMs) info += QStringLiteral(" · %1").arg(QDateTime::fromMSecsSinceEpoch(d.startUnixMs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
    headInfo_->setText(info);
    const QColor vc = d.verdictLevel() == 2 ? kCritical : d.verdictLevel() == 1 ? kWarning : kGood;
    const QString mark = d.verdictLevel() == 2 ? QStringLiteral("✖") : d.verdictLevel() == 1 ? QStringLiteral("⚠") : QStringLiteral("✔");
    verdict_->setText(QStringLiteral("%1  %2").arg(mark, d.verdict()));
    verdict_->setStyleSheet(QStringLiteral("font-size:15px; font-weight:bold; color:%1; background:rgba(%2,%3,%4,38); border:1px solid rgba(%2,%3,%4,110);"
                                           " border-radius:8px; padding:9px 16px;")
                                .arg(vc.lighter(115).name())
                                .arg(vc.red())
                                .arg(vc.green())
                                .arg(vc.blue()));
    head_->setStyleSheet(QStringLiteral("QWidget#head { background:#1a2027; border:1px solid #232b34; border-left:4px solid %1; border-radius:8px; }")
                             .arg(vc.name()));
    statusBar()->showMessage(d.path);

    fillSummary();
    fillProblems();
    fillEvents();
    fillChannels();
    fillLimits();
    picker_->setLog(&d);
    plot_->setStateLog(&d);
    showPreset(d.t0 >= 0 ? 0 : 1);
    xy_->setLog(&d);
    markerT_ = -1;
    fromT0_->setEnabled(d.t0 >= 0);
    fromT0_->setChecked(d.t0 >= 0);
    updatePlot();
    if (d.t0 >= 0) plot_->setView(d.t0 - 3, (d.burnEnd > 0 ? d.burnEnd : d.t0 + d.stageSeconds) + 4);
    else plot_->fitAll();
    comparePicker_->setLog(&d);
    if (comparePicker_->checked().isEmpty()) comparePicker_->setChecked({ch::PT28});
    fillCompareList();
    updateCompare();
    tabs_->setTabText(TabProblems, QStringLiteral("Problems (%1)").arg(d.count(Severity::Critical) + d.count(Severity::Warning)));
    tabs_->setCurrentIndex(TabSummary);
}

// ---------------------------------------------------------------- Summary

QWidget* ViewerWindow::buildSummary() {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->setContentsMargins(6, 8, 6, 8);
    l->setSpacing(10);

    auto* grid = new QGridLayout;
    grid->setSpacing(10);
    const QStringList captions = {QStringLiteral("Result"), QStringLiteral("Burn"), QStringLiteral("Chamber pressure"),
                                  QStringLiteral("Pump speed peak"), QStringLiteral("Thrust peak"), QStringLiteral("Problems"),
                                  QStringLiteral("Log"), QStringLiteral("Limits used")};
    for (int i = 0; i < captions.size(); ++i) {
        auto* t = new Tile(captions[i]);
        t->setMinimumHeight(96);
        tiles_.push_back(t);
        grid->addWidget(t, i / 4, i % 4);
    }
    l->addLayout(grid);

    l->addWidget(heading(QStringLiteral("SEQUENCE  ·  click a state to plot it")));
    timeline_ = new StateTimeline;
    connect(timeline_, &StateTimeline::spanClicked, this, [this](double a, double b) {
        const double pad = std::max(0.5, (b - a) * 0.1);
        plotSpan(a - pad, b + pad);
    });
    l->addWidget(timeline_);

    auto* row = new QHBoxLayout;
    row->setSpacing(16);
    auto* left = new QVBoxLayout;
    left->addWidget(heading(QStringLiteral("WHAT HAPPENED")));
    sequence_ = new QLabel;
    sequence_->setTextFormat(Qt::RichText);
    sequence_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    sequence_->setTextInteractionFlags(Qt::TextBrowserInteraction);
    left->addWidget(sequence_);
    left->addWidget(heading(QStringLiteral("THE FILE")));
    fileInfo_ = new QLabel;
    fileInfo_->setTextFormat(Qt::RichText);
    fileInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    left->addWidget(fileInfo_);
    left->addStretch(1);
    auto* right = new QVBoxLayout;
    right->addWidget(heading(QStringLiteral("MOST IMPORTANT PROBLEMS  ·  click one for the details")));
    topProblems_ = new QLabel;
    topProblems_->setTextFormat(Qt::RichText);
    topProblems_->setWordWrap(true);
    topProblems_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    connect(topProblems_, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == QLatin1String("all")) {
            tabs_->setCurrentIndex(TabProblems);
            return;
        }
        showFinding(link.mid(2).toInt());
    });
    right->addWidget(topProblems_);
    right->addStretch(1);
    row->addLayout(left, 2);
    row->addLayout(right, 3);
    l->addLayout(row);
    l->addStretch(1);
    scroll->setWidget(w);
    return scroll;
}

void ViewerWindow::fillSummary() {
    const LogData& d = *logs_[0];
    // Result
    if (!d.aborts.empty()) {
        const auto& a = d.aborts.front();
        tiles_[0]->set(QStringLiteral("ABORT"), QStringLiteral("%1 in %2 at %3").arg(QString::fromUtf8(abortReasonText(a.reason)),
                                                                                 QString::fromUtf8(stateName(a.inState)), d.timeText(a.t)),
                       kCritical);
    } else if (d.t0 >= 0 && d.burnEnd >= 0) {
        tiles_[0]->set(QStringLiteral("BURN OK"),
                       d.cutShort() ? QStringLiteral("no abort, but the file ends in %1").arg(QString::fromUtf8(stateName(d.endState())))
                                    : QStringLiteral("T0 to SHUTDOWN without an abort"),
                       d.cutShort() ? kWarning : kGood);
    } else if (d.t0 >= 0) {
        tiles_[0]->set(QStringLiteral("CUT SHORT"), QStringLiteral("the log ends during the burn"), kWarning);
    } else if (d.cutShort()) {
        tiles_[0]->set(QStringLiteral("CUT SHORT"), QStringLiteral("the file ends in %1").arg(QString::fromUtf8(stateName(d.endState()))), kWarning);
    } else if (d.highestState != State::Safe) {
        tiles_[0]->set(QStringLiteral("NO IGNITION"), QStringLiteral("stopped in %1 without an abort").arg(QString::fromUtf8(stateName(d.highestState))), kWarning);
    } else {
        tiles_[0]->set(QStringLiteral("NO TEST"), QStringLiteral("the PCU stayed in SAFE"), kMuted);
    }
    // Burn
    if (d.t0 >= 0 && d.burnEnd >= 0)
        tiles_[1]->set(QStringLiteral("%1 s").arg(d.burnEnd - d.t0, 0, 'f', 2),
                       QStringLiteral("T0 → end of MAINSTAGE · burn time set %1 s · MAINSTAGE %2 s").arg(d.stageSeconds).arg(d.mainstageS, 0, 'f', 2));
    else
        tiles_[1]->set(QStringLiteral("—"), QStringLiteral("no ignition in this log"), kMuted);
    tiles_[2]->set(number(d.pcMeanMainstage, 2, QStringLiteral("bar(a)")),
                   std::isfinite(d.pcPeak) ? QStringLiteral("MAINSTAGE mean (PT-28 vote) · peak %1").arg(number(d.pcPeak, 2)) : QStringLiteral("no burn"),
                   std::isfinite(d.pcMeanMainstage) ? QColor(0x4f, 0xc3, 0xf7) : kMuted);
    tiles_[3]->set(std::isfinite(d.loxPumpPeak) ? QStringLiteral("%1 | %2").arg(number(d.loxPumpPeak, 1), number(d.fuelPumpPeak, 1)) : QStringLiteral("—"),
                   QStringLiteral("krpm · LOX pump | fuel pump (START / MAINSTAGE)"),
                   std::isfinite(d.loxPumpPeak) ? QColor(0xff, 0xb7, 0x4d) : kMuted);
    tiles_[4]->set(number(d.thrustPeak, 2, QStringLiteral("kN")), QStringLiteral("WT-34, START / MAINSTAGE"),
                   std::isfinite(d.thrustPeak) ? QColor(0x81, 0xc7, 0x84) : kMuted);
    const int nc = d.count(Severity::Critical), nw = d.count(Severity::Warning), ni = d.count(Severity::Info);
    tiles_[5]->set(QStringLiteral("<span style='color:%1'>%2</span> <span style='color:#5a636c'>·</span> <span style='color:%3'>%4</span>")
                       .arg((nc ? kCritical : kMuted).name())
                       .arg(nc)
                       .arg((nw ? kWarning : kMuted).name())
                       .arg(nw),
                   QStringLiteral("critical · warnings  (and %1 notes)").arg(ni), nc ? kCritical : nw ? kWarning : kGood);
    tiles_[6]->set(QStringLiteral("%1 s").arg(d.duration(), 0, 'f', 1),
                   QStringLiteral("%1 samples · %2").arg(d.samplesRead).arg(d.kindText()), QColor(0xe0, 0xe6, 0xec));
    const bool limOk = !d.haveLimits || d.limits.info.ok();
    tiles_[7]->set(d.haveLimits && d.limits.info.source == LimitsSource::File ? QStringLiteral("file v%1").arg(d.limits.info.version)
                                                                              : QStringLiteral("built-in"),
                   d.limitsText, limOk ? QColor(0xe0, 0xe6, 0xec) : kCritical);

    timeline_->setLog(&d);

    // What happened: states, aborts and refused commands in order.
    struct Line {
        double t;
        QString html;
    };
    QVector<Line> lines;
    for (const StateSpan& s : d.spans)
        lines.push_back({s.t0, QStringLiteral("<span style='color:%1'>■</span> <b>%2</b> <span style='color:#8a949e'>for %3 s</span>")
                                   .arg(fmt::stateColor(s.state).lighter(130).name(), QString::fromUtf8(stateName(s.state)))
                                   .arg(s.t1 - s.t0, 0, 'f', s.t1 - s.t0 < 10 ? 3 : 1)});
    for (const auto& a : d.aborts)
        lines.push_back({a.t, QStringLiteral("<span style='color:%1'><b>⛔ ABORT</b> — %2</span>")
                                  .arg(kCritical.name(), esc(QString::fromUtf8(abortReasonText(a.reason))))});
    for (const Finding& f : d.findings)
        if (f.category == Category::Command && f.severity == Severity::Warning)
            lines.push_back({f.t, QStringLiteral("<span style='color:%1'>✋ %2</span>").arg(kWarning.name(), esc(f.title))});
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) { return a.t < b.t; });
    QString seq = QStringLiteral("<table cellspacing='0' cellpadding='2'>");
    for (const Line& ln : lines)
        seq += QStringLiteral("<tr><td style='color:#8a949e; padding-right:14px; font-family:monospace;'>%1</td><td>%2</td></tr>")
                   .arg(d.timeText(ln.t), ln.html);
    sequence_->setText(seq + QStringLiteral("</table>"));

    // Top problems.
    QString top;
    int shown = 0;
    for (size_t i = 0; i < d.findings.size() && shown < 8; ++i) {
        const Finding& f = d.findings[i];
        if (f.severity == Severity::Info && shown >= 3) continue;
        top += QStringLiteral("<p style='margin:0 0 8px 0'>%1 &nbsp;<a href='f:%2' style='color:#e0e6ec; text-decoration:none'><b>%3</b></a>"
                              "<br><span style='color:#8a949e'>%4 · %5 · %6%7</span></p>")
                   .arg(pill(severityText(f.severity), severityColor(f.severity)))
                   .arg(i)
                   .arg(esc(f.title), d.timeText(f.t), QString::fromUtf8(stateName(f.state)), categoryText(f.category),
                        f.count > 1 ? QStringLiteral(" · %1 times").arg(f.count) : QString());
        ++shown;
    }
    if (d.findings.empty()) top = QStringLiteral("<p style='color:%1; font-size:15px'><b>✓ Nothing to report.</b></p>").arg(kGood.name());
    top += QStringLiteral("<p><a href='all' style='color:#64b5f6'>All %1 findings →</a></p>").arg(d.findings.size());
    topProblems_->setText(top);

    // The file.
    auto row = [](const QString& k, const QString& v) {
        return QStringLiteral("<tr><td style='color:#8a949e; padding-right:14px'>%1</td><td>%2</td></tr>").arg(k, v);
    };
    QString info = QStringLiteral("<table cellspacing='0' cellpadding='2'>");
    info += row(QStringLiteral("File"), esc(d.path));
    info += row(QStringLiteral("Kind"), d.kindText());
    if (d.kind == LogData::Kind::SdLog) {
        info += row(QStringLiteral("Session"), QStringLiteral("%1 · firmware %2 · protocol v%3")
                                                   .arg(QString::number(d.sessionId, 16).rightJustified(8, QLatin1Char('0')),
                                                        esc(d.firmware.isEmpty() ? QStringLiteral("?") : d.firmware))
                                                   .arg(d.protocolVersion));
        info += row(QStringLiteral("PCU clock"), d.startUnixMs ? QDateTime::fromMSecsSinceEpoch(d.startUnixMs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
                                                               : QStringLiteral("not set"));
    }
    info += row(QStringLiteral("Length"), QStringLiteral("%1 s, %2 samples, %3 MB").arg(d.duration(), 0, 'f', 3).arg(d.samplesRead).arg(d.fileBytes / 1048576.0, 0, 'f', 1));
    if (d.t0 >= 0) info += row(QStringLiteral("T0"), QStringLiteral("%1 s from the start of the log").arg(d.t0, 0, 'f', 3));
    info += row(QStringLiteral("Limits"), esc(d.limitsText));
    if (d.kind == LogData::Kind::SdLog) {
        info += row(QStringLiteral("Data"), QStringLiteral("%1 records lost · %2 broken bytes · %3 ms late outside SAFE")
                                                .arg(d.lostRecords)
                                                .arg(d.skippedBytes)
                                                .arg(d.missingSamples));
        if (d.linkRecords)
            info += row(QStringLiteral("Link"), QStringLiteral("longest heartbeat gap %1 ms · %2 bad packets").arg(d.maxHeartbeatGapMs).arg(d.badPackets));
    }
    fileInfo_->setText(info + QStringLiteral("</table>"));
}

// --------------------------------------------------------------- Problems

QWidget* ViewerWindow::buildProblems() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->setContentsMargins(4, 8, 4, 4);
    auto* bar = new QHBoxLayout;
    const char* names[] = {"Critical", "Warnings", "Notes"};
    for (int i = 0; i < 3; ++i) {
        sevBox_[i] = new QCheckBox(QString::fromUtf8(names[i]));
        sevBox_[i]->setChecked(true);
        sevBox_[i]->setStyleSheet(QStringLiteral("color:%1; font-weight:bold;").arg(severityColor(static_cast<Severity>(i)).name()));
        bar->addWidget(sevBox_[i]);
    }
    bar->addSpacing(16);
    category_ = new QComboBox;
    category_->addItem(QStringLiteral("All kinds"), -1);
    for (int c = 0; c <= static_cast<int>(Category::Config); ++c) category_->addItem(categoryText(static_cast<Category>(c)), c);
    bar->addWidget(category_);
    problemSearch_ = new QLineEdit;
    problemSearch_->setPlaceholderText(QStringLiteral("Search the problems …"));
    problemSearch_->setClearButtonEnabled(true);
    bar->addWidget(problemSearch_, 1);
    l->addLayout(bar);

    auto* split = new QSplitter(Qt::Vertical);
    problems_ = makeTree({QStringLiteral("Severity"), QStringLiteral("Time"), QStringLiteral("State"), QStringLiteral("Kind"),
                          QStringLiteral("×"), QStringLiteral("Problem")});
    problems_->setSortingEnabled(false);
    split->addWidget(problems_);
    auto* detail = new QWidget;
    auto* dl = new QVBoxLayout(detail);
    dl->setContentsMargins(0, 6, 0, 0);
    problemDetail_ = new QTextBrowser;
    problemDetail_->setOpenLinks(false);
    dl->addWidget(problemDetail_, 1);
    problemPlot_ = flatButton(QStringLiteral("📈  Show on the plot"), QStringLiteral("Open the Plots tab at this moment with the channel"));
    problemPlot_->setEnabled(false);
    auto* bl = new QHBoxLayout;
    bl->addWidget(problemPlot_);
    bl->addStretch(1);
    dl->addLayout(bl);
    split->addWidget(detail);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    l->addWidget(split, 1);

    auto apply = [this] {
        if (logs_.empty()) return;
        const LogData& d = *logs_[0];
        const int cat = category_->currentData().toInt();
        const QString q = problemSearch_->text();
        for (int i = 0; i < problems_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* it = problems_->topLevelItem(i);
            const Finding& f = d.findings[static_cast<size_t>(it->data(0, Qt::UserRole).toInt())];
            bool show = sevBox_[static_cast<int>(f.severity)]->isChecked();
            show = show && (cat < 0 || static_cast<int>(f.category) == cat);
            show = show && (q.isEmpty() || f.title.contains(q, Qt::CaseInsensitive) || f.detail.contains(q, Qt::CaseInsensitive));
            it->setHidden(!show);
        }
    };
    for (QCheckBox* b : sevBox_) connect(b, &QCheckBox::toggled, this, apply);
    connect(category_, &QComboBox::currentIndexChanged, this, apply);
    connect(problemSearch_, &QLineEdit::textChanged, this, apply);
    connect(problems_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* it) {
        if (!it || logs_.empty()) return;
        const LogData& d = *logs_[0];
        const Finding& f = d.findings[static_cast<size_t>(it->data(0, Qt::UserRole).toInt())];
        QString when = d.timeText(f.t);
        if (f.tEnd > f.t) when += QStringLiteral(" → %1 (%2 s)").arg(d.timeText(f.tEnd)).arg(f.tEnd - f.t, 0, 'f', 3);
        problemDetail_->setHtml(
            QStringLiteral("<p>%1 &nbsp;<span style='font-size:15px'><b>%2</b></span></p>"
                           "<p style='color:#8a949e'>%3 · %4 · in %5%6%7</p><p style='font-size:13px'>%8</p>")
                .arg(pill(severityText(f.severity), severityColor(f.severity)), esc(f.title), categoryText(f.category), when,
                     QString::fromUtf8(stateName(f.state)),
                     f.count > 1 ? QStringLiteral(" · happened %1 times (merged when less than 1 s apart)").arg(f.count) : QString(),
                     f.series >= 0 ? QStringLiteral(" · channel %1").arg(esc(seriesLabel(f.series))) : QString(), esc(f.detail)));
        problemPlot_->setEnabled(true);
    });
    auto plotIt = [this] {
        QTreeWidgetItem* it = problems_->currentItem();
        if (!it || logs_.empty()) return;
        const Finding& f = logs_[0]->findings[static_cast<size_t>(it->data(0, Qt::UserRole).toInt())];
        const double end = f.tEnd > f.t ? f.tEnd : f.t;
        const double pad = std::max(1.5, (end - f.t) * 0.25);
        plotSpan(f.t - pad, end + pad, f.series >= 0 ? QVector<int>{f.series} : QVector<int>{}, f.t);
    };
    connect(problemPlot_, &QPushButton::clicked, this, plotIt);
    connect(problems_, &QTreeWidget::itemDoubleClicked, this, plotIt);
    return w;
}

void ViewerWindow::fillProblems() {
    const LogData& d = *logs_[0];
    problems_->clear();
    problemDetail_->setHtml(QStringLiteral("<p style='color:#8a949e'>Pick a problem for its details. Double-click: show it on the plot.</p>"));
    problemPlot_->setEnabled(false);
    const char* names[] = {"Critical", "Warnings", "Notes"};
    for (int i = 0; i < 3; ++i) sevBox_[i]->setText(QStringLiteral("%1 (%2)").arg(QString::fromUtf8(names[i])).arg(d.count(static_cast<Severity>(i))));
    for (size_t i = 0; i < d.findings.size(); ++i) {
        const Finding& f = d.findings[i];
        auto* it = new Row(problems_);
        it->setData(0, Qt::UserRole, static_cast<int>(i));
        it->setText(0, QStringLiteral("● ") + severityText(f.severity));
        it->setForeground(0, severityColor(f.severity));
        QFont b = it->font(0);
        b.setBold(true);
        it->setFont(0, b);
        it->setText(1, d.timeText(f.t));
        it->setText(2, QString::fromUtf8(stateName(f.state)));
        it->setForeground(2, fmt::stateColor(f.state).lighter(150));
        it->setText(3, categoryText(f.category));
        it->setText(4, f.count > 1 ? QString::number(f.count) : QString());
        it->setText(5, f.title);
        it->setToolTip(5, f.detail);
        if (f.severity == Severity::Critical) it->setFont(5, b);
    }
    for (int c = 0; c < 5; ++c) problems_->resizeColumnToContents(c);
    if (problems_->topLevelItemCount()) problems_->setCurrentItem(problems_->topLevelItem(0));
}

void ViewerWindow::showFinding(int index) {
    tabs_->setCurrentIndex(TabProblems);
    for (int i = 0; i < problems_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = problems_->topLevelItem(i);
        if (it->data(0, Qt::UserRole).toInt() != index) continue;
        it->setHidden(false);
        problems_->setCurrentItem(it);
        problems_->scrollToItem(it);
        return;
    }
}

// ------------------------------------------------------------------ Plots

QWidget* ViewerWindow::buildPlots() {
    auto* split = new QSplitter(Qt::Horizontal);
    auto* left = new QWidget;
    auto* ll = new QVBoxLayout(left);
    ll->setContentsMargins(4, 8, 4, 4);
    ll->addWidget(heading(QStringLiteral("QUICK SETS  ·  hover for what each shows")));
    auto* pre = new QGridLayout;
    pre->setSpacing(4);
    int k = 0;
    for (const Preset& p : presets()) {
        auto* b = flatButton(p.name, QStringLiteral("<b>%1</b><br>%2<br><br><i>Look for:</i> %3").arg(p.name.toHtmlEscaped(), p.what.toHtmlEscaped(),
                                                                                                    p.lookFor.toHtmlEscaped()));
        const int index = k;
        connect(b, &QPushButton::clicked, this, [this, index] { showPreset(index); });
        pre->addWidget(b, k / 3, k % 3);
        ++k;
    }
    auto* clear = flatButton(QStringLiteral("Clear"));
    connect(clear, &QPushButton::clicked, this, [this] {
        picker_->setChecked({});
        presetHelp_->clear();
        presetHelp_->hide();
    });
    pre->addWidget(clear, k / 3, k % 3);
    ll->addLayout(pre);
    presetHelp_ = new QLabel;
    presetHelp_->setObjectName(QStringLiteral("help"));
    presetHelp_->setWordWrap(true);
    presetHelp_->setTextFormat(Qt::RichText);
    presetHelp_->hide();
    ll->addWidget(presetHelp_);
    ll->addWidget(heading(QStringLiteral("CHANNELS  ·  tick to plot")));
    picker_ = new ChannelPicker;
    ll->addWidget(picker_, 1);
    split->addWidget(left);

    auto* right = new QWidget;
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(4, 8, 4, 4);

    // Against time | X–Y
    auto* modeBar = new QHBoxLayout;
    modeBar->setSpacing(0);
    auto* timeMode = new QPushButton(QStringLiteral("Against time"));
    auto* xyMode = new QPushButton(QStringLiteral("X–Y: one against another"));
    timeMode->setObjectName(QStringLiteral("segLeft"));
    xyMode->setObjectName(QStringLiteral("segRight"));
    for (QPushButton* b : {timeMode, xyMode}) {
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        modeBar->addWidget(b);
    }
    timeMode->setChecked(true);
    auto* modes = plotModes_ = new QButtonGroup(right);
    modes->setExclusive(true);
    modes->addButton(timeMode, 0);
    modes->addButton(xyMode, 1);
    modeBar->addStretch(1);
    rl->addLayout(modeBar);

    plotStack_ = new QStackedWidget;
    rl->addWidget(plotStack_, 1);

    // Page 0: against time.
    auto* timePage = new QWidget;
    auto* tl = new QVBoxLayout(timePage);
    tl->setContentsMargins(0, 6, 0, 0);
    auto* bar = new QHBoxLayout;
    auto* all = flatButton(QStringLiteral("Whole log"), QStringLiteral("Double-click on the plot does the same"));
    auto* burn = flatButton(QStringLiteral("Burn"), QStringLiteral("T-3 s to 4 s after the end of the burn"));
    auto* in = flatButton(QStringLiteral("＋"), QStringLiteral("Zoom in (mouse wheel)"));
    auto* out = flatButton(QStringLiteral("－"), QStringLiteral("Zoom out (mouse wheel)"));
    fromT0_ = new QCheckBox(QStringLiteral("Time from T0"));
    limitLines_ = new QCheckBox(QStringLiteral("Abort limits"));
    limitLines_->setChecked(true);
    auto* hint = new QLabel(QStringLiteral("wheel: zoom · drag: move · right-drag: zoom to span · double-click: whole log"));
    hint->setStyleSheet(QStringLiteral("color:#7d8894;"));
    for (QWidget* x : {static_cast<QWidget*>(all), static_cast<QWidget*>(burn), static_cast<QWidget*>(in), static_cast<QWidget*>(out)}) bar->addWidget(x);
    bar->addSpacing(12);
    bar->addWidget(fromT0_);
    bar->addWidget(limitLines_);
    bar->addStretch(1);
    bar->addWidget(hint);
    tl->addLayout(bar);
    plot_ = new TimePlot;
    tl->addWidget(plot_, 1);
    plotStack_->addWidget(timePage);

    // Page 1: X–Y.
    auto* xyPage = new QWidget;
    auto* xl = new QVBoxLayout(xyPage);
    xl->setContentsMargins(0, 6, 0, 0);
    auto* xbar = new QHBoxLayout;
    xyPreset_ = new QComboBox;
    xyPreset_->addItem(QStringLiteral("Ready-made…"));
    for (const XyPreset& p : xyPresets()) xyPreset_->addItem(p.name);
    xyX_ = new QComboBox;
    xyY_ = new QComboBox;
    for (int s = 0; s < kSeriesCount; ++s) {
        xyX_->addItem(seriesLabel(s), s);
        xyY_->addItem(seriesLabel(s), s);
    }
    for (QComboBox* c : {xyX_, xyY_}) {
        c->setMaxVisibleItems(24);
        c->setMinimumContentsLength(22);
        c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    }
    xyDiag_ = new QCheckBox(QStringLiteral("y = x line"));
    xbar->addWidget(xyPreset_);
    xbar->addSpacing(10);
    xbar->addWidget(new QLabel(QStringLiteral("X")));
    xbar->addWidget(xyX_, 1);
    xbar->addWidget(new QLabel(QStringLiteral("Y")));
    xbar->addWidget(xyY_, 1);
    xbar->addWidget(xyDiag_);
    xl->addLayout(xbar);
    xySpan_ = new QLabel;
    xySpan_->setStyleSheet(QStringLiteral("color:#7d8894;"));
    xl->addWidget(xySpan_);
    xy_ = new XYPlot;
    xl->addWidget(xy_, 1);
    xyHelp_ = new QLabel;
    xyHelp_->setObjectName(QStringLiteral("help"));
    xyHelp_->setWordWrap(true);
    xyHelp_->hide();
    xl->addWidget(xyHelp_);
    plotStack_->addWidget(xyPage);

    split->addWidget(right);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes({320, 1200});

    connect(modes, &QButtonGroup::idClicked, plotStack_, &QStackedWidget::setCurrentIndex);
    connect(picker_, &ChannelPicker::changed, this, &ViewerWindow::updatePlot);
    connect(all, &QPushButton::clicked, plot_, &TimePlot::fitAll);
    connect(burn, &QPushButton::clicked, this, [this] {
        if (logs_.empty()) return;
        const LogData& d = *logs_[0];
        if (d.t0 < 0) {
            statusBar()->showMessage(QStringLiteral("No burn in this log."), 4000);
            return;
        }
        plot_->setView(d.t0 - 3, (d.burnEnd > 0 ? d.burnEnd : d.t0 + d.stageSeconds) + 4);
    });
    connect(in, &QPushButton::clicked, this, [this] { plot_->zoom(0.6); });
    connect(out, &QPushButton::clicked, this, [this] { plot_->zoom(1.6); });
    connect(fromT0_, &QCheckBox::toggled, this, &ViewerWindow::updatePlot);
    connect(limitLines_, &QCheckBox::toggled, this, &ViewerWindow::updatePlot);

    // X–Y follows the span of the time plot.
    connect(plot_, &TimePlot::viewChanged, this, [this](double a, double b) {
        xy_->setSpan(a, b);
        if (logs_.empty()) return;
        const LogData& d = *logs_[0];
        xySpan_->setText(QStringLiteral("Samples from %1 to %2 — the span of the time plot: zoom there (or press Burn) to choose it.")
                             .arg(d.timeText(std::max(a, 0.0)), d.timeText(std::min(b, d.duration()))));
    });
    connect(xyPreset_, &QComboBox::activated, this, [this](int i) {
        if (i <= 0 || i > xyPresets().size()) return;
        const XyPreset& p = xyPresets()[i - 1];
        const QSignalBlocker b1(xyX_), b2(xyY_), b3(xyDiag_);
        xyX_->setCurrentIndex(p.x);
        xyY_->setCurrentIndex(p.y);
        xyDiag_->setChecked(p.diagonal);
        xy_->setSeries(p.x, p.y);
        xy_->setDiagonal(p.diagonal);
        xyHelp_->setText(QStringLiteral("<b>Look for:</b> %1").arg(p.lookFor.toHtmlEscaped()));
        xyHelp_->show();
    });
    auto manual = [this] {
        xy_->setSeries(xyX_->currentIndex(), xyY_->currentIndex());
        xy_->setDiagonal(xyDiag_->isChecked());
        const QSignalBlocker b(xyPreset_);
        xyPreset_->setCurrentIndex(0);
        xyHelp_->hide();
    };
    connect(xyX_, &QComboBox::activated, this, manual);
    connect(xyY_, &QComboBox::activated, this, manual);
    connect(xyDiag_, &QCheckBox::toggled, this, [this](bool on) { xy_->setDiagonal(on); });
    return split;
}

void ViewerWindow::showPreset(int index) {
    if (index < 0 || index >= presets().size()) return;
    const Preset& p = presets()[index];
    picker_->setChecked(p.series);
    presetHelp_->setText(QStringLiteral("<b>%1:</b> %2<br><span style='color:#9fd3ff'><b>Look for:</b> %3</span>")
                             .arg(p.name.toHtmlEscaped(), p.what.toHtmlEscaped(), p.lookFor.toHtmlEscaped()));
    presetHelp_->show();
}

void ViewerWindow::updatePlot() {
    if (logs_.empty()) return;
    const LogData& d = *logs_[0];
    QVector<TimePlot::Trace> traces;
    for (int s : picker_->checked()) traces.push_back({&d, s, picker_->color(s), 0, {}});
    plot_->setTraces(traces);
    QVector<TimePlot::Marker> m;
    if (d.t0 >= 0) m.push_back({d.t0, kGood, QStringLiteral("T0")});
    for (const auto& a : d.aborts) m.push_back({a.t, kCritical, QStringLiteral("ABORT")});
    if (markerT_ >= 0) m.push_back({markerT_, QColor(0xff, 0xd5, 0x4f), QStringLiteral("▼ here")});
    plot_->setMarkers(m);
    plot_->setAxis(d.t0 >= 0 ? d.t0 : 0, d.t0 >= 0 && fromT0_->isChecked());
    plot_->setLimitLines(limitLines_->isChecked());
}

void ViewerWindow::plotSpan(double t0, double t1, const QVector<int>& add, double marker) {
    if (logs_.empty()) return;
    QVector<int> s = picker_->checked();
    for (int a : add)
        if (!s.contains(a)) s.prepend(a);
    if (s != picker_->checked()) picker_->setChecked(s);
    markerT_ = marker;
    updatePlot();
    tabs_->setCurrentIndex(TabPlots);
    plotModes_->button(0)->setChecked(true);
    plotStack_->setCurrentIndex(0);
    plot_->setView(t0, t1);
    plot_->setFocus();
}

// ----------------------------------------------------------------- Events

QWidget* ViewerWindow::buildEvents() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->setContentsMargins(4, 8, 4, 4);
    auto* bar = new QHBoxLayout;
    for (int k = 0; k <= EventRow::Actuators; ++k) {
        auto* b = new QCheckBox(eventKindText(static_cast<EventRow::Kind>(k)));
        b->setChecked(k != EventRow::Link);
        eventKinds_ << b;
        bar->addWidget(b);
    }
    bar->addSpacing(12);
    eventsWarnOnly_ = new QCheckBox(QStringLiteral("Warnings only"));
    bar->addWidget(eventsWarnOnly_);
    eventSearch_ = new QLineEdit;
    eventSearch_->setPlaceholderText(QStringLiteral("Search …"));
    eventSearch_->setClearButtonEnabled(true);
    bar->addWidget(eventSearch_, 1);
    l->addLayout(bar);
    events_ = makeTree({QStringLiteral("Time"), QStringLiteral("State"), QStringLiteral("Kind"), QStringLiteral("What")});
    l->addWidget(events_, 1);
    auto* hint = new QLabel(QStringLiteral("Double-click a row: the plot at that moment."));
    hint->setStyleSheet(QStringLiteral("color:#8a949e;"));
    l->addWidget(hint);

    auto apply = [this] {
        if (logs_.empty()) return;
        const LogData& d = *logs_[0];
        const QString q = eventSearch_->text();
        for (int i = 0; i < events_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* it = events_->topLevelItem(i);
            const EventRow& e = d.events[static_cast<size_t>(it->data(0, Qt::UserRole).toInt())];
            bool show = eventKinds_[e.kind]->isChecked();
            show = show && (!eventsWarnOnly_->isChecked() || e.severity != Severity::Info);
            show = show && (q.isEmpty() || e.text.contains(q, Qt::CaseInsensitive));
            it->setHidden(!show);
        }
    };
    for (QCheckBox* b : eventKinds_) connect(b, &QCheckBox::toggled, this, apply);
    connect(eventsWarnOnly_, &QCheckBox::toggled, this, apply);
    connect(eventSearch_, &QLineEdit::textChanged, this, apply);
    connect(events_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        if (logs_.empty()) return;
        const double t = logs_[0]->events[static_cast<size_t>(it->data(0, Qt::UserRole).toInt())].t;
        plotSpan(t - 2, t + 2, {}, t);
    });
    eventsApply_ = apply;
    return w;
}

void ViewerWindow::fillEvents() {
    const LogData& d = *logs_[0];
    events_->clear();
    QList<QTreeWidgetItem*> items;
    items.reserve(static_cast<int>(d.events.size()));
    for (size_t i = 0; i < d.events.size(); ++i) {
        const EventRow& e = d.events[i];
        auto* it = new QTreeWidgetItem;
        it->setData(0, Qt::UserRole, static_cast<int>(i));
        it->setText(0, d.timeText(e.t));
        const State s = d.stateAt(e.t);
        it->setText(1, QString::fromUtf8(stateName(s)));
        it->setForeground(1, fmt::stateColor(s).lighter(150));
        it->setText(2, eventKindText(e.kind));
        it->setText(3, e.text);
        if (e.severity != Severity::Info) {
            it->setForeground(3, severityColor(e.severity));
            it->setForeground(2, severityColor(e.severity));
        } else if (e.kind == EventRow::State) {
            QFont b = it->font(3);
            b.setBold(true);
            it->setFont(3, b);
        }
        items << it;
    }
    events_->addTopLevelItems(items);
    for (int c = 0; c < 3; ++c) events_->resizeColumnToContents(c);
    if (eventsApply_) eventsApply_();
}

// --------------------------------------------------------------- Channels

QWidget* ViewerWindow::buildChannels() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->setContentsMargins(4, 8, 4, 4);
    channels_ = makeTree({QStringLiteral("Tag"), QStringLiteral("Name"), QStringLiteral("Unit"), QStringLiteral("Role"),
                          QStringLiteral("Wired to"), QStringLiteral("Min"), QStringLiteral("Max"), QStringLiteral("Mean"),
                          QStringLiteral("Burn min"), QStringLiteral("Burn max"), QStringLiteral("Burn mean"),
                          QStringLiteral("Faulty"), QStringLiteral("Note")});
    channels_->setSortingEnabled(true);
    l->addWidget(channels_, 1);
    auto* hint = new QLabel(QStringLiteral("Healthy samples only. Burn = START and MAINSTAGE. Click a header to sort; double-click a row to plot it."));
    hint->setStyleSheet(QStringLiteral("color:#8a949e;"));
    l->addWidget(hint);
    connect(channels_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        if (logs_.empty()) return;
        const LogData& d = *logs_[0];
        const int s = it->data(0, Qt::UserRole).toInt();
        markerT_ = -1;
        QVector<int> sel = picker_->checked();
        if (!sel.contains(s)) sel.prepend(s);
        picker_->setChecked(sel);
        tabs_->setCurrentIndex(TabPlots);
        if (d.t0 >= 0) plot_->setView(d.t0 - 3, (d.burnEnd > 0 ? d.burnEnd : d.t0 + d.stageSeconds) + 4);
        else plot_->fitAll();
    });
    return w;
}

void ViewerWindow::fillChannels() {
    const LogData& d = *logs_[0];
    channels_->setSortingEnabled(false);
    channels_->clear();
    for (int c = 0; c < kChannelCount; ++c) {
        const ChannelStats& st = d.stats[static_cast<size_t>(c)];
        auto* it = new Row(channels_);
        it->setData(0, Qt::UserRole, c);
        it->setNumber(0, c, seriesTag(c));  // sorts in channel-table order
        it->setTextAlignment(0, Qt::AlignLeft | Qt::AlignVCenter);
        it->setText(1, seriesName(c));
        it->setText(2, seriesUnit(c));
        it->setText(3, roleText(kChannels[c].role));
        it->setText(4, QStringLiteral("%1 · %2").arg(QString::fromUtf8(kChannels[c].daq), QString::fromUtf8(signalText(kChannels[c].signal))));
        const int dec = fmt::decimals(c);
        auto put = [&](int col, bool have, double v) {
            if (have) it->setNumber(col, v, QString::number(v, 'f', dec));
            else it->setNumber(col, -1e300, QStringLiteral("—"));
        };
        put(5, st.n, st.min);
        put(6, st.n, st.max);
        put(7, st.n, st.mean());
        put(8, st.hotN, st.hotMin);
        put(9, st.hotN, st.hotMax);
        put(10, st.hotN, st.hotMean());
        const double bad = d.samplesRead ? 100.0 * static_cast<double>(st.badSamples) / static_cast<double>(d.samplesRead) : 0.0;
        it->setNumber(11, bad, st.badSamples ? QStringLiteral("%1 %").arg(bad, 0, 'f', bad < 1 ? 2 : 1) : QString());
        QString note;
        if (st.allNotFitted && st.notFitted) note = QStringLiteral("not fitted");
        else if (st.badSamples) note = QStringLiteral("faulty at times");
        it->setText(12, note);
        if (st.allNotFitted && st.notFitted)
            for (int k = 0; k < 13; ++k) it->setForeground(k, QColor(0x66, 0x70, 0x7a));
        if (st.badSamples) {
            it->setForeground(11, kWarning);
            it->setForeground(12, kWarning);
            it->setForeground(0, kWarning);
        }
    }
    channels_->setSortingEnabled(true);
    channels_->sortItems(0, Qt::AscendingOrder);
    for (int c = 0; c < 12; ++c) channels_->resizeColumnToContents(c);
}

// ----------------------------------------------------------------- Limits

QWidget* ViewerWindow::buildLimits() {
    auto* w = new QWidget;
    auto* l = new QVBoxLayout(w);
    l->setContentsMargins(4, 8, 4, 4);
    limitsHead_ = new QLabel;
    limitsHead_->setTextFormat(Qt::RichText);
    l->addWidget(limitsHead_);
    limits_ = makeTree({QStringLiteral("Limit"), QStringLiteral("Low"), QStringLiteral("High"), QStringLiteral("Active in"),
                        QStringLiteral("Needs"), QStringLiteral("Closest value"), QStringLiteral("Margin"),
                        QStringLiteral("% of range"), QStringLiteral("When"), QStringLiteral("Near"), QStringLiteral("Over"),
                        QStringLiteral("Note")});
    limits_->setSortingEnabled(true);
    l->addWidget(limits_, 1);
    auto* hint = new QLabel(QStringLiteral(
        "Margin: how far inside the limit the value stayed at its closest (the PCU's vote for redundant sensors). "
        "Near: within 5 % of the sensor range, as the console shows amber. Double-click: plot it there."));
    hint->setWordWrap(true);
    hint->setStyleSheet(QStringLiteral("color:#8a949e;"));
    l->addWidget(hint);
    connect(limits_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it) {
        if (logs_.empty()) return;
        const LimitUse& u = logs_[0]->limitUse[static_cast<size_t>(it->data(0, Qt::UserRole).toInt())];
        if (u.channel < 0) return;
        QVector<int> add{u.channel};
        const uint8_t g = groupOf(static_cast<uint8_t>(u.channel));
        if (g != kNoGroup)
            for (uint8_t m = 1; m < kGroups[g].count; ++m) add << kGroups[g].member[m];
        const double t = u.closestT >= 0 ? u.closestT : logs_[0]->t0;
        if (t >= 0) plotSpan(t - 3, t + 3, add, u.closestT);
        else plotSpan(0, logs_[0]->duration(), add);
    });
    return w;
}

void ViewerWindow::fillLimits() {
    const LogData& d = *logs_[0];
    limitsHead_->setText(QStringLiteral("<b>Limits in use:</b> %1").arg(esc(d.limitsText)));
    limits_->setSortingEnabled(false);
    limits_->clear();
    for (size_t i = 0; i < d.limitUse.size(); ++i) {
        const LimitUse& u = d.limitUse[i];
        auto* it = new Row(limits_);
        it->setData(0, Qt::UserRole, static_cast<int>(i));
        it->setText(0, u.tag);
        const int c = u.channel;
        it->setText(1, u.low > -kNoLimit ? QString::number(u.low, 'g', 6) : QString());
        it->setText(2, u.high < kNoLimit ? QString::number(u.high, 'g', 6) : QString());
        it->setText(3, statesText(u.states));
        it->setNumber(4, u.persistMs, u.persistStartMs ? QStringLiteral("%1 ms (START %2)").arg(u.persistMs).arg(u.persistStartMs)
                                                       : QStringLiteral("%1 ms").arg(u.persistMs));
        if (u.watched && u.closestT >= 0) {
            it->setText(5, c >= 0 ? fmt::value(c, u.closestValue) : QString::number(static_cast<double>(u.closestValue)));
            it->setNumber(6, u.closest, c >= 0 ? fmt::value(c, static_cast<float>(u.closest)) : QString::number(u.closest));
            it->setNumber(7, u.closestFrac * 100, QStringLiteral("%1 %").arg(u.closestFrac * 100, 0, 'f', 1));
            it->setText(8, QStringLiteral("%1 · %2").arg(d.timeText(u.closestT), QString::fromUtf8(stateName(u.closestState))));
        } else {
            it->setNumber(7, 1e9, QString());
        }
        it->setNumber(9, u.nearS, u.nearS > 0 ? QStringLiteral("%1 s").arg(u.nearS, 0, 'f', 2) : QString());
        it->setNumber(10, u.overS, u.overS > 0 ? QStringLiteral("%1 s").arg(u.overS, 0, 'f', 3) : QString());
        QStringList note;
        if (u.bypassed) note << QStringLiteral("BYPASS (off)");
        if (u.placeholder) note << QStringLiteral("placeholder number");
        if (!u.watched && !u.bypassed) note << QStringLiteral("never active in this log");
        it->setText(11, note.join(QStringLiteral(" · ")));
        QColor fg;
        if (u.overS > 0) fg = kCritical;
        else if (u.nearS > 0) fg = kWarning;
        else if (u.bypassed) fg = QColor(0xff, 0x8a, 0x65);
        else if (!u.watched) fg = QColor(0x66, 0x70, 0x7a);
        if (fg.isValid())
            for (int k = 0; k < 12; ++k) it->setForeground(k, fg);
    }
    limits_->setSortingEnabled(true);
    limits_->sortItems(7, Qt::AscendingOrder);
    for (int c = 0; c < 11; ++c) limits_->resizeColumnToContents(c);
}

// ---------------------------------------------------------------- Compare

QWidget* ViewerWindow::buildCompare() {
    auto* split = new QSplitter(Qt::Horizontal);
    auto* left = new QWidget;
    auto* ll = new QVBoxLayout(left);
    ll->setContentsMargins(4, 8, 4, 4);
    ll->addWidget(heading(QStringLiteral("LOGS  ·  tick to show")));
    compareList_ = new QListWidget;
    compareList_->setMaximumHeight(170);
    ll->addWidget(compareList_);
    auto* bl = new QHBoxLayout;
    auto* add = flatButton(QStringLiteral("➕ Add log…"));
    auto* remove = flatButton(QStringLiteral("Remove"), QStringLiteral("Remove the selected log (not the one shown in the other tabs)"));
    bl->addWidget(add);
    bl->addWidget(remove);
    ll->addLayout(bl);
    auto* al = new QHBoxLayout;
    al->addWidget(new QLabel(QStringLiteral("Line up at")));
    align_ = new QComboBox;
    align_->addItem(QStringLiteral("T0 (first START)"));
    align_->addItem(QStringLiteral("start of each log"));
    al->addWidget(align_, 1);
    ll->addLayout(al);
    ll->addWidget(heading(QStringLiteral("CHANNELS")));
    comparePicker_ = new ChannelPicker;
    ll->addWidget(comparePicker_, 1);
    split->addWidget(left);

    auto* right = new QWidget;
    auto* rl = new QVBoxLayout(right);
    rl->setContentsMargins(4, 8, 4, 4);
    auto* hint = new QLabel(QStringLiteral("One colour per log. Add logs with ➕ or drag several files onto the window."));
    hint->setStyleSheet(QStringLiteral("color:#8a949e;"));
    rl->addWidget(hint);
    comparePlot_ = new TimePlot;
    comparePlot_->setEmptyText(QStringLiteral("Tick a log and a channel on the left"));
    rl->addWidget(comparePlot_, 1);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({320, 1200});

    connect(add, &QPushButton::clicked, this, &ViewerWindow::addCompareDialog);
    connect(remove, &QPushButton::clicked, this, [this] {
        const int row = compareList_->currentRow();
        if (row <= 0 || row >= static_cast<int>(logs_.size())) return;
        logs_.erase(logs_.begin() + row);
        fillCompareList();
        updateCompare();
    });
    connect(compareList_, &QListWidget::itemChanged, this, [this] { updateCompare(); });
    connect(align_, &QComboBox::currentIndexChanged, this, [this] {
        updateCompare();
        comparePlot_->fitAll();
    });
    connect(comparePicker_, &ChannelPicker::changed, this, &ViewerWindow::updateCompare);
    return split;
}

QString ViewerWindow::logName(size_t i) const {
    const LogData& d = *logs_[i];
    QString base = QFileInfo(d.path).completeBaseName();  // not const: returned by move
    bool clash = false, sameSession = false;
    for (size_t k = 0; k < logs_.size(); ++k) {
        if (k == i || QFileInfo(logs_[k]->path).completeBaseName() != base) continue;
        clash = true;
        if (logs_[k]->sessionId == d.sessionId) sameSession = true;
    }
    if (!clash) return base;
    // Every card starts at LOG0001: tell them apart by the session (or the folder).
    if (d.sessionId && !sameSession) return QStringLiteral("%1·%2").arg(base, QString::number(d.sessionId, 16).toUpper().rightJustified(8, QLatin1Char('0')).left(4));
    return QStringLiteral("%1/%2").arg(QFileInfo(d.path).absoluteDir().dirName(), base);
}

void ViewerWindow::fillCompareList() {
    compareList_->blockSignals(true);
    QVector<bool> was;
    for (int i = 0; i < compareList_->count(); ++i) was << (compareList_->item(i)->checkState() == Qt::Checked);
    compareList_->clear();
    for (size_t i = 0; i < logs_.size(); ++i) {
        const LogData& d = *logs_[i];
        auto* it = new QListWidgetItem(QStringLiteral("%1 — %2%3")
                                           .arg(logName(i), d.verdict().section(QStringLiteral(" — "), 0, 0),
                                                d.t0 < 0 ? QStringLiteral(" (no T0)") : QString()));
        it->setToolTip(QStringLiteral("%1\n%2").arg(d.path, d.verdict()));
        QPixmap px(14, 14);
        px.fill(seriesColor(static_cast<int>(i)));
        it->setIcon(QIcon(px));
        it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
        it->setCheckState(static_cast<int>(i) < was.size() && !was[static_cast<int>(i)] ? Qt::Unchecked : Qt::Checked);
        compareList_->addItem(it);
    }
    compareList_->blockSignals(false);
}

void ViewerWindow::updateCompare() {
    QVector<TimePlot::Trace> traces;
    const bool atT0 = align_->currentIndex() == 0;
    const QVector<int> series = comparePicker_->checked();
    for (size_t i = 0; i < logs_.size(); ++i) {
        if (static_cast<int>(i) >= compareList_->count() || compareList_->item(static_cast<int>(i))->checkState() != Qt::Checked) continue;
        const LogData& d = *logs_[i];
        const double off = atT0 && d.t0 >= 0 ? -d.t0 : 0;
        const QString name = logName(i);
        for (int j = 0; j < series.size(); ++j) {
            QColor c = seriesColor(static_cast<int>(i));
            if (j % 3 == 1) c = c.lighter(140);
            if (j % 3 == 2) c = c.darker(140);
            traces.push_back({&d, series[j], c, off, QStringLiteral("%1 %2").arg(name, seriesTag(series[j]))});
        }
    }
    const bool firstTime = comparePlot_->traces().isEmpty() && !traces.isEmpty();
    comparePlot_->setTraces(traces);
    comparePlot_->setAxis(0, atT0);
    comparePlot_->setMarkers(atT0 ? QVector<TimePlot::Marker>{{0, kGood, QStringLiteral("T0")}} : QVector<TimePlot::Marker>{});
    if (firstTime) {
        if (atT0) comparePlot_->setView(-3, 8);
        else comparePlot_->fitAll();
    }
}

// ----------------------------------------------------------------- report

QString ViewerWindow::summaryHtml(bool) const {
    const LogData& d = *logs_[0];
    QString h = QStringLiteral(
        "<!DOCTYPE html><html><head><meta charset='utf-8'><title>%1 — HELIOS 1 test report</title><style>"
        "body{font-family:Segoe UI,Arial,sans-serif;margin:24px;color:#1b1f24}h1{margin:0}h2{margin-top:28px;border-bottom:2px solid #ddd}"
        "table{border-collapse:collapse}td,th{border:1px solid #ccc;padding:4px 8px;text-align:left;vertical-align:top}"
        "th{background:#f0f2f4}.c{color:#c62828;font-weight:bold}.w{color:#b26a00;font-weight:bold}.i{color:#1565c0}"
        ".v{font-size:18px;font-weight:bold;padding:10px;border-radius:6px;margin:10px 0}"
        "</style></head><body>")
                    .arg(esc(QFileInfo(d.path).fileName()));
    const QString vbg = d.verdictLevel() == 2 ? QStringLiteral("#ffebee") : d.verdictLevel() == 1 ? QStringLiteral("#fff8e1") : QStringLiteral("#e8f5e9");
    h += QStringLiteral("<h1>HELIOS 1 test report — %1</h1><p>%2 · %3 s · %4 samples · limits: %5 · written by helios1-viewer %6</p>")
             .arg(esc(QFileInfo(d.path).fileName()), d.kindText())
             .arg(d.duration(), 0, 'f', 3)
             .arg(d.samplesRead)
             .arg(esc(d.limitsText), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")));
    h += QStringLiteral("<div class='v' style='background:%1'>%2</div>").arg(vbg, esc(d.verdict()));
    h += QStringLiteral("<h2>Key numbers</h2><table>");
    auto row = [&h](const QString& k, const QString& v) { h += QStringLiteral("<tr><th>%1</th><td>%2</td></tr>").arg(k, v); };
    row(QStringLiteral("Burn"), d.t0 >= 0 && d.burnEnd >= 0 ? QStringLiteral("%1 s (set %2 s), MAINSTAGE %3 s").arg(d.burnEnd - d.t0, 0, 'f', 3).arg(d.stageSeconds).arg(d.mainstageS, 0, 'f', 3)
                                                            : QStringLiteral("—"));
    row(QStringLiteral("Chamber pressure"), QStringLiteral("MAINSTAGE mean %1, peak %2").arg(number(d.pcMeanMainstage, 2, QStringLiteral("bar(a)")), number(d.pcPeak, 2)));
    row(QStringLiteral("Pump speed peak"), QStringLiteral("LOX %1, fuel %2").arg(number(d.loxPumpPeak, 2, QStringLiteral("krpm")), number(d.fuelPumpPeak, 2, QStringLiteral("krpm"))));
    row(QStringLiteral("Thrust peak"), number(d.thrustPeak, 3, QStringLiteral("kN")));
    row(QStringLiteral("Problems"), QStringLiteral("%1 critical, %2 warnings, %3 notes").arg(d.count(Severity::Critical)).arg(d.count(Severity::Warning)).arg(d.count(Severity::Info)));
    h += QStringLiteral("</table><h2>Sequence</h2><table><tr><th>From</th><th>State</th><th>For</th></tr>");
    for (const StateSpan& s : d.spans)
        h += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3 s</td></tr>").arg(d.timeText(s.t0), QString::fromUtf8(stateName(s.state))).arg(s.t1 - s.t0, 0, 'f', 3);
    h += QStringLiteral("</table><h2>Problems</h2><table><tr><th>Severity</th><th>Time</th><th>State</th><th>Kind</th><th>Problem</th><th>Details</th></tr>");
    for (const Finding& f : d.findings) {
        const QString cls = f.severity == Severity::Critical ? QStringLiteral("c") : f.severity == Severity::Warning ? QStringLiteral("w") : QStringLiteral("i");
        h += QStringLiteral("<tr><td class='%1'>%2</td><td>%3</td><td>%4</td><td>%5</td><td><b>%6</b>%7</td><td>%8</td></tr>")
                 .arg(cls, severityText(f.severity), d.timeText(f.t), QString::fromUtf8(stateName(f.state)), categoryText(f.category), esc(f.title),
                      f.count > 1 ? QStringLiteral(" (%1 times)").arg(f.count) : QString(), esc(f.detail));
    }
    h += QStringLiteral("</table><h2>Abort limits</h2><table><tr><th>Limit</th><th>Low</th><th>High</th><th>Active in</th><th>Closest</th><th>Margin</th><th>When</th><th>Note</th></tr>");
    for (const LimitUse& u : d.limitUse) {
        h += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td><td>%7</td><td>%8</td></tr>")
                 .arg(esc(u.tag), u.low > -kNoLimit ? QString::number(u.low, 'g', 6) : QString(), u.high < kNoLimit ? QString::number(u.high, 'g', 6) : QString(),
                      statesText(u.states),
                      u.watched && u.closestT >= 0 && u.channel >= 0 ? fmt::value(u.channel, u.closestValue) : QString(),
                      u.watched && u.closestT >= 0 ? QStringLiteral("%1 %").arg(u.closestFrac * 100, 0, 'f', 1) : QString(),
                      u.watched && u.closestT >= 0 ? d.timeText(u.closestT) : QString(),
                      u.bypassed ? QStringLiteral("BYPASS") : u.overS > 0 ? QStringLiteral("OVER %1 s").arg(u.overS, 0, 'f', 3)
                                 : u.nearS > 0 ? QStringLiteral("near %1 s").arg(u.nearS, 0, 'f', 2) : QString());
    }
    h += QStringLiteral("</table></body></html>");
    return h;
}

void ViewerWindow::saveReport() {
    if (logs_.empty()) return;
    const QFileInfo fi(logs_[0]->path);
    QString filter = QStringLiteral("PDF report with plots (*.pdf)");
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save the report"),
                                                      fi.absoluteDir().filePath(fi.completeBaseName() + QStringLiteral("_report.pdf")),
                                                      QStringLiteral("PDF report with plots (*.pdf);;Web page, no plots (*.html)"), &filter);
    if (path.isEmpty()) return;
    const bool html = path.endsWith(QStringLiteral(".html"), Qt::CaseInsensitive) || path.endsWith(QStringLiteral(".htm"), Qt::CaseInsensitive);
    QString why;
    bool ok;
    if (html) {
        QFile f(path);
        ok = f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(summaryHtml(true).toUtf8()) >= 0 && f.flush();
        if (!ok) why = f.errorString();
    } else {
        statusBar()->showMessage(QStringLiteral("Writing the PDF report …"));
        QApplication::setOverrideCursor(Qt::WaitCursor);
        ok = writePdfReport(*logs_[0], path, &why);
        QApplication::restoreOverrideCursor();
    }
    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("HELIOS 1 Log Viewer"), QStringLiteral("Cannot write %1: %2").arg(path, why));
        statusBar()->clearMessage();
        return;
    }
    statusBar()->showMessage(QStringLiteral("Report saved: %1").arg(QDir::toNativeSeparators(path)), 10000);
}

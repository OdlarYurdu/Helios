// helios1-viewer main window. Tabs:
//   Summary   how the test ended, key numbers, the states, the worst problems
//   Problems  every finding, filtered by severity / kind / text; "show on plot"
//   Plots     any channels against time, zoomable, with states and limits;
//             or one value against another (X–Y)
//   Events    the PCU's events, commands, messages and link statistics
//   Channels  min / max / mean of every channel (whole log and during the burn)
//   Limits    every abort limit and how close the test came to it
//   Compare   several logs on one plot, lined up at T0
// Files: Open (Ctrl+O), drag and drop, or on the command line.
#pragma once

#include <QMainWindow>
#include <functional>
#include <memory>
#include <vector>

#include "helios/limits.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTextBrowser;
class QTreeWidget;

namespace viewer {
class ChannelPicker;
class LogData;
class StateTimeline;
class Tile;
class TimePlot;
class XYPlot;
struct Finding;
}  // namespace viewer

class ViewerWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit ViewerWindow(const helios::Limits* csvLimits, QWidget* parent = nullptr);
    ~ViewerWindow() override;

    // The first file opened is shown; later ones go to Compare. interactive:
    // errors in a message box (else on stderr).
    bool openFile(const QString& path, bool interactive);
    void showTab(int index);

protected:
    void dragEnterEvent(QDragEnterEvent*) override;
    void dropEvent(QDropEvent*) override;

private:
    enum Tab { TabSummary, TabProblems, TabPlots, TabEvents, TabChannels, TabLimits, TabCompare };

    std::unique_ptr<viewer::LogData> load(const QString& path, bool interactive);
    void openDialog();
    void addCompareDialog();
    void saveReport();
    void showMain();  // fills every tab from logs_[0]

    QWidget* buildWelcome();
    QWidget* buildSummary();
    QWidget* buildProblems();
    QWidget* buildPlots();
    QWidget* buildEvents();
    QWidget* buildChannels();
    QWidget* buildLimits();
    QWidget* buildCompare();

    void fillSummary();
    void fillProblems();
    void fillEvents();
    void fillChannels();
    void fillLimits();
    void fillCompareList();
    QString logName(size_t i) const;  // "LOG0001", with the session when two logs share a name
    void updatePlot();
    void showPreset(int index);  // Plots tab: a quick set and what it shows
    void updateCompare();
    void showFinding(int index);
    // Plots tab: these series (added to what is plotted), the view around t0..t1.
    void plotSpan(double t0, double t1, const QVector<int>& add = {}, double marker = -1);
    QString summaryHtml(bool forReport) const;

    const helios::Limits* csvLimits_;
    std::vector<std::unique_ptr<viewer::LogData>> logs_;  // [0] shown, all of them in Compare

    QStackedWidget* stack_;
    QTabWidget* tabs_;
    QWidget* head_;
    QLabel* headTitle_;
    QLabel* headInfo_;
    QLabel* verdict_;

    // Summary
    std::vector<viewer::Tile*> tiles_;
    viewer::StateTimeline* timeline_;
    QLabel* sequence_;
    QLabel* topProblems_;
    QLabel* fileInfo_;

    // Problems
    QCheckBox* sevBox_[3];
    QComboBox* category_;
    QLineEdit* problemSearch_;
    QTreeWidget* problems_;
    QTextBrowser* problemDetail_;
    QPushButton* problemPlot_;

    // Plots
    viewer::ChannelPicker* picker_;
    viewer::TimePlot* plot_;
    QCheckBox* fromT0_;
    QCheckBox* limitLines_;
    double markerT_ = -1;
    QLabel* presetHelp_;
    QStackedWidget* plotStack_;
    QButtonGroup* plotModes_;
    viewer::XYPlot* xy_;
    QComboBox* xyPreset_;
    QComboBox* xyX_;
    QComboBox* xyY_;
    QCheckBox* xyDiag_;
    QLabel* xySpan_;
    QLabel* xyHelp_;

    // Events
    QVector<QCheckBox*> eventKinds_;
    QCheckBox* eventsWarnOnly_;
    QLineEdit* eventSearch_;
    QTreeWidget* events_;
    std::function<void()> eventsApply_;

    QTreeWidget* channels_;
    QLabel* limitsHead_;
    QTreeWidget* limits_;

    // Compare
    QListWidget* compareList_;
    QComboBox* align_;
    viewer::ChannelPicker* comparePicker_;
    viewer::TimePlot* comparePlot_;
};

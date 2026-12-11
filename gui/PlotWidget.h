// A small strip-chart: a few channels over the last N seconds.
// Drawn with QPainter, so the GUI needs only Qt Widgets.
#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

class History;

class PlotWidget : public QWidget {
    Q_OBJECT
public:
    struct Series {
        int channel;
        QColor color;
    };
    struct Line {
        double value;
        QString label;  // short: the number; the dashed red line says "abort limit"
        bool target;    // not an abort limit (e.g. "cold enough"): drawn in cyan
    };

    PlotWidget(const QString& title, const History* history, QWidget* parent = nullptr);

    void addSeries(int channel, const QColor& color) { series_.push_back({channel, color}); }
    void addLimit(double value, const QString& label, bool target = false) { limits_.push_back({value, label, target}); }
    void clearLimits() { limits_.clear(); }
    QVector<int> channels() const {
        QVector<int> c;
        for (const Series& s : series_) c << s.channel;
        return c;
    }
    // Vertical line at ground time t (History seconds): the abort.
    void setMarker(double t, const QString& label) { marker_ = t; markerLabel_ = label; haveMarker_ = true; }
    void clearMarker() { haveMarker_ = false; }
    // LINK DOWN: grey the plot and say how old the data is.
    void setStale(const QString& text) { stale_ = text; }
    // Per channel 0 clear, 1 near a limit, 2 over it (LimitView::Level); may be null.
    void setLevels(const uint8_t* levels) { levels_ = levels; }
    // The numbers in the legend: the same steady values as the rest of the
    // screen (MainWindow::pushDisplay), not the newest raw sample. The line
    // itself is drawn from the raw history. May be null: then the raw value.
    void setShown(const float* values) { shown_ = values; }
    void setRange(double lo, double hi) { lo_ = lo; hi_ = hi; }
    void setWindowSeconds(double s) { window_ = s; }

    QSize sizeHint() const override { return {420, 220}; }
    QSize minimumSizeHint() const override { return {215, 130}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString title_;
    const History* history_;
    QVector<Series> series_;
    QVector<Line> limits_;
    double lo_ = 0, hi_ = 1;
    double window_ = 30.0;
    double marker_ = 0;
    QString markerLabel_;
    bool haveMarker_ = false;
    QString stale_;
    const uint8_t* levels_ = nullptr;
    const float* shown_ = nullptr;
};

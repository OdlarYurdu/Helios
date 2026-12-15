// helios1-viewer: a zoomable time plot of whole logs.
//
// Traces are grouped by unit into lanes stacked one above the other (bar,
// krpm, °C ... each get their own y axis); all lanes share the time axis.
// Behind them: the states of the log as coloured bands, T0 and abort lines,
// and the abort limits of the plotted channels as dashed red lines.
//
//   wheel            zoom in / out around the mouse
//   left drag        pan
//   right drag       zoom to the dragged span
//   double click     whole log
//   mouse over       every trace's value at that moment
//
// Thousands of samples per pixel are drawn as min/max columns, so a 1 kHz log
// of an hour still draws at once.
#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

namespace viewer {

class LogData;

class TimePlot : public QWidget {
    Q_OBJECT
public:
    struct Trace {
        const LogData* log = nullptr;
        int series = 0;
        QColor color;
        double offset = 0;  // display x = log seconds + offset (Compare: -T0)
        QString label;      // legend; empty: the series tag
    };
    struct Marker {
        double x;
        QColor color;
        QString label;
    };

    explicit TimePlot(QWidget* parent = nullptr);

    void setTraces(const QVector<Trace>& traces);
    const QVector<Trace>& traces() const { return traces_; }
    // The log whose states are drawn behind the traces (nullptr: none).
    void setStateLog(const LogData* log, double offset = 0) { stateLog_ = log; stateOffset_ = offset; update(); }
    void setMarkers(const QVector<Marker>& m) { markers_ = m; update(); }
    // x labels: "T+1.5" from this origin when timeFromT0, else plain seconds.
    void setAxis(double origin, bool timeFromT0) { origin_ = origin; tAxis_ = timeFromT0; update(); }
    void setLimitLines(bool on) { limitLines_ = on; update(); }
    void setEmptyText(const QString& text) { emptyText_ = text; update(); }

    // The span shown, in display seconds.
    void setView(double x0, double x1);
    double viewStart() const { return x0_; }
    double viewEnd() const { return x1_; }
    void fitAll();
    void zoom(double factor);  // < 1 zooms in, around the middle

    QSize minimumSizeHint() const override { return {300, 200}; }

signals:
    void viewChanged(double x0, double x1);

protected:
    void paintEvent(QPaintEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void keyPressEvent(QKeyEvent*) override;

private:
    struct Lane {
        QString unit;
        QVector<int> traces;  // into traces_
        double lo = 0, hi = 1;
        QRectF rect;
    };
    void layoutLanes();
    void autoscale(Lane& lane) const;
    QRectF plotArea() const;
    double xToPixel(double x) const;
    double pixelToX(double px) const;
    QString xLabel(double x, double step) const;
    double fullStart() const;
    double fullEnd() const;

    QVector<Trace> traces_;
    QVector<Lane> lanes_;
    const LogData* stateLog_ = nullptr;
    double stateOffset_ = 0;
    QVector<Marker> markers_;
    double origin_ = 0;
    bool tAxis_ = false;
    bool limitLines_ = true;
    QString emptyText_;
    double x0_ = 0, x1_ = 1;

    // mouse
    bool hover_ = false;
    QPointF mouse_;
    bool panning_ = false;
    double panX0_ = 0, panX1_ = 0;
    QPointF pressPos_;
    bool selecting_ = false;
    double selFrom_ = 0;
};

}  // namespace viewer

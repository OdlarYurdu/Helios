// helios1-viewer: channels against time, one lane per unit, with the states
// behind them, the abort limits, markers and a cursor readout.
//
// Speed: the plot is drawn once into a picture and only redrawn when what it
// shows changes (channels, view, size); moving the mouse redraws the cursor
// alone. Lines are 1 px cosmetic pens: a wide antialiased pen made one paint of
// eight channels take 0.4 s (the window froze while the mouse moved).
#pragma once

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QVector>
#include <QWidget>

class QFontMetricsF;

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
        QString label;      // legend; empty: the series tag and name
    };
    struct Marker {
        double x;
        QColor color;
        QString label;
    };
    enum class Theme { Screen, Print };

    explicit TimePlot(QWidget* parent = nullptr);

    void setTraces(const QVector<Trace>& traces);
    const QVector<Trace>& traces() const { return traces_; }
    // The log whose states are drawn behind the traces (nullptr: none).
    void setStateLog(const LogData* log, double offset = 0);
    void setMarkers(const QVector<Marker>& m);
    // x labels: "T+1.5" from this origin when timeFromT0, else plain seconds.
    void setAxis(double origin, bool timeFromT0);
    void setLimitLines(bool on);
    void setEmptyText(const QString& text);

    // The span shown, in display seconds.
    void setView(double x0, double x1);
    double viewStart() const { return x0_; }
    double viewEnd() const { return x1_; }
    void fitAll();
    void zoom(double factor);  // < 1 zooms in, around the middle

    // The plot without the cursor as a picture (the PDF report): size in
    // logical pixels, drawn at scale times that.
    QImage render(const QSize& size, double scale, Theme theme);
    // The height render() needs at this width so every lane has dataHeight
    // for its lines below a legend that is not cut short.
    double heightFor(double width, double dataHeight) const;

    QSize minimumSizeHint() const override { return {300, 200}; }

signals:
    void viewChanged(double x0, double x1);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void mouseDoubleClickEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
    void keyPressEvent(QKeyEvent*) override;

private:
    struct Palette {
        QColor bg, laneBg, grid, frame, text, title, limit, limitBg, legendBg;
        bool print;
    };
    static Palette palette(Theme t);
    struct Lane {
        QString unit;
        QVector<int> traces;  // into traces_
        double lo = 0, hi = 1;
        QRectF box;   // legend and data
        QRectF rect;  // data
        int legendShown = 0;  // legend rows that fit (all, unless the plot is too small)
    };
    void layoutLanes();
    // Lane boxes in area: each legend whole, the data heights equal.
    void placeLanes(const QRectF& area, const QFontMetricsF& fm);
    void autoscale(Lane& lane) const;
    void invalidate();
    void drawBase(QPainter& p, const Palette& pal, const QFont& font);
    void drawOverlay(QPainter& p, const QFont& font);
    QRectF plotArea() const;
    double xToPixel(double x) const;
    double pixelToX(double px) const;
    QString xLabel(double x, double step) const;
    QString traceLabel(const Trace& tr) const;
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
    QSizeF canvas_;  // the size being drawn on (the widget, or render())
    double colScale_ = 1;  // device pixels per logical pixel there

    QPixmap base_;  // everything but the cursor
    bool dirty_ = true;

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

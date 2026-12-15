// helios1-viewer: one value against another (TVC position against its
// command, thrust against chamber pressure …), every sample of a time span as
// a dot in the colour of the state it was taken in. Hover a dot for its time.
#pragma once

#include <QImage>
#include <QPixmap>
#include <QVector>
#include <QWidget>

namespace viewer {

class LogData;

class XYPlot : public QWidget {
    Q_OBJECT
public:
    enum class Theme { Screen, Print };

    explicit XYPlot(QWidget* parent = nullptr);
    void setLog(const LogData* log);
    void setSeries(int x, int y);
    // The samples drawn: log seconds t0 .. t1.
    void setSpan(double t0, double t1);
    // The dashed y = x line (a value against its command); both axes share
    // one scale then.
    void setDiagonal(bool on);
    int xSeries() const { return x_; }
    int ySeries() const { return y_; }

    QImage render(const QSize& size, double scale, Theme theme);
    QSize minimumSizeHint() const override { return {300, 240}; }

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;

private:
    void invalidate();
    void drawBase(QPainter& p, bool print, const QFont& font);
    void drawOverlay(QPainter& p, const QFont& font);

    const LogData* log_ = nullptr;
    int x_ = 0, y_ = 0;
    double t0_ = 0, t1_ = 0;
    bool diagonal_ = false;
    QSizeF canvas_;
    QPixmap base_;
    bool dirty_ = true;

    // Drawn dots (logical pixels) and their samples, for the hover readout.
    QVector<QPointF> dots_;
    QVector<quint32> dotSample_;
    bool hover_ = false;
    QPointF mouse_;
};

}  // namespace viewer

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
        QString label;
    };

    PlotWidget(const QString& title, const History* history, QWidget* parent = nullptr);

    void addSeries(int channel, const QColor& color) { series_.push_back({channel, color}); }
    void addLimit(double value, const QString& label) { limits_.push_back({value, label}); }
    void setRange(double lo, double hi) { lo_ = lo; hi_ = hi; }
    void setWindowSeconds(double s) { window_ = s; }

    QSize sizeHint() const override { return {420, 220}; }
    QSize minimumSizeHint() const override { return {240, 140}; }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QString title_;
    const History* history_;
    QVector<Series> series_;
    QVector<Line> limits_;
    double lo_ = 0, hi_ = 1;
    double window_ = 30.0;
};

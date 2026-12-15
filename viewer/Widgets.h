// helios1-viewer: small widgets of the window.
//   ChannelPicker  every channel, grouped, with a search box and check boxes
//   StateTimeline  the states of a log as a coloured bar; click one to plot it
//   Tile           one key number on the Summary tab
#pragma once

#include <QColor>
#include <QFrame>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

namespace viewer {

class LogData;

// Colours for plotted series, in the order they are picked (dark background).
QColor seriesColor(int index);

class ChannelPicker : public QWidget {
    Q_OBJECT
public:
    explicit ChannelPicker(QWidget* parent = nullptr);
    // Greys the channels that are not fitted in this log (nullptr: none).
    void setLog(const LogData* log);
    QVector<int> checked() const { return order_; }
    void setChecked(const QVector<int>& series);
    QColor color(int series) const;

signals:
    void changed();

private:
    void itemChanged(QTreeWidgetItem* item);
    void filter(const QString& text);
    void refreshIcons();

    QLineEdit* search_;
    QTreeWidget* tree_;
    QVector<QTreeWidgetItem*> items_;  // [series]
    QVector<int> order_;
    bool updating_ = false;
};

class StateTimeline : public QWidget {
    Q_OBJECT
public:
    explicit StateTimeline(QWidget* parent = nullptr);
    void setLog(const LogData* log);
    QSize sizeHint() const override { return {800, 64}; }
    QSize minimumSizeHint() const override { return {300, 64}; }

signals:
    void spanClicked(double t0, double t1);

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    bool event(QEvent*) override;

private:
    QVector<QRectF> boxes() const;
    const LogData* log_ = nullptr;
};

class Tile : public QFrame {
    Q_OBJECT
public:
    explicit Tile(const QString& caption, QWidget* parent = nullptr);
    void set(const QString& value, const QString& sub, const QColor& accent = QColor(0x90, 0xca, 0xf9));

private:
    QLabel* value_;
    QLabel* sub_;
};

}  // namespace viewer

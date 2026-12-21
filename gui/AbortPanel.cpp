#include "AbortPanel.h"

#include <QHBoxLayout>
#include <QVBoxLayout>

#include "Format.h"

using namespace helios;

AbortPanel::AbortPanel(QWidget* parent) : QFrame(parent) {
    title_ = new QLabel;
    title_->setStyleSheet(QStringLiteral("color:white; font-size:17px; font-weight:bold;"));
    title_->setWordWrap(true);
    sensor_ = new QLabel;
    sensor_->setStyleSheet(QStringLiteral("color:#ffe0e0; font-size:14px;"));
    sensor_->setWordWrap(true);
    sensor_->setTextFormat(Qt::RichText);
    when_ = new QLabel;
    when_->setStyleSheet(QStringLiteral("color:#e0b0b0; font-size:13px;"));
    when_->setWordWrap(true);
    ack_ = new QPushButton(QStringLiteral("Got it"));
    ack_->setToolTip(QStringLiteral("Hide this box. The reason stays in the header and in the event log."));
    ack_->setMinimumSize(110, 40);
    ack_->setStyleSheet(QStringLiteral("QPushButton { background:#5d1a1a; color:white; font-weight:bold; border:1px solid #ff8a80;"
                                       " border-radius:4px; padding:6px 14px; } QPushButton:hover { background:#7a2222; }"));
    connect(ack_, &QPushButton::clicked, this, [this] {
        acked_ = true;
        blink_.stop();
        hide();
        emit acknowledgedNow();
    });

    auto* text = new QVBoxLayout;
    text->setSpacing(2);
    text->addWidget(title_);
    text->addWidget(sensor_);
    text->addWidget(when_);
    auto* l = new QHBoxLayout(this);
    l->setContentsMargins(12, 8, 12, 8);
    l->addLayout(text, 1);
    l->addWidget(ack_, 0, Qt::AlignVCenter);

    blink_.setInterval(500);
    connect(&blink_, &QTimer::timeout, this, [this] { setBorder(bright_ = !bright_); });
    setBorder(true);
    hide();
}

void AbortPanel::setBorder(bool bright) {
    setStyleSheet(QStringLiteral("AbortPanel { background:#3a1212; border:3px solid %1; border-radius:6px; }")
                      .arg(bright ? QStringLiteral("#ff5252") : QStringLiteral("#7a2626")));
}

void AbortPanel::showAbort(const AbortInfo& a) {
    // After a link gap the first packet may already be in PURGE or SAFING: the
    // state before the abort says as much as the one after it.
    const bool hot = isHot(a.before) || a.after == State::Shutdown || a.after == State::Purge;
    title_->setText(QStringLiteral("⛔  ABORT: %1").arg(QString::fromUtf8(abortReasonText(a.reason))));

    QString sensor;
    if (a.channel < kChannelCount) {
        sensor = QStringLiteral("<b>%1</b>: %2").arg(fmt::channelLabel(a.channel).toHtmlEscaped(), a.valueText.toHtmlEscaped());
        if (!a.limit.isEmpty()) sensor += QStringLiteral("  ·  limit: %1").arg(a.limit.toHtmlEscaped());
    }
    sensor_->setText(sensor);
    sensor_->setVisible(!sensor.isEmpty());

    QString when = QStringLiteral("In %1").arg(QString::fromUtf8(stateName(a.before)));
    if (a.countdown) when += QStringLiteral(" at %1").arg(fmt::countdown(true, a.tMs));
    when += QStringLiteral(" (%1).  ").arg(a.wall.toString(QStringLiteral("HH:mm:ss")));
    when += hot ? QStringLiteral("Propellant was flowing: controlled shutdown (LOX first), then purge.")
                : QStringLiteral("No propellant flowing: the PCU goes back to a safe state.");
    when_->setText(when);

    acked_ = false;
    bright_ = true;
    setBorder(true);
    blink_.start();
    QFrame::show();
}

void AbortPanel::clear() {
    acked_ = true;
    blink_.stop();
    hide();
}

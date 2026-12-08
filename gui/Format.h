// Plain-English text for states, events and values, shared by the panels.
#pragma once

#include <QColor>
#include <QString>

#include "helios/protocol.h"

namespace fmt {

QString value(int channel, float v);              // "3.82 bar"
QString countdown(bool active, qint32 tMs);       // "T-00:07.3"
QString event(const helios::Event& e);            // one line for the log
QColor stateColor(helios::State s);
QString channelLabel(int channel);                // "PT-04-1 LOX tank pressure (A)"

}  // namespace fmt

// Plain-English text for states, events and values, shared by the panels.
#pragma once

#include <QColor>
#include <QString>

#include "helios/protocol.h"
#include "helios/redlines.h"

namespace fmt {

QString value(int channel, float v);              // "3.82 bar"
// Digits shown for a channel, from its range and sensor type (no digit below
// what the sensor can tell), and the smallest step they show (0.01, 0.1, 1).
int decimals(int channel);
double step(int channel);
QString countdown(bool active, qint32 tMs);       // "T-00:07.3"
QString event(const helios::Event& e);            // one line for the log
QColor stateColor(helios::State s);
QString channelLabel(int channel);                // "PT-04 LOX tank pressure (A)"

// Redundant sensor groups (sensor list Rev A). The value the PCU votes with:
// median of three, mean of two that agree, the safe side of two that do not.
// Safe side: high when the group has an upper abort limit (MEOP, overspeed),
// low otherwise (Pc floor).
bool groupSafeHigh(int group);
helios::Reading groupReading(int group, const helios::Telemetry& t, const helios::VoteTolerance& tol);
// "PT-28 median 20.04 bar(a) (20.03 / 20.05 / 20.01)" and, apart: "APART".
QString groupText(int group, const helios::Telemetry& t, const helios::VoteTolerance& tol);
// "gauge" / "absolute" for a pressure channel, empty otherwise.
QString referenceText(int channel, const helios::ChannelSetup& setup);

}  // namespace fmt

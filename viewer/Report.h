// helios1-viewer: the test report as an A4 PDF.
//
//   page 1   the result, key numbers, the states, what happened, the worst problems, the file
//   plots    each quick set against time (what is on it, what to look for) and
//            the X–Y plots of the burn (thrust against Pc, pumps and TVC against their command)
//   tables   every problem with its numbers, how close every abort limit came,
//            min / max / mean of every channel
//
// Drawn with Qt's own PDF writer (no other library). The plots are drawn by
// the plot widgets, so a QApplication must exist.
#pragma once

#include <QString>
#include <cstdint>

namespace viewer {

class LogData;

// The states of a limit, consecutive ones as a range: "PRESSURIZE → PURGE".
QString statesText(uint16_t mask);

bool writePdfReport(const LogData& d, const QString& path, QString* error);

}  // namespace viewer

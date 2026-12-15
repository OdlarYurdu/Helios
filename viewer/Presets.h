// helios1-viewer: the ready-made plots (Plots tab and the PDF report).
//   presets()    channels against time, with what to look for in them
//   xyPresets()  one value against another (X–Y tab)
#pragma once

#include <QString>
#include <QVector>

#include "LogData.h"
#include "helios/channels.h"

namespace viewer {

struct Preset {
    QString name;
    QString what;     // what is on it
    QString lookFor;  // what a good test looks like
    QVector<int> series;
};

inline const QVector<Preset>& presets() {
    namespace ch = helios::ch;
    static const QVector<Preset> p = {
        {QStringLiteral("Burn"),
         QStringLiteral("Chamber pressure (PT-28 and the two PT-29 backups), both pump speeds with the speed the PCU commanded, thrust."),
         QStringLiteral("Pc rises at START and stays flat in MAINSTAGE; each pump speed follows its command; thrust follows Pc."),
         {ch::PT28, ch::PT29_1, ch::PT29_2, ch::ST12_1, ch::ST19_1, kPump1Cmd, kPump2Cmd, ch::WT34}},
        {QStringLiteral("Tanks"),
         QStringLiteral("LOX and fuel tank pressures, the regulator outlet pressures, both tank levels."),
         QStringLiteral("Tanks reach their pressure in PRESSURIZE and hold it through the burn; levels fall steadily during the burn only."),
         {ch::PT04, ch::PT07_1, ch::PT07_2, ch::PT03_1, ch::PT03_2, ch::LT06, ch::LT09}},
        {QStringLiteral("Pumps"),
         QStringLiteral("Both speed sensors of each pump, the speed commands, fuel pump inlet and outlet pressure."),
         QStringLiteral("The two sensors of a pump agree; speed follows the command without lag or overshoot; inlet pressure stays up (no cavitation) while the outlet rises with speed."),
         {ch::ST12_1, ch::ST12_2, ch::ST19_1, ch::ST19_2, kPump1Cmd, kPump2Cmd, ch::PT18_1, ch::PT20_1}},
        {QStringLiteral("Power"),
         QStringLiteral("Motor controller bus voltages, battery currents and voltages (battery 1: LOX pump, battery 2: fuel pump)."),
         QStringLiteral("Voltage sags a little when the current rises and comes back after; the A and B sensors of a battery agree."),
         {ch::BUS1, ch::BUS2, ch::IT36_1A, ch::IT36_2A, ch::ET36_1A, ch::ET36_2A}},
        {QStringLiteral("TVC"),
         QStringLiteral("Position of both thrust vector control servos (ZT-40) with the angle the PCU commanded, on one scale."),
         QStringLiteral("Each position follows its command closely and settles without oscillation. The X–Y tab shows position against command."),
         {ch::ZT40_1, kTvc1Cmd, ch::ZT40_2, kTvc2Cmd}},
    };
    return p;
}

struct XyPreset {
    QString name;
    int x, y;
    bool diagonal;  // draw y = x (a value against its command)
    QString lookFor;
};

inline const QVector<XyPreset>& xyPresets() {
    namespace ch = helios::ch;
    static const QVector<XyPreset> p = {
        {QStringLiteral("Thrust against chamber pressure"), ch::PT28, ch::WT34, false,
         QStringLiteral("A thin, straight band: thrust is proportional to Pc. A loop or a second branch means a sensor lags or drifts.")},
        {QStringLiteral("LOX pump: speed against command"), kPump1Cmd, ch::ST12_1, true,
         QStringLiteral("Points on the dashed y = x line: the pump runs at the commanded speed. Below the line: it cannot keep up.")},
        {QStringLiteral("Fuel pump: speed against command"), kPump2Cmd, ch::ST19_1, true,
         QStringLiteral("Points on the dashed y = x line: the pump runs at the commanded speed. Below the line: it cannot keep up.")},
        {QStringLiteral("TVC 1: position against command"), kTvc1Cmd, ch::ZT40_1, true,
         QStringLiteral("Points on the dashed y = x line: the servo is where it was told. A wide cloud: lag or play; flat ends: end stops.")},
        {QStringLiteral("TVC 2: position against command"), kTvc2Cmd, ch::ZT40_2, true,
         QStringLiteral("Points on the dashed y = x line: the servo is where it was told. A wide cloud: lag or play; flat ends: end stops.")},
        {QStringLiteral("Fuel pump outlet pressure against speed"), ch::ST19_1, ch::PT20_1, false,
         QStringLiteral("Pressure rises smoothly with speed (about with its square). A sudden drop at the same speed: cavitation.")},
        {QStringLiteral("Battery 1 voltage against current"), ch::IT36_1A, ch::ET36_1A, false,
         QStringLiteral("A straight falling line; its slope is the internal resistance. A steeper part: a weak cell.")},
    };
    return p;
}

}  // namespace viewer

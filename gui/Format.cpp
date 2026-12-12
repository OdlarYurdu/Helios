#include "Format.h"

#include <cmath>

#include "helios/io.h"

using namespace helios;

namespace fmt {

int decimals(int channel) {
    if (channel < 0 || channel >= kChannelCount) return 1;
    const ChannelInfo& c = kChannels[channel];
    const float span = c.max - c.min;
    switch (c.unit) {
        // A transmitter is good to about 0.25-0.5 % of its range: 0-10 bar to
        // 0.01, 0-40 / 60 bar to 0.1, 0-400 bar to 1. More digits are noise.
        case Unit::Bar:
        case Unit::BarA:
        case Unit::BarRms: return span <= 10.0f ? 2 : (span <= 100.0f ? 1 : 0);
        // Type K thermocouples are good to 1-2 degC; PT100 and NTC to tenths.
        case Unit::DegC: return c.signal == Signal::Thermocouple ? 0 : 1;
        case Unit::Lps: return 3;
        case Unit::KN: return 2;
        case Unit::Deg: return 2;
        default: return 1;
    }
}

double step(int channel) { return std::pow(10.0, -decimals(channel)); }

QString value(int channel, float v) {
    if (channel < 0 || channel >= kChannelCount) return {};
    if (!std::isfinite(v)) return QStringLiteral("—");
    const ChannelInfo& c = kChannels[channel];
    if (c.unit == Unit::Wet) return v > 0.5f ? QStringLiteral("wet") : QStringLiteral("dry");
    const int decimals = fmt::decimals(channel);
    // A value that rounds to zero is shown as 0, not "-0.0": noise around 0
    // would flip the sign at every redraw.
    double d = static_cast<double>(v);
    if (std::fabs(d) < 0.5 * std::pow(10.0, -decimals)) d = 0.0;
    return QStringLiteral("%1 %2").arg(d, 0, 'f', decimals).arg(QString::fromUtf8(unitText(c.unit)));
}

QString countdown(bool active, qint32 tMs) {
    if (!active) return QStringLiteral("T  --:--.-");
    const QChar sign = tMs < 0 ? QLatin1Char('-') : QLatin1Char('+');
    const qint32 a = std::abs(tMs);
    return QStringLiteral("T%1%2:%3.%4")
        .arg(sign)
        .arg(a / 60000, 2, 10, QLatin1Char('0'))
        .arg((a / 1000) % 60, 2, 10, QLatin1Char('0'))
        .arg((a / 100) % 10);
}

QColor stateColor(State s) {
    switch (s) {
        case State::Safe: return QColor(0x2e, 0x7d, 0x32);
        case State::Armed:
        case State::Pressurize:
        case State::Chilldown:
        case State::Ready: return QColor(0xef, 0x6c, 0x00);
        case State::Terminal:
        case State::Ignition:
        case State::Start:
        case State::Mainstage: return QColor(0xc6, 0x28, 0x28);
        case State::Shutdown:
        case State::Purge:
        case State::Safing: return QColor(0x6a, 0x1b, 0x9a);
        case State::COUNT: break;
    }
    return Qt::gray;
}

QString channelLabel(int channel) {
    if (channel < 0 || channel >= kChannelCount) return QStringLiteral("—");
    return QStringLiteral("%1 %2").arg(QString::fromUtf8(kChannels[channel].tag),
                                        QString::fromUtf8(kChannels[channel].name));
}

QString event(const Event& e) {
    switch (e.code) {
        case EventCode::StateChanged:
            return QStringLiteral("State: %1").arg(stateName(static_cast<State>(e.arg)));
        case EventCode::Aborted:
            return QStringLiteral("ABORT — %1%2")
                .arg(QString::fromUtf8(abortReasonText(static_cast<AbortReason>(e.arg))))
                .arg(e.channel < kChannelCount ? QStringLiteral(" [%1]").arg(channelLabel(e.channel)) : QString());
        case EventCode::CommandRejected:
            return QStringLiteral("PCU refused %1: %2")
                .arg(cmdName(static_cast<Cmd>(e.arg)))
                .arg(ackResultText(static_cast<AckResult>(static_cast<int>(e.value))));
        case EventCode::SensorFault:
            return QStringLiteral("Sensor fault: %1 — %2")
                .arg(channelLabel(e.channel))
                .arg(statusText(static_cast<ChannelStatus>(e.arg)));
        case EventCode::SensorRecovered:
            return QStringLiteral("Sensor OK again: %1").arg(channelLabel(e.channel));
        case EventCode::PairDisagree:
            return QStringLiteral("Warning: the redundant sensors of %1 disagree (spread %2); the PCU uses the safe value")
                .arg(e.arg < kGroupCount ? QStringLiteral("%1 %2").arg(QString::fromUtf8(kGroups[e.arg].tag),
                                                                         QString::fromUtf8(kGroups[e.arg].label))
                                         : channelLabel(e.channel))
                .arg(value(e.channel, e.value));
        case EventCode::FlowMismatch:
            return QStringLiteral("Warning: FT-14 (from injector dP) does not match the LOX level drop: %1 L/s from LT-06")
                .arg(static_cast<double>(e.value), 0, 'f', 3);
        case EventCode::PrechargeDone:
            return QStringLiteral("Pre-charge done, motor channel %1 (bus %2 V)").arg(e.arg).arg(static_cast<double>(e.value), 0, 'f', 1);
        case EventCode::HeartbeatLost: return QStringLiteral("PCU lost our heartbeat");
        case EventCode::HeartbeatBack: return QStringLiteral("PCU hears our heartbeat");
        case EventCode::StageSet: return QStringLiteral("Burn time set to %1 s").arg(e.arg);
        case EventCode::OutputSet:
            return QStringLiteral("Manual: %1 %2")
                .arg(e.arg < out::COUNT ? QString::fromUtf8(kOutputs[e.arg].name) : QStringLiteral("?"))
                .arg(e.value > 0.5f ? QStringLiteral("ON") : QStringLiteral("OFF"));
        case EventCode::LimitBypassed:
            return QStringLiteral("BYPASS: abort limit OFF for %1 (limits file says: sensor not fitted)")
                .arg(channelLabel(e.channel));
        case EventCode::ManualOff: {
            QStringList tags;
            for (uint8_t i = 0; i < out::COUNT; ++i) {
                if (e.arg & (1u << i)) tags << QString::fromUtf8(kOutputs[i].tag);
            }
            return QStringLiteral("PCU closed the check-out outputs %1: %2")
                .arg(tags.join(QLatin1Char(' ')))
                .arg(QString::fromUtf8(manualOffReasonText(static_cast<ManualOffReason>(static_cast<int>(e.value)))));
        }
    }
    return QStringLiteral("Event %1").arg(static_cast<int>(e.code));
}

bool groupSafeHigh(int group) {
    if (group < 0 || group >= kGroupCount) return true;
    bool high = false, any = false;
    for (size_t i = 0; i < kRedlineCount; ++i) {
        if (groupOf(kRedlines[i].channel) != group) continue;
        any = true;
        high |= kRedlines[i].high < kNoLimit;
    }
    return !any || high;
}

Reading groupReading(int group, const Telemetry& t, const VoteTolerance& tol) {
    return readGroup(t.value, t.status, static_cast<uint8_t>(group), groupSafeHigh(group), tol);
}

QString groupText(int group, const Telemetry& t, const VoteTolerance& tol) {
    if (group < 0 || group >= kGroupCount) return {};
    const SensorGroup& g = kGroups[group];
    const Reading r = groupReading(group, t, tol);
    QStringList members;
    for (uint8_t m = 0; m < g.count; ++m) {
        const uint8_t c = g.member[m];
        members << (t.status[c] == static_cast<uint8_t>(ChannelStatus::Ok)
                        ? value(c, t.value[c]).section(QLatin1Char(' '), 0, 0)
                        : QString::fromUtf8(statusText(static_cast<ChannelStatus>(t.status[c]))));
    }
    if (!r.valid) return QStringLiteral("%1: no healthy sensor (%2)").arg(QString::fromUtf8(g.tag), members.join(QStringLiteral(" / ")));
    const QString how = r.disagree ? QStringLiteral("APART, using %1 side").arg(groupSafeHigh(group) ? QStringLiteral("high")
                                                                                                       : QStringLiteral("low"))
                        : r.used == 3 ? QStringLiteral("median")
                        : r.used == 2 ? QStringLiteral("mean")
                                      : QStringLiteral("one sensor");
    return QStringLiteral("%1 %2 %3 (%4)").arg(QString::fromUtf8(g.tag), how, value(g.member[0], r.value),
                                               members.join(QStringLiteral(" / ")));
}

QString referenceText(int channel, const ChannelSetup& setup) {
    if (channel < 0 || channel >= kChannelCount) return {};
    const Unit u = kChannels[channel].unit;
    if (u != Unit::Bar && u != Unit::BarA) return {};
    return setup.reference == PressureRef::Gauge ? QStringLiteral("gauge") : QStringLiteral("absolute");
}

}  // namespace fmt

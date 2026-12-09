#include "LimitView.h"

#include <QFile>
#include <QStringList>
#include <cmath>
#include <vector>

#include "helios/redlines.h"

using namespace helios;

bool LimitView::loadFile(const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    const QByteArray text = f.readAll();
    Limits l;
    const LimitsResult r = parseLimits(text.constData(), static_cast<size_t>(text.size()), l);
    if (!r.ok()) {
        if (error) {
            *error = QStringLiteral("%1%2 (%3)")
                         .arg(QString::fromUtf8(limitsErrorText(r.error)),
                              r.line ? QStringLiteral(", line %1").arg(r.line) : QString(), QString::fromUtf8(r.key));
        }
        return false;
    }
    file_ = l;
    haveFile_ = true;
    path_ = path;
    return true;
}

void LimitView::setFromPcu(const Limits& l) {
    pcu_ = l;
    havePcu_ = true;
}

const Limits* LimitView::active(const Telemetry& t) const {
    // What the PCU itself sent, if it is still what it uses.
    if (havePcu_ && static_cast<uint8_t>(pcu_.info.source) == t.limitsSource &&
        static_cast<uint8_t>(pcu_.info.error) == t.limitsError && pcu_.info.version == t.limitsVersion &&
        pcu_.info.crc == t.limitsCrc) {
        return &pcu_;
    }
    // A refused file: the PCU watches with the built-in values (ARM refused).
    if (!(t.flags & flag::LimitsOk) || t.limitsSource == static_cast<uint8_t>(LimitsSource::BuiltIn)) return &builtIn_;
    if (haveFile_ && file_.info.crc == t.limitsCrc) return &file_;
    if (crcVersion_ != t.limitsVersion || builtInCrc_ == 0) {
        std::vector<char> buf(32 * 1024);
        const size_t n = writeLimits(builtIn_, t.limitsVersion, buf.data(), buf.size());
        Limits again;
        builtInCrc_ = n && parseLimits(buf.data(), n, again).ok() ? again.info.crc : 1;
        crcVersion_ = t.limitsVersion;
    }
    if (builtInCrc_ == t.limitsCrc) return &builtIn_;
    return nullptr;
}

LimitView::Level LimitView::level(const Limits& l, const Telemetry& t, int c) {
    if (t.status[c] != static_cast<uint8_t>(ChannelStatus::Ok) || !std::isfinite(t.value[c])) return Clear;
    const float v = t.value[c];
    const float near = kNearFraction * (kChannels[c].max - kChannels[c].min);
    Level worst = Clear;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const Redline& r = l.redlines[i];
        if (r.channel != c && r.pair != c) continue;
        if (r.bypassed || !(r.states & stateBit(t.state))) continue;
        if (r.low > -kNoLimit) {
            if (v < r.low) return Over;
            if (v < r.low + near) worst = Near;
        }
        if (r.high < kNoLimit) {
            if (v > r.high) return Over;
            if (v > r.high - near) worst = Near;
        }
    }
    return worst;
}

const Redline* LimitView::redlineFor(const Limits& l, int c, State state, float value) {
    const Redline* first = nullptr;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const Redline& r = l.redlines[i];
        if (r.channel != c || r.bypassed || !(r.states & stateBit(state))) continue;
        if (!first) first = &r;
        if ((r.low > -kNoLimit && value < r.low) || (r.high < kNoLimit && value > r.high)) return &r;
    }
    return first;
}

QString LimitView::limitText(const Redline& r) {
    const QString unit = QString::fromUtf8(unitText(kChannels[r.channel].unit));
    QString s;
    if (r.low > -kNoLimit) s = QStringLiteral("below %1").arg(static_cast<double>(r.low));
    if (r.high < kNoLimit) s += (s.isEmpty() ? QString() : QStringLiteral(" or ")) + QStringLiteral("above %1").arg(static_cast<double>(r.high));
    return s + QLatin1Char(' ') + unit;
}

QString LimitView::bypassText(const Limits& l) {
    QStringList tags;
    for (uint8_t i = 0; i < l.redlineCount; ++i) {
        const QString tag = QString::fromUtf8(kChannels[l.redlines[i].channel].tag);
        if (l.redlines[i].bypassed && !tags.contains(tag)) tags << tag;
    }
    return tags.join(QStringLiteral(", "));
}

QString LimitView::bypassShort(const Limits& l) {
    const QStringList tags = bypassText(l).split(QStringLiteral(", "), Qt::SkipEmptyParts);
    const QString pack = QStringLiteral("TT-37-");
    QStringList nums;
    for (const QString& t : tags) {
        if (!t.startsWith(pack)) return tags.join(QLatin1Char(','));
        nums << t.mid(pack.size());
    }
    return nums.isEmpty() ? QString() : pack + nums.join(QLatin1Char(','));
}

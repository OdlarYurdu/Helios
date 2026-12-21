#include "SchematicWidget.h"

#include <QDateTime>
#include <QPainter>
#include <algorithm>
#include <QPainterPath>

#include "Format.h"
#include "helios/io.h"

using namespace helios;

namespace {

const QColor kBg(0x15, 0x19, 0x1d);
const QColor kHe(0x90, 0xa4, 0xae);
const QColor kLox(0x4f, 0xc3, 0xf7);
const QColor kFuel(0xff, 0xb7, 0x4d);
const QColor kOpen(0x43, 0xa0, 0x47);
const QColor kClosed(0x37, 0x47, 0x4f);
const QColor kText(0xe0, 0xe6, 0xec);
const QColor kBad(0xff, 0x52, 0x52);

constexpr double kW = 560, kH = 560;  // logical drawing size

}  // namespace

SchematicWidget::SchematicWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void SchematicWidget::setTelemetry(const Telemetry& t) {
    t_ = t;
    have_ = true;
    update();
}

void SchematicWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.fillRect(rect(), kBg);

    const double scale = std::min(width() / kW, height() / kH);
    p.translate((width() - kW * scale) / 2, (height() - kH * scale) / 2);
    p.scale(scale, scale);

    QFont f = font();
    f.setPointSizeF(7.5);
    p.setFont(f);

    auto energized = [&](uint8_t o) { return have_ && (t_.outputs & bit(o)); };
    auto line = [&](const QColor& c, std::initializer_list<QPointF> pts) {
        p.setPen(QPen(c, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPolygonF poly;
        for (const auto& q : pts) poly << q;
        p.drawPolyline(poly);
    };
    // Bow-tie valve. Vents are open when NOT energised.
    auto valve = [&](QPointF c, bool vertical, uint8_t o, bool isVent) {
        const bool open = isVent ? !energized(o) : energized(o);
        const double s = 9;
        QPainterPath path;
        if (vertical) {
            path.moveTo(c + QPointF(-s, -s)); path.lineTo(c + QPointF(s, -s)); path.lineTo(c);
            path.closeSubpath();
            path.moveTo(c + QPointF(-s, s)); path.lineTo(c + QPointF(s, s)); path.lineTo(c);
            path.closeSubpath();
        } else {
            path.moveTo(c + QPointF(-s, -s)); path.lineTo(c + QPointF(-s, s)); path.lineTo(c);
            path.closeSubpath();
            path.moveTo(c + QPointF(s, -s)); path.lineTo(c + QPointF(s, s)); path.lineTo(c);
            path.closeSubpath();
        }
        p.setPen(QPen(open ? kOpen.lighter(140) : QColor(0x90, 0xa4, 0xae), 1.2));
        p.setBrush(open ? kOpen : kClosed);
        p.drawPath(path);
        p.setBrush(Qt::NoBrush);
        p.setPen(kText);
        const QRectF lr = vertical ? QRectF(c.x() + 11, c.y() - 8, 40, 16) : QRectF(c.x() - 20, c.y() - 24, 40, 14);
        p.drawText(lr, vertical ? Qt::AlignLeft | Qt::AlignVCenter : Qt::AlignCenter,
                   QString::fromUtf8(kOutputs[o].tag));
    };
    // Value tag: "PT-11  4.91 bar(a)".
    auto tag = [&](QPointF at, int c, Qt::Alignment align = Qt::AlignLeft) {
        const bool ok = have_ && t_.status[c] == static_cast<uint8_t>(ChannelStatus::Ok);
        const QString txt = QStringLiteral("%1  %2").arg(
            QString::fromUtf8(kChannels[c].tag),
            have_ ? (ok ? fmt::value(c, t_.value[c]) : QString::fromUtf8(statusText(static_cast<ChannelStatus>(t_.status[c]))))
                  : QStringLiteral("—"));
        const double w = p.fontMetrics().horizontalAdvance(txt) + 10;
        QRectF r(at.x(), at.y() - 8, w, 16);
        if (align & Qt::AlignRight) r.moveRight(at.x());
        if (align & Qt::AlignHCenter) r.moveLeft(at.x() - w / 2);
        // Abort sensor: thick red, blinking until acknowledged. Over a limit:
        // red. Near a limit: amber. Sensor fault: red outline and text.
        const bool culprit = have_ && isCulprit(c);
        const uint8_t lv = have_ && ok && levels_ ? levels_[c] : 0;
        const bool flash = culprit && blink_ && (QDateTime::currentMSecsSinceEpoch() / 400) % 2;
        QColor border = ok || !have_ ? QColor(0x45, 0x50, 0x5a) : kBad;
        QColor fill(0x22, 0x28, 0x2e);
        QColor text = ok || !have_ ? kText : kBad;
        if (lv == 1) { border = QColor(0xff, 0xc1, 0x07); fill = QColor(0x4a, 0x3a, 0x05); text = QColor(0xff, 0xe0, 0x82); }
        if (lv == 2) { border = kBad; fill = QColor(0x7a, 0x1c, 0x1c); text = Qt::white; }
        if (culprit) { border = kBad; fill = flash ? QColor(0xc6, 0x28, 0x28) : QColor(0x5d, 0x1a, 0x1a); text = Qt::white; }
        p.setPen(QPen(border, culprit ? 2.5 : 1));
        p.setBrush(fill);
        p.drawRoundedRect(r, 3, 3);
        p.setBrush(Qt::NoBrush);
        p.setPen(text);
        p.drawText(r, Qt::AlignCenter, txt);
    };
    // Redundant group: "PT-07  3.80 bar" with the voted value, "≠" while the
    // sensors disagree; worst member's limit colour; red if a member faults.
    auto gtag = [&](QPointF at, int g, Qt::Alignment align = Qt::AlignLeft) {
        const SensorGroup& sg = kGroups[g];
        const Reading rd = have_ ? fmt::groupReading(g, t_, tol_) : Reading{};
        bool memberBad = false, culprit = false;
        uint8_t lv = 0;
        for (uint8_t m = 0; m < sg.count; ++m) {
            const uint8_t c = sg.member[m];
            const bool ok = t_.status[c] == static_cast<uint8_t>(ChannelStatus::Ok);
            memberBad |= have_ && !ok;
            culprit |= have_ && isCulprit(c);
            if (have_ && ok && levels_) lv = std::max(lv, levels_[c]);
        }
        const bool warn = have_ && ((t_.groupWarn >> g) & 1u);
        const QString val = !have_ ? QStringLiteral("—")
                            : rd.valid ? fmt::value(sg.member[0], rd.value)
                                       : QStringLiteral("no sensor");
        const QString txt = QStringLiteral("%1%2  %3%4")
                                .arg(QString::fromUtf8(sg.tag))
                                .arg(sg.count > 1 ? QStringLiteral("×%1").arg(sg.count) : QString())
                                .arg(warn || rd.disagree ? QStringLiteral("≠ ") : QString())
                                .arg(val);
        const double w = p.fontMetrics().horizontalAdvance(txt) + 10;
        QRectF r(at.x(), at.y() - 8, w, 16);
        if (align & Qt::AlignRight) r.moveRight(at.x());
        if (align & Qt::AlignHCenter) r.moveLeft(at.x() - w / 2);
        const bool flash = culprit && blink_ && (QDateTime::currentMSecsSinceEpoch() / 400) % 2;
        QColor border = memberBad || !rd.valid ? kBad : QColor(0x45, 0x50, 0x5a);
        QColor fill(0x22, 0x28, 0x2e);
        QColor text = have_ && !rd.valid ? kBad : kText;
        if (warn || rd.disagree) { border = QColor(0xff, 0xc1, 0x07); text = QColor(0xff, 0xe0, 0x82); }
        if (lv == 1) { border = QColor(0xff, 0xc1, 0x07); fill = QColor(0x4a, 0x3a, 0x05); text = QColor(0xff, 0xe0, 0x82); }
        if (lv == 2) { border = kBad; fill = QColor(0x7a, 0x1c, 0x1c); text = Qt::white; }
        if (culprit) { border = kBad; fill = flash ? QColor(0xc6, 0x28, 0x28) : QColor(0x5d, 0x1a, 0x1a); text = Qt::white; }
        p.setPen(QPen(border, culprit ? 2.5 : (memberBad ? 1.5 : 1)));
        p.setBrush(fill);
        p.drawRoundedRect(r, 3, 3);
        p.setBrush(Qt::NoBrush);
        p.setPen(text);
        p.drawText(r, Qt::AlignCenter, txt);
    };

    const double loxX = 200, fuelX = 400;  // tank centres
    const double tankTop = 120, tankBottom = 250, tankHalf = 42;

    // --- He supply ---------------------------------------------------------
    p.setPen(QPen(kHe, 1.5));
    p.setBrush(QColor(0x26, 0x32, 0x38));
    p.drawRoundedRect(QRectF(22, 30, 46, 96), 18, 18);
    p.setBrush(Qt::NoBrush);
    p.setPen(kText);
    p.drawText(QRectF(22, 60, 46, 20), Qt::AlignCenter, QStringLiteral("He"));
    tag(QPointF(16, 140), ch::PT01);
    tag(QPointF(16, 160), ch::TT02);
    line(kHe, {{68, 50}, {150, 50}, {fuelX, 50}});
    line(kHe, {{loxX, 50}, {loxX, tankTop}});
    line(kHe, {{fuelX, 50}, {fuelX, tankTop}});
    valve(QPointF(100, 50), false, out::V1_HE_ISOLATION, false);
    p.setPen(QPen(kHe, 1.5));
    p.setBrush(QColor(0x26, 0x32, 0x38));
    p.drawRect(QRectF(130, 40, 22, 20));
    p.setBrush(Qt::NoBrush);
    p.setPen(kText);
    p.drawText(QRectF(130, 40, 22, 20), Qt::AlignCenter, QStringLiteral("R1"));
    gtag(QPointF(300, 34), grp::PT03, Qt::AlignHCenter);

    // --- Tanks ---------------------------------------------------------------
    // pressure: a channel (pGroup < 0) or a group; temp: a channel.
    auto tank = [&](double cx, const QColor& c, const QString& name, int level, uint8_t vent, int pChan, int pGroup, int temp) {
        const QRectF body(cx - tankHalf, tankTop, 2 * tankHalf, tankBottom - tankTop);
        // A dead or missing level sensor is not an empty tank.
        const Reading lv = have_ ? readChannel(t_.value, t_.status, static_cast<uint8_t>(level)) : Reading{};
        const double lvl = lv.valid ? std::clamp<double>(lv.value, 0, 100) / 100.0 : 0;
        QColor fill = c;
        fill.setAlpha(70);
        p.fillRect(QRectF(body.left(), body.bottom() - body.height() * lvl, body.width(), body.height() * lvl), fill);
        p.setPen(QPen(c, 2));
        p.drawRoundedRect(body, 10, 10);
        p.setPen(kText);
        QFont b = p.font();
        b.setBold(true);
        p.setFont(b);
        p.drawText(QRectF(body.left(), body.top() + 6, body.width(), 16), Qt::AlignCenter, name);
        p.setFont(f);
        p.drawText(QRectF(body.left(), body.top() + 22, body.width(), 14), Qt::AlignCenter,
                   lv.valid ? QStringLiteral("%1 %").arg(static_cast<double>(lv.value), 0, 'f', 0)
                   : have_  ? QStringLiteral("level ?")
                            : QStringLiteral("—"));
        // vent on the outer side
        const bool left = cx < kW / 2;
        const double vx = left ? body.left() : body.right();
        const double dir = left ? -1 : 1;
        line(kHe, {{vx, tankTop + 18}, {vx + dir * 40, tankTop + 18}, {vx + dir * 40, tankTop - 8}});
        valve(QPointF(vx + dir * 22, tankTop + 18), false, vent, true);
        p.setPen(QColor(0x90, 0xa4, 0xae));
        p.drawText(QRectF(vx + dir * 40 - 20, tankTop - 24, 40, 14), Qt::AlignCenter, QStringLiteral("vent"));
        const double tx = left ? body.left() - 6 : body.right() + 6;
        const Qt::Alignment al = left ? Qt::AlignRight : Qt::AlignLeft;
        if (pGroup >= 0) gtag(QPointF(tx, tankTop + 52), pGroup, al);
        else tag(QPointF(tx, tankTop + 52), pChan, al);
        if (temp >= 0) tag(QPointF(tx, tankTop + 72), temp, al);
    };
    tank(loxX, kLox, QStringLiteral("LOX"), ch::LT06, out::V4_LOX_VENT, ch::PT04, -1, ch::TT05);
    tank(fuelX, kFuel, QStringLiteral("FUEL"), ch::LT09, out::V6_FUEL_VENT, -1, grp::PT07, ch::TT08);

    // --- Feed lines, pumps, mains --------------------------------------------
    // Groups: speed, and pIn / pOut / flow when the matching *Group flag is set.
    auto feed = [&](double x, const QColor& c, uint8_t outlet, uint8_t mainValve, int pump, int speed, int pIn,
                    bool pInGroup, int pOut, bool pOutGroup, int flow, bool flowGroup, const QString& pumpName,
                    bool left) {
        line(c, {{x, tankBottom}, {x, 430}});
        valve(QPointF(x, 278), true, outlet, false);
        // pump
        const QPointF pc(x, 330);
        const Reading rpm = have_ ? fmt::groupReading(speed, t_, tol_) : Reading{};
        const bool spinning = rpm.valid && rpm.value > 1.0f;
        p.setPen(QPen(c, 2));
        p.setBrush(spinning ? QColor(c.red(), c.green(), c.blue(), 90) : QColor(0x22, 0x28, 0x2e));
        p.drawEllipse(pc, 20, 20);
        p.setBrush(Qt::NoBrush);
        p.setPen(kText);
        p.drawText(QRectF(pc.x() - 20, pc.y() - 8, 40, 16), Qt::AlignCenter, pumpName);
        Q_UNUSED(pump);
        const double side = left ? -1 : 1;
        const Qt::Alignment al = left ? Qt::AlignRight : Qt::AlignLeft;
        auto any = [&](QPointF at, int id, bool group) { group ? gtag(at, id, al) : tag(at, id, al); };
        any(QPointF(x + side * 26, 304), pIn, pInGroup);
        gtag(QPointF(x + side * 26, 330), speed, al);
        any(QPointF(x + side * 26, 356), pOut, pOutGroup);
        valve(QPointF(x, 400), true, mainValve, false);
        any(QPointF(x + side * (left ? 26 : 46), 400), flow, flowGroup);  // clear of the valve tag
    };
    feed(loxX, kLox, out::V8_LOX_TANK_OUTLET, out::V10_LOX_MAIN, 0, grp::ST12, ch::PT11, false, ch::PT13, false,
         ch::FT14, false, QStringLiteral("PU1"), true);
    feed(fuelX, kFuel, out::V13_FUEL_TANK_OUTLET, out::V15_FUEL_MAIN, 1, grp::ST19, grp::PT18, true, grp::PT20, true,
         grp::FT21, true, QStringLiteral("PU2"), false);
    gtag(QPointF(loxX - 26, 278), grp::TT10, Qt::AlignRight);

    // LOX chill-down bleed from the pump outlet
    line(kLox, {{loxX, 362}, {loxX + 52, 362}, {loxX + 52, 378}});
    valve(QPointF(loxX + 52, 370), true, out::V11_LOX_CHILL, false);
    p.setPen(QColor(0x90, 0xa4, 0xae));
    p.drawText(QRectF(loxX + 30, 380, 46, 14), Qt::AlignCenter, QStringLiteral("bleed"));

    // --- Chamber -----------------------------------------------------------
    const double cx = kW / 2;
    line(kLox, {{loxX, 430}, {cx - 14, 430}, {cx - 14, 446}});
    line(kFuel, {{fuelX, 430}, {cx + 14, 430}, {cx + 14, 446}});
    QPainterPath chamber;
    chamber.moveTo(cx - 30, 446);
    chamber.lineTo(cx + 30, 446);
    chamber.lineTo(cx + 30, 482);
    chamber.lineTo(cx + 10, 496);
    chamber.lineTo(cx + 34, 536);
    chamber.lineTo(cx - 34, 536);
    chamber.lineTo(cx - 10, 496);
    chamber.lineTo(cx - 30, 482);
    chamber.closeSubpath();
    const Reading pcRead = have_ ? fmt::groupReading(grp::PC, t_, tol_) : Reading{};
    const float pc = pcRead.valid ? pcRead.value : 0.0f;
    if (pc > 5.0f) {  // flame
        QLinearGradient g(QPointF(cx, 536), QPointF(cx, 560));
        g.setColorAt(0, QColor(255, 180, 60, 230));
        g.setColorAt(1, QColor(255, 80, 20, 0));
        QPainterPath plume;
        plume.moveTo(cx - 32, 536);
        plume.lineTo(cx + 32, 536);
        plume.lineTo(cx + 18, 560);
        plume.lineTo(cx - 18, 560);
        plume.closeSubpath();
        p.fillPath(plume, g);
    }
    p.setPen(QPen(QColor(0xb0, 0xbe, 0xc5), 2));
    p.setBrush(pc > 5.0f ? QColor(0x5d, 0x2a, 0x1a) : QColor(0x26, 0x32, 0x38));
    p.drawPath(chamber);
    p.setBrush(Qt::NoBrush);
    const bool spark = energized(out::E1_IGNITER);
    p.setPen(spark ? QColor(0xff, 0xee, 0x58) : QColor(0x78, 0x90, 0x9c));
    p.drawText(QRectF(cx - 30, 452, 60, 14), Qt::AlignCenter, spark ? QStringLiteral("E1 spark") : QStringLiteral("E1"));

    gtag(QPointF(cx + 42, 452), grp::PC);
    tag(QPointF(cx + 42, 472), ch::PT28D);
    tag(QPointF(cx + 42, 492), ch::WT34);
    gtag(QPointF(cx + 42, 512), grp::IT35);
    gtag(QPointF(cx - 42, 472), grp::TT31, Qt::AlignRight);
    gtag(QPointF(cx - 42, 492), grp::TT26, Qt::AlignRight);
    tag(QPointF(cx - 42, 512), ch::VT33, Qt::AlignRight);

    if (!have_ || !linkUp_) {
        p.resetTransform();
        p.fillRect(rect(), QColor(0, 0, 0, 120));
        QFont big = font();
        big.setPointSizeF(13);
        big.setBold(true);
        p.setFont(big);
        p.setPen(kText);
        p.drawText(rect(), Qt::AlignCenter,
                   have_ ? QStringLiteral("LINK DOWN — values are old\n%1").arg(stale_) : QStringLiteral("Waiting for the PCU…"));
    }
}

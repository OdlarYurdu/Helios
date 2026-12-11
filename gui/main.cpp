// helios1-ground — operator console for the HELIOS 1 test stand.

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMessageBox>
#include <QPalette>
#include <QScreen>
#include <QStyleFactory>
#include <QTimer>
#include <cstdio>

#include "LimitView.h"
#include "Link.h"
#include "MainWindow.h"
#include "Replay.h"

namespace {

void darkTheme(QApplication& app) {
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    QPalette p;
    p.setColor(QPalette::Window, QColor(0x1e, 0x23, 0x28));
    p.setColor(QPalette::WindowText, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Base, QColor(0x15, 0x19, 0x1d));
    p.setColor(QPalette::AlternateBase, QColor(0x1b, 0x20, 0x25));
    p.setColor(QPalette::Text, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Button, QColor(0x2b, 0x31, 0x38));
    p.setColor(QPalette::ButtonText, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Highlight, QColor(0x1e, 0x88, 0xe5));
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::ToolTipBase, QColor(0x2b, 0x31, 0x38));
    p.setColor(QPalette::ToolTipText, QColor(0xe0, 0xe6, 0xec));
    p.setColor(QPalette::Disabled, QPalette::Text, QColor(0x66, 0x70, 0x7a));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x66, 0x70, 0x7a));
    p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x66, 0x70, 0x7a));
    app.setPalette(p);
}

}  // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("helios1-ground"));
    darkTheme(app);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("HELIOS 1 ground station"));
    parser.addHelpOption();
    QCommandLineOption pcu(QStringLiteral("pcu"), QStringLiteral("IP address of the PCU. Default: net.pcu_ip of the --limits "
                                          "file if one is given, else the built-in net.pcu_ip (10.10.0.10)."),
                           QStringLiteral("ip"));
    QCommandLineOption pcuPort(QStringLiteral("pcu-port"), QStringLiteral("UDP port of the PCU (default 5005)."),
                               QStringLiteral("port"), QString::number(helios::kPcuPort));
    QCommandLineOption localPort(QStringLiteral("local-port"), QStringLiteral("UDP port we listen on (default 5006)."),
                                 QStringLiteral("port"), QString::number(helios::kGroundPort));
    QCommandLineOption recordDir(QStringLiteral("record-dir"), QStringLiteral("Folder for CSV recordings."),
                                 QStringLiteral("dir"), QDir::home().filePath(QStringLiteral("helios1-recordings")));
    QCommandLineOption limits(QStringLiteral("limits"),
                              QStringLiteral("The limits file on the PCU's SD card, to show its values (limit lines, abort "
                                             "panel). Not needed for the built-in values or config/helios1-limits.txt."),
                              QStringLiteral("file"));
    QCommandLineOption replay(QStringLiteral("replay"),
                              QStringLiteral("Replay a recorded test instead of connecting: the PCU's SD log (LOGnnnn.H1L) "
                                             "or a console recording (helios1_*.csv). Opens no network port and sends "
                                             "nothing."),
                              QStringLiteral("file"));
    QCommandLineOption at(QStringLiteral("at"), QStringLiteral("With --replay: start at this log time in seconds."),
                          QStringLiteral("seconds"));
    QCommandLineOption screenshot(QStringLiteral("screenshot"),
                                  QStringLiteral("With --replay: save the window as a PNG (at --at) and quit."),
                                  QStringLiteral("png"));
    parser.addOptions({pcu, pcuPort, localPort, recordDir, limits, replay, at, screenshot});
    parser.process(app);

    LimitView limitView;
    if (parser.isSet(limits)) {
        QString why;
        if (!limitView.loadFile(parser.value(limits), &why)) {
            QMessageBox::warning(nullptr, QStringLiteral("HELIOS 1"),
                                 QStringLiteral("Cannot use the limits file %1: %2\n\nThe console runs without it.")
                                     .arg(parser.value(limits), why));
        }
    }

    // A replay: no Link, so no socket and nothing sent.
    if (parser.isSet(replay)) {
        Replay r;
        QString why;
        const helios::Limits* f = limitView.fileLimits();
        if (!r.load(parser.value(replay), f ? f->info.crc : 0, &why)) {
            std::fprintf(stderr, "cannot replay %s: %s\n", qPrintable(parser.value(replay)), qPrintable(why));
            if (!parser.isSet(screenshot))
                QMessageBox::critical(nullptr, QStringLiteral("HELIOS 1"),
                                      QStringLiteral("Cannot replay %1: %2").arg(parser.value(replay), why));
            return 1;
        }
        std::printf("replay: %s\n", qPrintable(r.summary()));
        if (r.t0Ms() >= 0) std::printf("T0 (first START) at %.3f s\n", static_cast<double>(r.t0Ms()) / 1000.0);
        if (r.abortMs() >= 0) std::printf("abort at %.3f s\n", static_cast<double>(r.abortMs()) / 1000.0);
        std::fflush(stdout);
        MainWindow w(nullptr, &r, QString(), limitView);
        r.seek(parser.isSet(at) ? static_cast<qint64>(parser.value(at).toDouble() * 1000.0) : 0);
        if (parser.isSet(screenshot)) {
            w.resize(1600, 980);
            w.show();
            const QString png = parser.value(screenshot);
            QTimer::singleShot(800, &w, [&w, png] {
                const bool ok = w.grab().save(png);
                std::printf("%s %s\n", ok ? "wrote" : "cannot write", qPrintable(png));
                QApplication::exit(ok ? 0 : 1);
            });
            return app.exec();
        }
        const QRect avail = app.primaryScreen() ? app.primaryScreen()->availableGeometry() : QRect(0, 0, 1600, 980);
        if (avail.width() < 1600 || avail.height() < 980) w.showMaximized();
        else {
            w.resize(1600, 980);
            w.show();
        }
        return app.exec();
    }

    // Where the PCU is: --pcu, else the address in the limits file, else the
    // built-in address (net.pcu_ip, the stand network).
    QString pcuIp;
    if (parser.isSet(pcu)) {
        pcuIp = parser.value(pcu);
    } else {
        const helios::Limits* f = limitView.fileLimits();
        char ip[16];
        helios::formatIp4(f ? f->cfg.pcuIp : helios::builtInLimits().cfg.pcuIp, ip, sizeof ip);
        pcuIp = QString::fromLatin1(ip);
    }
    const QHostAddress pcuAddress(pcuIp);
    if (pcuAddress.isNull()) {
        QMessageBox::critical(nullptr, QStringLiteral("HELIOS 1"), QStringLiteral("Not an IP address: %1").arg(pcuIp));
        return 1;
    }

    Link link(pcuAddress, static_cast<quint16>(parser.value(pcuPort).toUInt()),
              static_cast<quint16>(parser.value(localPort).toUInt()));
    QString error;
    if (!link.start(&error)) {
        QMessageBox::critical(nullptr, QStringLiteral("HELIOS 1"),
                              QStringLiteral("Cannot open UDP port %1: %2").arg(parser.value(localPort), error));
        return 1;
    }

    MainWindow w(&link, nullptr, parser.value(recordDir), limitView);
    // A laptop screen (1366 x 768, 1536 x 864 at 125 %) is smaller than the
    // default size: fill it instead of hanging over the edges.
    const QRect avail = app.primaryScreen() ? app.primaryScreen()->availableGeometry() : QRect(0, 0, 1600, 980);
    if (avail.width() < 1600 || avail.height() < 980) {
        w.showMaximized();
    } else {
        w.resize(1600, 980);
        w.show();
    }
    return app.exec();
}

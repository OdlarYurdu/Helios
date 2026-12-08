// helios1-ground — operator console for the HELIOS 1 test stand.

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMessageBox>
#include <QPalette>
#include <QStyleFactory>

#include "Link.h"
#include "MainWindow.h"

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
    QCommandLineOption pcu(QStringLiteral("pcu"), QStringLiteral("IP address of the PCU (default 127.0.0.1 = simulator)."),
                           QStringLiteral("ip"), QStringLiteral("127.0.0.1"));
    QCommandLineOption pcuPort(QStringLiteral("pcu-port"), QStringLiteral("UDP port of the PCU (default 5005)."),
                               QStringLiteral("port"), QString::number(helios::kPcuPort));
    QCommandLineOption localPort(QStringLiteral("local-port"), QStringLiteral("UDP port we listen on (default 5006)."),
                                 QStringLiteral("port"), QString::number(helios::kGroundPort));
    QCommandLineOption recordDir(QStringLiteral("record-dir"), QStringLiteral("Folder for CSV recordings."),
                                 QStringLiteral("dir"), QDir::home().filePath(QStringLiteral("helios1-recordings")));
    parser.addOptions({pcu, pcuPort, localPort, recordDir});
    parser.process(app);

    Link link(QHostAddress(parser.value(pcu)), static_cast<quint16>(parser.value(pcuPort).toUInt()),
              static_cast<quint16>(parser.value(localPort).toUInt()));
    QString error;
    if (!link.start(&error)) {
        QMessageBox::critical(nullptr, QStringLiteral("HELIOS 1"),
                              QStringLiteral("Cannot open UDP port %1: %2").arg(parser.value(localPort), error));
        return 1;
    }

    MainWindow w(&link, parser.value(recordDir));
    w.resize(1600, 980);
    w.show();
    return app.exec();
}

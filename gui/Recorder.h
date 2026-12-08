// Writes every telemetry packet to a CSV file: a backup of the SD-card log
// on the pad (HEL1-ELEC-001 §6). Starts by itself when the stand leaves
// SAFE and stops when it is SAFE again.
#pragma once

#include <QFile>
#include <QString>
#include <QTextStream>

#include "helios/protocol.h"

class Recorder {
public:
    explicit Recorder(QString directory);

    bool start(QString* error = nullptr);
    void stop();
    bool isRecording() const { return file_.isOpen(); }
    QString fileName() const { return file_.fileName(); }
    QString directory() const { return dir_; }
    void write(double groundSec, quint32 pcuMs, const helios::Telemetry& t);

private:
    QString dir_;
    QFile file_;
    QTextStream out_;
};

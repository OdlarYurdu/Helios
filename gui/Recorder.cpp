#include "Recorder.h"

#include <QDateTime>
#include <QDir>

using namespace helios;

Recorder::Recorder(QString directory) : dir_(std::move(directory)) {}

bool Recorder::start(QString* error) {
    if (isRecording()) return true;
    QDir().mkpath(dir_);
    const QString name = QStringLiteral("helios1_%1.csv").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    file_.setFileName(QDir(dir_).filePath(name));
    if (!file_.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (error) *error = file_.errorString();
        return false;
    }
    out_.setDevice(&file_);
    out_ << "ground_s,pcu_ms,state,t_ms,outputs,inputs,flags,checks,pump1_cmd_krpm,pump2_cmd_krpm,tvc1_cmd_deg,tvc2_cmd_deg,stage_s,abort_reason,abort_channel";
    for (int c = 0; c < kChannelCount; ++c) out_ << ',' << kChannels[c].tag;
    for (int c = 0; c < kChannelCount; ++c) out_ << ",status_" << kChannels[c].tag;
    out_ << '\n';
    return true;
}

void Recorder::stop() {
    if (!isRecording()) return;
    out_.flush();
    file_.close();
}

void Recorder::write(double groundSec, quint32 pcuMs, const Telemetry& t) {
    if (!isRecording()) return;
    out_ << QString::number(groundSec, 'f', 3) << ',' << pcuMs << ',' << stateName(t.state) << ',' << t.tMs << ','
         << t.outputs << ',' << t.inputs << ',' << t.flags << ',' << t.checks << ',' << t.pumpCmdKrpm[0] << ','
         << t.pumpCmdKrpm[1] << ',' << t.tvcCmdDeg[0] << ',' << t.tvcCmdDeg[1] << ',' << t.stageSeconds << ','
         << abortReasonText(t.abortReason) << ',';  // the texts have no commas
    if (t.abortChannel < kChannelCount) out_ << kChannels[t.abortChannel].tag;
    for (int c = 0; c < kChannelCount; ++c) out_ << ',' << t.value[c];
    for (int c = 0; c < kChannelCount; ++c) out_ << ',' << t.status[c];
    out_ << '\n';
}

#include "servo.h"

#include <cmath>

namespace helios {
namespace fw {

float ServoDriver::clampDeg(float d) const {
    if (!(d == d)) return 0.0f;  // NaN -> centre
    if (d < cal_.minDeg) return cal_.minDeg;
    if (d > cal_.maxDeg) return cal_.maxDeg;
    return d;
}

uint16_t ServoDriver::pulseFor(float deg) const {
    const float d = clampDeg(deg) * (cal_.invert ? -1.0f : 1.0f);
    float us = static_cast<float>(cal_.centerUs) + d * cal_.usPerDeg;
    if (us < static_cast<float>(cal_.minUs)) us = cal_.minUs;
    if (us > static_cast<float>(cal_.maxUs)) us = cal_.maxUs;
    return static_cast<uint16_t>(std::lround(us));
}

void ServoDriver::update(uint32_t nowMs, bool enabled, float targetDeg, bool feedbackValid, float feedbackDeg) {
    fbValid_ = feedbackValid;
    if (!enabled) {
        if (enabled_ || pulseUs_ != 0) pwm_.disable(ch_);
        enabled_ = false;
        pulseUs_ = 0;
        settled_ = false;
        bad_ = false;
        fault_ = false;
        errDeg_ = 0;
        return;
    }

    const float target = clampDeg(targetDeg);
    if (!enabled_) {
        // Start from where the servo is, so it does not jump on power-up.
        cmdDeg_ = feedbackValid ? clampDeg(feedbackDeg) : target;
        lastMs_ = nowMs;
        enabled_ = true;
        fault_ = false;
        bad_ = false;
    }

    const float dt = static_cast<float>(nowMs - lastMs_) / 1000.0f;
    lastMs_ = nowMs;
    const float maxStep = cal_.slewDegPerS * dt;
    const float diff = target - cmdDeg_;
    if (std::fabs(diff) <= maxStep) {
        cmdDeg_ = target;
    } else {
        cmdDeg_ += diff > 0 ? maxStep : -maxStep;
    }
    settled_ = cmdDeg_ == target;

    pulseUs_ = pulseFor(cmdDeg_);
    pwm_.setPulseUs(ch_, pulseUs_);

    // Feedback check (only once the command has stopped moving).
    if (feedbackValid) {
        errDeg_ = feedbackDeg - cmdDeg_;
        const bool badNow = settled_ && std::fabs(errDeg_) > cal_.toleranceDeg;
        if (badNow && !bad_) badSince_ = nowMs;
        bad_ = badNow;
        if (bad_ && nowMs - badSince_ >= cal_.faultMs) fault_ = true;
        if (!bad_) fault_ = false;
    } else {
        errDeg_ = 0;
        bad_ = false;
    }
}

}  // namespace fw
}  // namespace helios

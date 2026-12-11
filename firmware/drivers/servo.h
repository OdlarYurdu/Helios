// HELIOS 1 firmware — position servo on a PWM output, with analog position
// feedback (TVC servos: ZT-40-1/2 on AFE-S3 / AFE-S5 input 7, read by the
// sensor front end into the Snapshot).
//
// Calibration values are PLACEHOLDERS until the TVC servos are chosen and
// measured on the bench: set centerUs / usPerDeg so the feedback matches.
#pragma once

#include <cstdint>

#include "servo_pwm.h"

namespace helios {
namespace fw {

struct ServoCal {
    uint16_t centerUs = 1500;   // pulse at 0°
    float usPerDeg = 10.0f;     // PLACEHOLDER (≈ ±50° over 1000–2000 µs)
    bool invert = false;        // servo mounted mirrored
    float minDeg = -10.0f;      // mechanical stops of the gimbal
    float maxDeg = 10.0f;
    uint16_t minUs = 1000;      // pulse limits the servo accepts
    uint16_t maxUs = 2000;
    float slewDegPerS = 20.0f;  // soft move, no jerk on a ~300 kgf servo
    // Feedback check: |feedback - command| > toleranceDeg for faultMs after
    // the command has settled -> fault (reported, not an abort).
    float toleranceDeg = 0.5f;
    uint16_t faultMs = 300;
};

class ServoDriver {
public:
    ServoDriver(PwmOut& pwm, uint8_t channel, const ServoCal& cal = ServoCal{})
        : pwm_(pwm), ch_(channel), cal_(cal) {}

    // enabled = false: no pulses (servo limp, also unpowered in SAFE).
    // feedbackValid / feedbackDeg: the position channel from the Snapshot.
    void update(uint32_t nowMs, bool enabled, float targetDeg, bool feedbackValid, float feedbackDeg);

    // Pulse width for an angle, after limits. Public for tests.
    uint16_t pulseFor(float deg) const;

    bool enabled() const { return enabled_; }
    float commandDeg() const { return cmdDeg_; }   // after slew limit
    uint16_t pulseUs() const { return pulseUs_; }
    bool settled() const { return settled_; }
    bool fault() const { return fault_; }
    bool feedbackMissing() const { return enabled_ && !fbValid_; }
    float errorDeg() const { return errDeg_; }
    const ServoCal& cal() const { return cal_; }

private:
    float clampDeg(float d) const;

    PwmOut& pwm_;
    uint8_t ch_;
    ServoCal cal_;
    bool enabled_ = false;
    float cmdDeg_ = 0;
    uint16_t pulseUs_ = 0;
    uint32_t lastMs_ = 0;
    bool settled_ = false;
    bool fbValid_ = false;
    float errDeg_ = 0;
    uint32_t badSince_ = 0;
    bool bad_ = false;
    bool fault_ = false;
};

}  // namespace fw
}  // namespace helios

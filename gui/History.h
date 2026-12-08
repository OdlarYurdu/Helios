// Last 60 s of every channel, for the plots. 50 Hz x 60 s = 3000 samples.
#pragma once

#include <array>
#include <vector>

#include "helios/channels.h"

class History {
public:
    static constexpr int kCapacity = 3000;

    History() : time_(kCapacity) {
        for (auto& v : values_) v.resize(kCapacity);
    }

    void add(double tSec, const float* value) {
        time_[head_] = tSec;
        for (int c = 0; c < helios::kChannelCount; ++c) values_[c][head_] = value[c];
        head_ = (head_ + 1) % kCapacity;
        if (size_ < kCapacity) ++size_;
    }

    void clear() { size_ = 0; head_ = 0; }
    int size() const { return size_; }
    // i = 0 is the oldest sample.
    double time(int i) const { return time_[index(i)]; }
    float value(int channel, int i) const { return values_[channel][index(i)]; }
    double newestTime() const { return size_ ? time(size_ - 1) : 0.0; }

private:
    int index(int i) const { return (head_ - size_ + i + kCapacity) % kCapacity; }

    std::vector<double> time_;
    std::array<std::vector<float>, helios::kChannelCount> values_;
    int head_ = 0;
    int size_ = 0;
};

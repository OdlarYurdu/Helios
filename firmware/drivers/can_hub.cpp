#include "can_hub.h"

namespace helios {
namespace fw {

CanHub::CanHub(CanBus& bus) : bus_(bus) {
    for (auto& p : ports_) p.hub = this;
}

void CanHub::pull() {
    CanFrame f;
    // Bounded: a babbling bus cannot hold up the loop.
    for (int n = 0; n < kQueue && bus_.read(f); ++n) {
        for (auto& p : ports_) {
            if (p.count == kQueue) {
                ++dropped_;
                continue;
            }
            p.q[p.head] = f;
            p.head = static_cast<uint8_t>((p.head + 1) % kQueue);
            ++p.count;
        }
    }
}

bool CanHub::Port::read(CanFrame& f) {
    if (!count) hub->pull();
    if (!count) return false;
    f = q[tail];
    tail = static_cast<uint8_t>((tail + 1) % kQueue);
    --count;
    return true;
}

}  // namespace fw
}  // namespace helios

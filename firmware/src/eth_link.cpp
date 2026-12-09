#include "eth_link.h"

#include <Arduino.h>
#include <QNEthernet.h>

namespace helios::fw {
namespace {

namespace qn = qindesign::network;

const IPAddress kPcuIp(10, 10, 0, 10);
const IPAddress kNetmask(255, 255, 255, 0);
const IPAddress kGateway(10, 10, 0, 1);  // not used on the point-to-point fiber

// Heartbeats (20 Hz) and commands: a few packets can queue between two
// loop() passes. The default queue of 1 would drop all but the newest.
qn::EthernetUDP g_udp(16);

class UdpSink final : public PacketSink {
public:
    bool send(const uint8_t* data, size_t len, uint32_t ip) override {
        const IPAddress to(static_cast<uint8_t>(ip & 0xFF), static_cast<uint8_t>((ip >> 8) & 0xFF),
                           static_cast<uint8_t>((ip >> 16) & 0xFF), static_cast<uint8_t>(ip >> 24));
        return g_udp.send(to, kGroundPort, data, len);
    }
};

UdpSink g_sink;
PcuRuntime* g_rt = nullptr;  // built in linkBegin (needs the sequencer)

uint32_t pack(const IPAddress& a) {
    return static_cast<uint32_t>(a[0]) | (static_cast<uint32_t>(a[1]) << 8) |
           (static_cast<uint32_t>(a[2]) << 16) | (static_cast<uint32_t>(a[3]) << 24);
}

}  // namespace

void linkBegin(Sequencer& seq, LogWriter* log) {
    static PcuRuntime rt(seq, g_sink, log);  // static, no heap
    g_rt = &rt;
    if (!qn::Ethernet.begin(kPcuIp, kNetmask, kGateway)) {
        Serial.println("ETH: begin failed (no PHY?): link DOWN, heartbeat watch will keep the PCU safe");
    }
    if (!g_udp.begin(kPcuPort)) Serial.println("ETH: cannot open UDP port");
    Serial.printf("ETH: PCU 10.10.0.10 UDP %u\n", kPcuPort);
}

void linkPoll(uint32_t nowMs, uint32_t nowUs) {
    if (g_rt == nullptr) return;
    // Bounded: a flood cannot starve the 1 kHz tick.
    for (int i = 0; i < 16; ++i) {
        const int size = g_udp.parsePacket();
        if (size < 0) break;
        g_rt->onDatagram(g_udp.data(), static_cast<size_t>(size), pack(g_udp.remoteIP()), nowMs, nowUs);
    }
}

void linkTick(uint32_t nowMs, uint32_t nowUs, const Snapshot& snap) {
    if (g_rt != nullptr) g_rt->tick(nowMs, nowUs, snap);
}

void linkSetSdOk(bool ok) {
    if (g_rt != nullptr) g_rt->setSdOk(ok);
}

void linkSetActuatorHealth(uint16_t bits, uint8_t vescFault1, uint8_t vescFault2) {
    if (g_rt != nullptr) g_rt->setActuatorHealth(bits, vescFault1, vescFault2);
}

bool linkCableUp() { return qn::Ethernet.linkState(); }

const PcuRuntime& linkRuntime() { return *g_rt; }

}  // namespace helios::fw

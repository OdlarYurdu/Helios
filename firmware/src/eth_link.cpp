#include "eth_link.h"

#include <Arduino.h>
#include <QNEthernet.h>

#include "helios/crc32.h"

namespace helios::fw {
namespace {

namespace qn = qindesign::network;

const IPAddress kNetmask(255, 255, 255, 0);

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
LogWriter* g_log = nullptr;

// To the terminal and the SD log: on the stand nobody reads the terminal.
void say(const char* text) {
    Serial.println(text);
    if (g_log != nullptr) g_log->text(micros(), text);
}

uint32_t pack(const IPAddress& a) {
    return static_cast<uint32_t>(a[0]) | (static_cast<uint32_t>(a[1]) << 8) |
           (static_cast<uint32_t>(a[2]) << 16) | (static_cast<uint32_t>(a[3]) << 24);
}

}  // namespace

void linkBegin(Sequencer& seq, LogWriter* log) {
    static PcuRuntime rt(seq, g_sink, log);  // static, no heap
    g_rt = &rt;
    g_log = log;
    {
        // Replay guard: a command token that differs every boot (chip id,
        // cycle count after the SD and limits set-up, RTC), so a datagram
        // recorded before a restart does not match either.
        const uint32_t words[5] = {HW_OCOTP_CFG0, HW_OCOTP_CFG1, ARM_DWT_CYCCNT, static_cast<uint32_t>(rtc_get()),
                                   micros()};
        rt.seedCommandToken(crc32(reinterpret_cast<const uint8_t*>(words), sizeof words));
    }
    // net.pcu_ip from the limits file (10.10.0.10 built in); /24 on the fiber.
    const uint32_t ip = seq.limits().cfg.pcuIp;
    const IPAddress pcuIp(static_cast<uint8_t>(ip >> 24), static_cast<uint8_t>((ip >> 16) & 0xFF),
                          static_cast<uint8_t>((ip >> 8) & 0xFF), static_cast<uint8_t>(ip & 0xFF));
    const IPAddress gateway(pcuIp[0], pcuIp[1], pcuIp[2], 1);  // not used on the point-to-point fiber
    if (!qn::Ethernet.begin(pcuIp, kNetmask, gateway)) {
        say("eth: begin failed (no PHY?): no link to the console");
    }
    if (!g_udp.begin(kPcuPort)) say("eth: cannot open the UDP port: no link to the console");
    Serial.printf("ETH: PCU %u.%u.%u.%u UDP %u\n", pcuIp[0], pcuIp[1], pcuIp[2], pcuIp[3], kPcuPort);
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
    if (g_rt == nullptr) return;
    g_rt->tick(nowMs, nowUs, snap);
    // Cable or converter unplugged, for the log: why a heartbeat was lost.
    static bool cableUp = false, noCableSaid = false;
    static const uint32_t firstMs = nowMs;
    const bool up = qn::Ethernet.linkState();
    if (up != cableUp) {
        cableUp = up;
        noCableSaid = true;
        say(up ? "eth: cable up" : "eth: cable link lost (cable or media converter)");
    } else if (!noCableSaid && nowMs - firstMs >= 10000) {  // the link takes a few seconds after boot
        noCableSaid = true;
        say("eth: no link since boot: cannot see the console (cable or media converter)");
    }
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

// HELIOS 1 PCU — operator link on the Teensy 4.1 Ethernet port (QNEthernet).
//
// UDP over fiber: Teensy 100BASE-TX -> media converter -> multimode fiber
// (~1 km) -> media converter -> laptop. Protocol: docs/PROTOCOL.md. The
// protocol logic, the heartbeat watch and the logging are PcuRuntime
// (common/, tested on the PC); this file is only the socket.
//
// Fixed addresses, no DHCP (a DHCP wait must never block the PCU):
//   PCU            10.10.0.10/24 (net.pcu_ip in the limits file), UDP 5005
//   ground laptop  10.10.0.2 (any address in 10.10.0.x works: the PCU answers
//                  the address of the last valid heartbeat), UDP 5006
#pragma once

#include <cstdint>

#include "helios/pcu_runtime.h"

namespace helios::fw {

// Starts Ethernet (static IP, does not wait for the link) and the UDP socket.
// log may be nullptr (no SD card).
void linkBegin(Sequencer& seq, LogWriter* log);

// Every loop() pass: hands received datagrams to the runtime.
void linkPoll(uint32_t nowMs, uint32_t nowUs);

// Once per millisecond, after the sensors filled snap: sequencer step,
// heartbeat watch, events, 50 Hz telemetry, SD log.
void linkTick(uint32_t nowMs, uint32_t nowUs, const Snapshot& snap);

// SD log state: the telemetry SdOk flag and the sequencer's SD rule (no ARM
// without a log, cold abort if it stops before ignition). Every tick (a card can fail).
void linkSetSdOk(bool ok);

// Actuator health for telemetry and the log. Every tick.
void linkSetActuatorHealth(uint16_t bits, uint8_t vescFault1, uint8_t vescFault2);

bool linkCableUp();
const PcuRuntime& linkRuntime();

}  // namespace helios::fw

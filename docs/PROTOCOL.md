# Link protocol: PCU ↔ ground station

Source of truth: [`common/include/helios/protocol.h`](../common/include/helios/protocol.h).
Both sides compile that file, so they cannot drift apart.

## Transport

- UDP over fiber Ethernet (100BASE-TX on the Teensy → media converter → multimode fiber → media converter → laptop).
- The PCU listens on **UDP 5005**. The ground station listens on **UDP 5006**.
- The PCU sends telemetry to the address its last valid heartbeat or command came from.
- There is **no wireless** anywhere in the command or abort path (HEL1-ELEC-002 §6.6).
- Fixed addresses, no DHCP: PCU **10.10.0.10/24**, laptop **10.10.0.2** (any 10.10.0.x works).
  Start the console with `helios1-ground --pcu 10.10.0.10`.
- On the Teensy the protocol side is `PcuRuntime` (`common/src/pcu_runtime.cpp`, tested on the PC);
  `firmware/src/eth_link.cpp` is only the QNEthernet socket.

## Packet

Every packet, in both directions:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 2 | Magic `0x48 0x31` ("H1") |
| 2 | 1 | Protocol version (now **3**) |
| 3 | 1 | Message type |
| 4 | 4 | Sequence number, counts up per sender |
| 8 | 4 | Sender time, ms since boot |
| 12 | 2 | Payload length *N* |
| 14 | *N* | Payload |
| 14+*N* | 4 | CRC-32 (IEEE, same as zlib) over bytes 0 … 13+*N* |

All numbers are little-endian; floats are IEEE-754 32-bit.
A packet with a wrong magic, version, length or CRC is dropped without an answer.

## Messages

| Type | Name | Direction | Rate | Payload |
|---:|---|---|---|---|
| 1 | Telemetry | PCU → ground | 50 Hz | see below |
| 2 | Event | PCU → ground | when something happens | code u8, channel u8, arg u16, value f32 |
| 3 | Ack | PCU → ground | one per command | command seq u32, command u8, result u8 |
| 16 | Command | ground → PCU | on operator action | command u8, argument u32 |
| 17 | Heartbeat | ground → PCU | 20 Hz | empty |

### Telemetry payload

| Field | Type | Notes |
|---|---|---|
| state | u8 | `State` (SAFE = 0 … SAFING = 11) |
| abort reason | u8 | `AbortReason`, 0 = none |
| abort channel | u8 | channel that caused it, 255 = none |
| stage | u8 | burn time in s |
| t | i32 | ms from T0, negative during the count |
| outputs | u16 | bit per output OUT0–OUT15 (commanded) |
| inputs | u16 | bit per input IN0–IN9 |
| flags | u16 | bit 0 SIM, 1 link alive, 2 config locked, 3 pair warning, 4 countdown, 5 SD OK, 6 limits OK (version 3) |
| checks | u16 | go/no-go bits |
| pump commands | 2 × f32 | krpm |
| TVC commands | 2 × f32 | degrees, 0 in SAFE (added in protocol version 2) |
| limits source | u8 | 0 built-in (simulator), 1 file on the SD card (added in version 3) |
| limits error | u8 | `LimitsError`, 0 = OK; anything else: ARM is refused |
| limits version | u16 | `version` line of the limits file |
| limits error line | u16 | line of the first error in the file, 0 = none |
| limits CRC | u32 | CRC-32 of the whole limits file: which file the PCU uses |
| channel count | u8 | must equal the receiver's table (53) or the packet is rejected |
| values | 53 × f32 | engineering units, see `channels.cpp` |
| status | 53 × u8 | OK, broken wire, short, no data, not fitted |

The 50 Hz stream is decimated. The PCU logs every raw sample to its SD card;
the ground station's CSV is the backup copy.

### Commands

| Code | Command | Argument | Allowed in |
|---:|---|---|---|
| 1 | ARM | — | SAFE, with a good limits file + E-stop chain + ARM key + heartbeat |
| 2 | PRESSURIZE | — | ARMED, after pre-charge, VALVES switch on |
| 3 | FIRE | — | READY, all go/no-go checks green |
| 4 | ABORT | — | any state |
| 5 | SAFE | — | ARMED, or SAFING once the pumps have stopped |
| 6 | SET STAGE | 1, 3, 5 or 10 s | SAFE |
| 7 | SET OUTPUT | `(output << 1) \| on` | SAFE, valves and beacon/siren only (check-out) |
| 8 | HOLD | — | TERMINAL before T-1.5 s |
| 100 | SIM SWITCH | `(input << 1) \| on` | simulator only |
| 101 | SIM FAULT | `(fault << 1) \| on` | simulator only |

Ack results: 0 accepted, 1 not allowed in this state, 2 blocked by a switch or
check, 3 bad argument, 4 unknown command, 5 no valid limits file (ARM only,
version 3; see [LIMITS.md](LIMITS.md)).

The ground station sends **ABORT three times** in a row, so one lost packet cannot
stop it. A command with no Ack within 1 s is shown as "No answer from the PCU".

## Timing rules

- Heartbeat every 50 ms. If the PCU hears none for **250 ms** (built-in;
  `link.heartbeat_timeout_ms` in the limits file), it aborts
  (cold states → SAFING, hot states → controlled shutdown).
- The ground station shows **LINK DOWN** after 500 ms without telemetry.

## Changing the protocol

Change `protocol.h`/`protocol.cpp`, raise `kProtocolVersion`, run the tests,
and flash the PCU and update the laptop together. A version mismatch is rejected,
not misread.

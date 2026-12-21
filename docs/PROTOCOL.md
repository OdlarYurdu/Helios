# Link protocol: PCU ↔ ground station

Source of truth: [`common/include/helios/protocol.h`](../common/include/helios/protocol.h).
Both sides compile that file, so they cannot drift apart.

## Transport

- UDP over fiber Ethernet (100BASE-TX on the Teensy → media converter → multimode fiber → media converter → laptop).
- The PCU listens on **UDP 5005**. The ground station listens on **UDP 5006**.
- The PCU sends telemetry to the address its last valid heartbeat or command came from;
  from ARMED to PURGE only the console that ARMED counts (see *One console* below).
- There is **no wireless** anywhere in the command or abort path (HEL1-ELEC-002 §6.6).
- Fixed addresses, no DHCP: PCU **10.10.0.10/24**, laptop **10.10.0.2** (any 10.10.0.x works).
  Start the console with `helios1-ground --pcu 10.10.0.10`.
- On the Teensy the protocol side is `PcuRuntime` (`common/src/pcu_runtime.cpp`, tested on the PC);
  `firmware/src/eth_link.cpp` is only the QNEthernet socket.

## Security model

The link is a closed, wired, point-to-point network: one PCU, one laptop,
one fiber, nothing else on it. The protocol is built for that and **does not
authenticate** anyone:

- **No keys, no signatures, no encryption.** The CRC-32 catches damaged
  packets, not forged ones. Anyone who can put a packet on the fiber can send
  every command.
- **One console per test** (version 11). In SAFE the PCU takes commands from
  any sender and sends its telemetry to whoever sent the last valid heartbeat
  or command. The console whose ARM is accepted then **owns the test** until
  SAFING: from ARMED to PURGE another address's heartbeats are ignored (they
  do not keep the link alive, so a frozen owner still makes the PCU abort
  after 250 ms), its commands are refused with Ack result 7 *not owner*, and
  only its ABORT runs. Acks go back to the sender; telemetry and events stay
  with the owner. In SAFING and SAFE the lock is off, so a backup laptop can
  take over after an abort and send SAFE. The SD log names each stranger once
  per lock (a Text record) and keeps its refused commands
  (`second_console_heartbeats_do_not_keep_the_test_alive`,
  `second_console_is_refused_its_abort_runs_it_takes_over_after_safing`).
  The owner is told apart by its IP address only: give every laptop a fixed
  address, and do not change it during a test.
- **ABORT always runs**, from any sender, in every state, and is never
  dropped as a repeat. A forged packet can stop a test; it cannot get past
  the interlocks (key switch and the other hardware inputs, pre-charge,
  checks), and the heartbeat timeout, the redlines and the hardware E-stop
  (which cuts the valve supply, not software) all stay in charge.
- **Replay guard** (version 12). A datagram the network repeats (same
  sender, sequence number and command, within 2 s) runs once
  (`repeated_command_datagram_runs_once`). Beyond that, the PCU keeps a
  32-bit **command token**: it sends it in every Telemetry and Ack, and draws
  a new one after every command it runs. ARM, PRESSURIZE, FIRE, SET STAGE and
  SET OUTPUT *on* must carry the token now in force; a recorded packet played
  back later carries an old one and is refused with Ack result 8 *stale
  token*, not run (`old_command_played_back_later_is_refused`). ABORT, HOLD,
  SAFE and SET OUTPUT *off* only make the stand safer and run with any token
  (`token_needed_to_start_not_to_stop`). The first token after power-on comes
  from the chip's fuses, cycle counter and clocks, so a log of yesterday's
  test does not fit today's. This stops a playback, **not a forgery**: the
  token is on the fiber in clear, so someone who can read it and send can
  still copy it. The console keeps the token from the PCU packet with the
  highest sequence number (a reordered older one does not bring back an old
  token); a packet more than 64 behind is a new PCU boot, and so is the
  PCU's *stale token* answer to the console's own command (a restart in the
  PCU's first second: one press refused, the next goes through;
  `CommandTokenTracker` in `protocol.h`).

What keeps it safe is the wiring: no wireless anywhere in the command path
(HEL1-ELEC-002 §6.6), no route to another network, the laptop used for
nothing else on test day. If the stand ever needs a shared or routed network,
the protocol needs a message authentication code (e.g. HMAC-SHA256 with a key
on both sides, over the token too) first; that is a protocol version change.

## Packet

Every packet, in both directions:

| Offset | Size | Field |
|---:|---:|---|
| 0 | 2 | Magic `0x48 0x31` ("H1") |
| 2 | 1 | Protocol version (now **12**) |
| 3 | 1 | Message type |
| 4 | 4 | Sequence number, counts up per sender |
| 8 | 4 | Sender time, ms since boot |
| 12 | 2 | Payload length *N* |
| 14 | *N* | Payload |
| 14+*N* | 4 | CRC-32 (IEEE, same as zlib) over bytes 0 … 13+*N* |

All numbers are little-endian; floats are IEEE-754 32-bit.
A packet with a wrong magic, version, length or CRC is dropped without an answer.

A command datagram the network delivers twice (same sender, sequence number,
command and argument, within 2 s) is answered again with the first Ack and
**not run a second time**. ABORT always runs. The console gives every packet
a new sequence number and the newest command token, so a command typed again
always runs; the same bytes sent again after 2 s are refused as stale
(version 12).

## Messages

| Type | Name | Direction | Rate | Payload |
|---:|---|---|---|---|
| 1 | Telemetry | PCU → ground | 50 Hz | see below |
| 2 | Event | PCU → ground | when something happens | code u8, channel u8, arg u16, value f32 (`EventCode` in `types.h`; 14 = check-out outputs switched off by the PCU, arg = output bits, value = why: 1 ABORT, 2 heartbeat lost, 3 60 s limit. Added in v0.9.16 without a version change: an older console shows it as "Event 14") |
| 3 | Ack | PCU → ground | one per command | command seq u32, command u8, result u8 (`AckResult`; version 9: 6 = NoLog, ARM without an SD card log; version 11: 7 = NotOwner, another console ARMED this test; version 12: 8 = StaleToken), command token u32 (version 12: the token in force after this command) |
| 4 | Limits | PCU → ground | one page every 100 ms | the settings in use, see below (version 4; pages with a kind byte and the channel pages since version 5; START hold time and pressure reference since version 6) |
| 16 | Command | ground → PCU | on operator action | command u8, argument u32, command token u32 (version 12: from the PCU's newest Telemetry or Ack, see the replay guard) |
| 17 | Heartbeat | ground → PCU | 20 Hz | empty |

### Telemetry payload

| Field | Type | Notes |
|---|---|---|
| state | u8 | `State` (SAFE = 0 … SAFING = 11) |
| abort reason | u8 | `AbortReason`, 0 = none; 16 = output stage (A20) lost (version 7), or the watchdog latched (version 8); 17 = the SD card log stopped before ignition (version 9); 18 = a pump controller (VESC) reports a fault from TERMINAL on (version 10), abort channel ST-12-1 (LOX pump) or ST-19-1 (fuel pump) |
| abort channel | u8 | channel that caused it, 255 = none |
| stage | u8 | burn time in s |
| t | i32 | ms from T0, negative during the count |
| outputs | u16 | bit per output OUT0–OUT15 (commanded) |
| inputs | u16 | bit per input IN0–IN9; version 8: bit 10 WDT_OK (watchdog latch armed) |
| flags | u16 | bit 0 reserved (was SIM, always 0 since version 7), 1 link alive, 2 config locked, 3 pair warning (a redundant group disagrees), 4 countdown, 5 SD OK, 6 limits OK (version 3), 7 a limit is bypassed (version 4), 8 a contactor (K1/K2) reads closed while the PCU holds it open (v0.10.1; an older console ignores it) |
| checks | u16 | go/no-go bits (`check::`); version 9: bit 11 SD card log written; version 10: bit 12 no VESC fault code (v0.9.11: and both VESCs on CAN) |
| pump commands | 2 × f32 | krpm |
| TVC commands | 2 × f32 | degrees, 0 in SAFE (added in protocol version 2) |
| limits source | u8 | 0 built-in, 1 file on the SD card (added in version 3) |
| limits error | u8 | `LimitsError`, 0 = OK; anything else: ARM is refused |
| limits version | u16 | `version` line of the limits file |
| limits error line | u16 | line of the first error in the file, 0 = none |
| limits CRC | u32 | CRC-32 of the whole limits file: which file the PCU uses |
| actuator health | u16 | `act::` bits (version 4): 0 VESC 1 offline, 1 VESC 2 offline, 2 VESC 1 fault, 3 VESC 2 fault, 4/5 TVC servo 1/2 off its command, 6/7 TVC servo 1/2 no feedback, 8 LOX main and 9 fuel main position switches disagree with the command, 10 CAN frame dropped; version 7: 11 output stage A20 lost (DO_EN dropped), 12 input stage A21 lost, 13 an output open load, 14 an output switch fault; version 8: 15 watchdog latched (U9: all outputs off until S2 or power-off) |
| VESC fault codes | 2 × u8 | VESC `mc_fault_code` of VESC 1 and 2, 0 = none (e.g. 5 = FET over temperature), 255 = not known: the VESC does not answer the fault poll |
| group warnings | u32 | bit per redundant group (`grp::`) whose units disagree for `vote.warn_ms` (version 6) |
| FT-14 from level | f32 | L/s, the LOX flow from the LT-06 fall, the cross-check of the calculated FT-14 (version 6) |
| channel count | u8 | must equal the receiver's table (78) or the packet is rejected |
| values | 78 × f32 | engineering units, see `channels.cpp`; FT-14 is calculated by the PCU |
| status | 78 × u8 | OK, broken wire, short, no data, not fitted |
| command token | u32 | version 12: the token the next ARM, PRESSURIZE, FIRE, SET STAGE or SET OUTPUT *on* must carry; not written to the SD log |

Actuator health is a **report**, with exceptions. Bits 0–3 (*VESC offline*,
*VESC fault*) block FIRE and abort from TERMINAL to MAINSTAGE with reason
*pump controller fault* ([SEQUENCE.md](SEQUENCE.md#pump-controller-fault-protocol-v10)). Bit 11 (*output stage
lost*) and bit 15 (*watchdog latch tripped*) mean the PCU can no longer
switch any output (DO_EN low), so it aborts with reason 16 and refuses ARM
([SEQUENCE.md](SEQUENCE.md)). Bit 12 (*input stage lost*) aborts only
through the inputs it zeroes (*safety chain open*). No other bit aborts
(a new abort limit needs team sign-off). The console shows it in the header (amber) and
logs each change. "VESC offline" is not shown while its contactor is open or
closed for less than 2 s: the VESC is unpowered or still booting then.

The 50 Hz stream is decimated. The PCU logs every raw sample to its SD card;
the ground station's CSV is the backup copy.

### Limits pages

The PCU sends the settings it uses (the whole limits file, see
[LIMITS.md](LIMITS.md)) so the console can draw them without a copy of the
file. The set is split in pages that each fit a packet; one page goes out
every 100 ms, so the console has all of them within a second (7 pages today:
1 keys + 2 redlines + 4 channels). Packets are at most 1024 bytes (version 6).

| Field | Type | Notes |
|---|---|---|
| source, error | u8, u8 | as in the telemetry |
| version | u16 | |
| CRC | u32 | the console only puts together pages with the same source, error, version and CRC |
| page, page count | u8, u8 | page count = 1 + ⌈redlines / 16⌉ + ⌈78 / 20⌉ |
| kind | u8 | 0 keys, 1 redlines, 2 channels (version 5) |
| *keys:* key count | u8 | at most 128; the console drops the set if it is not its own key count (other key table) |
| *keys:* keys | count × u32 | every non-redline key of the file in file order, raw float / u32 / i32 bits (`net.pcu_ip`: a.b.c.d as a<<24 \| b<<16 \| c<<8 \| d) |
| *keys:* redline count | u8 | |
| *redlines:* first, count | u8, u8 | up to 16 redlines per page |
| *redlines:* redlines | count × 16 bytes | channel u8 (the group's first unit: the limit uses the voted group value), low f32, high f32, states u16, persist ms u16, START persist ms u16 (0 = the same; version 6), flags u8 (bit 0 placeholder, bit 1 bypassed) |
| *channels:* first, count | u8, u8 | up to 20 channels per page, in channel order |
| *channels:* channels | count × 19 bytes | range min f32, range max f32, nominal low f32, nominal high f32, nominal states u16 (bit per state, 0 = no band), pressure reference u8 (0 absolute, 1 gauge; non-pressure channels send 1 and ignore it; version 6) |

The SD log stores the same pages (record type 9).

### Commands

| Code | Command | Argument | Allowed in |
|---:|---|---|---|
| 1 | ARM | — | SAFE, with a good limits file + E-stop chain + ARM key + heartbeat |
| 2 | PRESSURIZE | — | ARMED, after pre-charge, VALVES switch on |
| 3 | FIRE | — | READY, all go/no-go checks green |
| 4 | ABORT | — | any state |
| 5 | SAFE | — | ARMED, or SAFING once the pumps have stopped |
| 6 | SET STAGE | 1, 3, 5 or 10 s | SAFE |
| 7 | SET OUTPUT | `(output << 1) \| on` | SAFE, valves and beacon/siren only (check-out). Off again on ABORT, on heartbeat loss and 60 s after the last ON: Event 14 ([SEQUENCE.md](SEQUENCE.md#valve-check-out-in-safe-since-v0916)) |
| 8 | HOLD | — | TERMINAL before T-1.5 s |
| 100, 101 | reserved | — | were the v0.8 simulator's SIM SWITCH / SIM FAULT; the PCU answers *unknown command* |

Ack results: 0 accepted, 1 not allowed in this state, 2 blocked by a switch or
check, 3 bad argument, 4 unknown command, 5 no valid limits file (ARM only,
version 3; see [LIMITS.md](LIMITS.md)), 6 no SD card log (ARM only, version 9),
7 not owner: another console ARMED this test (ARMED to PURGE, every command
but ABORT, version 11), 8 stale token: an old command, the PCU has run another
since or restarted (version 12; the console says "press it again").

The ground station sends **ABORT three times** in a row, so one lost packet cannot
stop it. A command with no Ack within 1 s is shown as "No answer from the PCU".

## Timing rules

- Heartbeat every 50 ms. If the PCU hears none for **250 ms** (built-in;
  `link.heartbeat_timeout_ms` in the limits file), it aborts
  (cold states → SAFING, hot states → controlled shutdown).
- The ground station shows **LINK DOWN** after 500 ms without telemetry.
- Telemetry carries `flag::LinkAlive`: the PCU hears our heartbeat. If
  telemetry arrives but the flag is clear (a one-way fiber fault, a firewall
  on the laptop dropping outgoing packets), the console header shows
  **PCU HEARS NO HEARTBEAT** in orange and logs the change: ARM is refused
  and a hot state will abort on the heartbeat timeout.

## Changing the protocol

Change `protocol.h`/`protocol.cpp`, raise `kProtocolVersion`, run the tests,
and flash the PCU and update the laptop together. A version mismatch is rejected,
not misread: the console logs "The PCU speaks protocol vN, this ground station vM"
once and shows no data.

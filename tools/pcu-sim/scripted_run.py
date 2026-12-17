#!/usr/bin/env python3
"""Drive helios1-pcu-sim through one test without the console: a check that the
whole tool chain (simulator, SD log, decoder, analysis) still works, used in CI.

    helios1-pcu-sim --log-dir logs &
    python3 tools/pcu-sim/scripted_run.py                      # nominal, SHUTDOWN at T+3 s
    python3 tools/pcu-sim/scripted_run.py --scenario heartbeat-loss
    python3 tools/pcu-sim/scripted_run.py --scenario lox-depletion   # 10 s burn: LT-06 runs low
    helios1-pcu-sim --log-dir logs --fault overspeed &
    python3 tools/pcu-sim/scripted_run.py --scenario overspeed       # the LOX pump overspeeds

It sends heartbeats at 20 Hz like the console, then SET STAGE, ARM, PRESSURIZE,
waits for READY, sends FIRE and waits for SAFING. In heartbeat-loss it stops the
heartbeats for 1 s in MAINSTAGE, so the PCU must abort. In lox-depletion the
burn is set to 10 s, longer than the LOX lasts: the LT-06 low limit must abort
it. In overspeed the simulator was started with --fault overspeed: the ST-12
high limit must abort it. Last it sends SAFE.
Exit code 0 when the PCU did what the scenario expects. One run takes about a
minute of real time (pressurize and LOX chill-down run in real time).

The numbers below are copies from common/include/helios/ (protocol.h, types.h).
A wrong protocol version makes the PCU drop every packet, so this script fails
loudly if they drift apart.
"""
import argparse
import socket
import struct
import sys
import threading
import time
import zlib

PROTOCOL_VERSION = 12                      # kProtocolVersion
TELEMETRY, ACK, COMMAND, HEARTBEAT = 1, 3, 16, 17  # MsgType
ARM, PRESSURIZE, FIRE, SAFE, SET_STAGE = 1, 2, 3, 5, 6  # Cmd
READY, MAINSTAGE, SAFING = 4, 8, 11       # State
HEARTBEAT_LOST, REDLINE = 2, 3            # AbortReason
# scenario: (burn seconds, abort reason the PCU must give)
SCENARIOS = {"nominal": (3, 0), "heartbeat-loss": (3, HEARTBEAT_LOST),
             "lox-depletion": (10, REDLINE), "overspeed": (3, REDLINE)}


class Ground:
    def __init__(self, pcu, bind):
        self.pcu = pcu
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(bind)
        self.sock.settimeout(0.02)
        self.seq = 0
        self.t0 = time.monotonic()
        self.state = None
        self.abort = 0
        self.heartbeat = True
        self.token = 0
        self.running = True
        self.lock = threading.Lock()
        threading.Thread(target=self._loop, daemon=True).start()

    def _send(self, kind, payload=b""):
        with self.lock:
            self.seq += 1
            ms = int((time.monotonic() - self.t0) * 1000) & 0xFFFFFFFF
            head = b"H1" + struct.pack("<BBIIH", PROTOCOL_VERSION, kind, self.seq, ms, len(payload)) + payload
            self.sock.sendto(head + struct.pack("<I", zlib.crc32(head)), self.pcu)

    def command(self, cmd, arg=0):
        # Replay guard: the PCU's command token from its latest packet.
        self._send(COMMAND, struct.pack("<BII", cmd, arg, self.token))

    def _loop(self):
        due = time.monotonic()
        while self.running:
            if self.heartbeat and time.monotonic() >= due:
                self._send(HEARTBEAT)
                due += 0.05
            try:
                data, _ = self.sock.recvfrom(2048)
            except socket.timeout:
                continue
            if len(data) > 15 and data[:2] == b"H1" and data[3] == TELEMETRY:
                self.state, self.abort = data[14], data[15]
            if len(data) > 22 and data[:2] == b"H1" and data[3] in (TELEMETRY, ACK):
                self.token = struct.unpack_from("<I", data, len(data) - 8)[0]  # last field before the CRC

    def wait(self, state, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if self.state == state:
                return True
            time.sleep(0.01)
        return False


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--scenario", choices=list(SCENARIOS), default="nominal")
    ap.add_argument("--stage", type=int, default=None,
                    help="SET STAGE: seconds from T0 to SHUTDOWN (default 3; lox-depletion 10)")
    ap.add_argument("--pcu", default="127.0.0.1:5005", help="simulator address (default 127.0.0.1:5005)")
    ap.add_argument("--bind", default="127.0.0.1:5006", help="our address (default 127.0.0.1:5006)")
    a = ap.parse_args()
    host, port = a.pcu.rsplit(":", 1)
    bhost, bport = a.bind.rsplit(":", 1)
    g = Ground((host, int(port)), (bhost, int(bport)))

    def step(text, ok):
        print(f"{time.monotonic() - g.t0:7.2f} s  {text}: {'ok' if ok else 'FAILED'}", flush=True)
        if not ok:
            g.running = False
            sys.exit(1)

    time.sleep(1.5)
    step("telemetry from the simulator", g.state is not None)
    stage, want = SCENARIOS[a.scenario]
    g.command(SET_STAGE, a.stage if a.stage is not None else stage)
    time.sleep(0.3)
    g.command(ARM)
    time.sleep(1.5)
    g.command(PRESSURIZE)
    step("READY (pressurized, LOX chilled)", g.wait(READY, 180))
    g.command(FIRE)
    if a.scenario == "heartbeat-loss":
        step("MAINSTAGE", g.wait(MAINSTAGE, 30))
        time.sleep(1.0)
        g.heartbeat = False
        time.sleep(1.0)
        g.heartbeat = True
    step("SAFING", g.wait(SAFING, 60))
    step(f"abort reason {g.abort}, expected {want}", g.abort == want)
    time.sleep(1.0)
    g.command(SAFE)
    time.sleep(1.0)
    g.running = False
    step("SAFE at the end", g.state == 0)


if __name__ == "__main__":
    main()

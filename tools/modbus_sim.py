#!/usr/bin/env python3
"""
Modbus TCP and RTU (RS485) inverter simulator - for testing the ESP32 InverterDisplay without a real inverter.

Pure Python 3.8+ standard library for TCP. RS485 (--serial) also needs pyserial.

  python modbus_sim.py                      # all three inverter types on port 502
  python modbus_sim.py --model deye         # only three-phase Deye registers
  python modbus_sim.py --model deye1p       # only single-phase Deye registers
  python modbus_sim.py --serial COM5        # also answer Modbus RTU on a USB-RS485 adapter
                                            # (--baud 9600 --parity N by default)
  python modbus_sim.py --port 1502          # if 502 is blocked / needs admin (set the same port on the display)
  python modbus_sim.py --preset charging    # fixed scenario instead of the day cycle

Then on the display's web page set the inverter IP to this PC's IP (printed at startup),
choose the model, and save.

The register addresses, scaling and signs mirror what the display firmware (inverters.h)
assumes for each brand. That tests the whole display/network/decoding chain, but it can't
prove those assumptions match a real inverter - verify against real hardware when you can.

Live commands (type in this console while it runs):
  pv <kW>            force solar power              load <kW>     force house load
  batt <kW>          force battery power (+charge, -discharge)
  soc <%>            set battery SoC                hold on|off   freeze SoC
  auto               clear all forced values        preset <name> apply a scenario
  mode ok|timeout|exception|drop    simulate a misbehaving inverter / gateway
  gridmode on|off|manual|wait|fault|updating|selftest
                                     grid/working state (GoodWe 35187, Sigenergy 30009)
  status             print current values           help / quit
"""
import argparse
import asyncio
import math
import random
import socket
import struct
import sys
import threading
import time

# --------------------------------------------------------------------------- helpers
def clamp(v, lo, hi):
    return max(lo, min(hi, v))

def u16(v):
    return int(round(clamp(v, 0, 65535)))

def s16(v):
    return int(round(clamp(v, -32768, 32767))) & 0xFFFF

def put32(regs, addr, v, signed=True):
    v = int(round(v))
    if not signed:
        v = max(0, v)
    v &= 0xFFFFFFFF
    regs[addr] = (v >> 16) & 0xFFFF      # high word first
    regs[addr + 1] = v & 0xFFFF

def put64(regs, addr, v):
    v = max(0, int(round(v))) & 0xFFFFFFFFFFFFFFFF
    for i in range(4):                       # high word first
        regs[addr + i] = (v >> (48 - 16 * i)) & 0xFFFF


def put32_low_first(regs, addr, v):
    v = max(0, int(round(v))) & 0xFFFFFFFF
    regs[addr] = v & 0xFFFF              # low word first
    regs[addr + 1] = (v >> 16) & 0xFFFF

def put_float(regs, addr, v):
    hi, lo = struct.unpack(">HH", struct.pack(">f", v))
    regs[addr], regs[addr + 1] = hi, lo


# --------------------------------------------------------------------------- simulation
PRESETS = {
    "sunny-export": dict(pv=6.0, load=0.8, soc=100.0, hold=True),   # full battery, exporting
    "charging":     dict(pv=5.0, load=1.5, soc=40.0,  hold=True),   # surplus charges battery
    "discharging":  dict(pv=0.0, load=2.0, soc=70.0,  hold=True),   # evening, battery supplies house
    "importing":    dict(pv=0.0, load=3.0, soc=10.0,  hold=True),   # battery at reserve, grid import
    "idle":         dict(pv=0.5, load=0.5, soc=60.0,  hold=True),   # everything balanced
    "night":        dict(pv=0.0, load=0.6, soc=80.0,  hold=True),
}


# values for GoodWe work mode (35187) and Sigenergy on/off grid (30009; it only has the first three)
GOODWE_WORK_MODE = {"wait": 0, "on": 1, "off": 2, "manual": 2, "fault": 3, "updating": 4, "selftest": 5}
SIGEN_GRID_MODE = {"on": 0, "off": 1, "manual": 2}
GRID_MODES = list(GOODWE_WORK_MODE)
OFF_GRID_MODES = ("off", "manual")


class SimState:
    """Energy flow convention: grid + = import, battery + = charging."""

    def __init__(self, cap_kwh, reserve, pv_peak, max_batt_kw, speed, start_hour):
        self.lock = threading.Lock()
        self.cap, self.reserve, self.pv_peak = cap_kwh, reserve, pv_peak
        self.max_batt, self.speed = max_batt_kw, speed
        self.hour = start_hour
        self.soc = 55.0
        self.hold = False
        self.pv_o = self.load_o = self.batt_o = None      # forced values
        self.cloud = 1.0
        self.spike_until = 0.0
        self.pv = self.load = self.batt = self.grid = 0.0
        self.mode = "ok"
        self.grid_mode = "on"
        self.requests = 0
        # all-time energy counters (kWh); they start here each time the simulator starts
        self.energy = dict(pv=1200.0, load=1100.0, charged=450.0, discharged=420.0,
                           imported=300.0, exported=350.0,
                           ac_out=900.0, ac_in=200.0)    # through the inverter's AC port
        self._last = time.time()
        self.update()

    def preset(self, d):
        with self.lock:
            self.pv_o, self.load_o, self.batt_o = d["pv"], d["load"], None
            self.soc, self.hold = d["soc"], d.get("hold", False)
        self.update()

    def auto(self):
        with self.lock:
            self.pv_o = self.load_o = self.batt_o = None
            self.hold = False

    def update(self):
        now = time.time()
        with self.lock:
            dt = now - self._last
            self._last = now
            self.hour = (self.hour + dt * self.speed / 3600.0) % 24

            # solar: smooth daylight curve with drifting cloud cover
            self.cloud += (random.uniform(0.55, 1.0) - self.cloud) * 0.04
            h = self.hour
            sun = math.sin(math.pi * (h - 6.0) / 12.0) ** 1.4 if 6.0 < h < 18.0 else 0.0
            pv = self.pv_o if self.pv_o is not None else self.pv_peak * sun * self.cloud

            # house load: base + morning/evening bumps + occasional appliance spikes
            if now > self.spike_until and random.random() < 0.01:
                self.spike_until = now + random.uniform(4, 15)
            load = (0.35 + 1.1 * math.exp(-((h - 7.5) / 1.0) ** 2)
                    + 1.9 * math.exp(-((h - 18.8) / 1.6) ** 2)
                    + (2.2 if now < self.spike_until else 0.0)
                    + random.uniform(-0.03, 0.03))
            if self.load_o is not None:
                load = self.load_o

            # battery: soak up surplus, cover deficit, respect SoC limits
            if self.grid_mode in OFF_GRID_MODES:
                batt = pv - load                                 # off grid: the battery balances everything
            elif self.batt_o is not None:
                batt = self.batt_o
            else:
                surplus = pv - load
                if surplus >= 0:
                    batt = min(surplus, self.max_batt) if self.soc < 99.95 else 0.0
                else:
                    batt = -min(-surplus, self.max_batt) if self.soc > self.reserve else 0.0

            if not self.hold:
                self.soc = clamp(self.soc + batt * (dt * self.speed / 3600.0) / self.cap * 100.0, 0.0, 100.0)

            self.pv, self.load, self.batt = max(0.0, pv), max(0.0, load), batt
            self.grid = self.load + self.batt - self.pv          # + import, - export

            hours = dt * self.speed / 3600.0                     # simulated hours, like the SoC
            for key, kw in (("pv", self.pv), ("load", self.load), ("charged", self.batt),
                            ("discharged", -self.batt), ("imported", self.grid), ("exported", -self.grid),
                            ("ac_out", self.pv - self.batt), ("ac_in", self.batt - self.pv)):
                self.energy[key] += max(0.0, kw) * hours

    def line(self):
        return ("sim %02d:%02d | PV %5.2f | Load %5.2f | Grid %+6.2f | Batt %+6.2f | SoC %5.1f%% | reqs %d | mode %s | grid %s%s"
                % (int(self.hour), int(self.hour % 1 * 60), self.pv, self.load, self.grid,
                   self.batt, self.soc, self.requests, self.mode, self.grid_mode,
                   " | SoC held" if self.hold else ""))

# --------------------------------------------------------------------------- inverter register maps
# Each returns {address: 16-bit value}. Conventions mirror inverters.h.

def regs_sigenergy(st):
    """Unit 247, input registers (fn 04). Grid + = import, ESS + = charging."""
    r = {}
    r[30004] = 1                                         # grid sensor status: connected
    put32(r, 30005, st.grid * 1000)                      # grid sensor active power
    r[30007] = r[30008] = 0
    r[30009] = SIGEN_GRID_MODE.get(st.grid_mode, 0)      # on/off grid
    r[30014] = u16(st.soc * 10)                          # plant SoC (x10)
    put32(r, 30031, (st.pv - st.batt) * 1000)            # plant active power
    put32(r, 30035, st.pv * 1000)                        # PV power
    put32(r, 30037, st.batt * 1000)                      # ESS power
    # all-time energy counters, kWh x 100 (Sigenergy protocol V2.7)
    put64(r, 30088, st.energy["pv"] * 100)               # PV total generation
    put32(r, 30092, 0, signed=False)                     # today's load use (not used by the display)
    put64(r, 30094, st.energy["load"] * 100)             # total load use
    put64(r, 30200, st.energy["charged"] * 100)          # battery total charged
    put64(r, 30204, st.energy["discharged"] * 100)       # battery total discharged
    put64(r, 30216, st.energy["imported"] * 100)         # total imported
    put64(r, 30220, st.energy["exported"] * 100)         # total exported
    return r

def regs_deye(st):
    """Unit 1, holding registers (fn 03). Battery + = discharging, grid + = import."""
    r = {586: 1250, 587: 520}                            # batt temp (25C), voltage 52.0V
    r[588] = u16(st.soc)
    r[589] = 0
    r[590] = s16(-st.batt * 1000)                        # battery power (W, + = discharge)
    r[625] = s16(st.grid * 1000)                         # total grid power (W)
    r[653] = u16(st.load * 1000)                         # total load (W)
    shares = (0.6, 0.4, 0.0, 0.0)
    for i, s in enumerate(shares):
        r[672 + i] = u16(st.pv * 1000 * s)               # PV1..PV4 power (W)
    # all-time energy counters, U32 low word first, kWh x 10 (three-phase hybrid, community maps)
    for addr, key in ((516, "charged"), (518, "discharged"), (522, "imported"),
                      (524, "exported"), (527, "load"), (534, "pv")):
        put32_low_first(r, addr, st.energy[key] * 10)
    return r

def regs_deye_single(st):
    """Single-phase Deye: unit 1, holding registers (fn 03). Same direction assumptions as three-phase."""
    r = {}
    r[184] = u16(st.soc)
    r[186] = u16(st.pv * 1000 * 0.6)                     # PV1 power (W)
    r[187] = u16(st.pv * 1000 * 0.4)                     # PV2 power (W)
    r[169] = s16(st.grid * 1000)                         # grid power (W, + = import)
    # CT clamp: pretend 0.25 kW of load sits between the clamp and the inverter, so the two differ
    r[172] = s16((st.grid + 0.25) * 1000)
    r[178] = s16(st.load * 1000)                         # load power (W)
    r[190] = s16(-st.batt * 1000)                        # battery power (W, + = discharge)
    # all-time energy counters, U32 low word first, kWh x 10 (community maps)
    for addr, key in ((72, "charged"), (74, "discharged"), (81, "exported"), (85, "load"), (96, "pv")):
        put32_low_first(r, addr, st.energy[key] * 10)
    imported = int(round(st.energy["imported"] * 10))
    r[78], r[80] = imported & 0xFFFF, (imported >> 16) & 0xFFFF     # not neighbours
    r[79] = 5000                                         # grid frequency 50.00 Hz sits between them
    return r

def regs_goodwe(st):
    """Unit 247, holding registers (fn 03). Battery + = discharging, meter + = export."""
    r = {}
    for a in range(35103, 35119):
        r[a] = 0
    for i, share in enumerate((0.6, 0.4, 0.0, 0.0)):     # PV1..PV4: [V, I, P(U32)]
        base = 35103 + 4 * i
        p = st.pv * 1000 * share
        if p > 0:
            r[base] = 3500                               # 350.0 V
            r[base + 1] = u16(p / 350.0 * 10)            # 0.1 A
        put32(r, base + 2, p, signed=False)
    r[35180] = 500                                       # battery voltage 50.0 V
    r[35181] = s16(-st.batt * 1000 / 50.0 * 10)          # battery current
    put32(r, 35182, -st.batt * 1000)                     # battery power (W, + = discharge)
    put32(r, 36025, -st.grid * 1000)                     # meter active power (W, + = export)
    r[35172] = s16(st.load * 1000)                       # total load (W), one register
    r[37007] = u16(st.soc)                               # battery SoC (%)
    r[35187] = GOODWE_WORK_MODE[st.grid_mode]            # work mode
    # all-time energy counters, U32 high word first, kWh x 10 (marcelblijleven/goodwe)
    for addr, key in ((35191, "pv"), (35195, "ac_out"), (35200, "ac_in"), (35203, "load"),
                      (35206, "charged"), (35209, "discharged")):
        put32(r, addr, st.energy[key] * 10, signed=False)
    put_float(r, 36015, st.energy["exported"] * 1000)    # meter total export (float, Wh)
    put_float(r, 36017, st.energy["imported"] * 1000)    # meter total import (float, Wh)
    return r

# name -> (default unit, function code, permissive address window, register builder)
MODELS = {
    "sigenergy": (247, 4, (30000, 30230), regs_sigenergy),
    "deye":      (1,   3, (500, 700),     regs_deye),
    "deye1p":    (1,   3, (60, 200),      regs_deye_single),
    "goodwe":    (247, 3, (35000, 37100), regs_goodwe),
}

def read_registers(models, fn, addr, count, st, strict):
    """Returns a list of values, or None -> 'illegal data address' exception."""
    for name in models:
        unit, mfn, (lo, hi), builder = MODELS[name]
        if mfn != fn or not (lo <= addr <= hi):
            continue
        with st.lock:
            regs = builder(st)
        out = []
        for a in range(addr, addr + count):
            if strict:
                if a not in regs:
                    return None
            elif not (lo <= a <= hi):
                return None
            out.append(regs.get(a, 0) & 0xFFFF)
        return out
    return None

# --------------------------------------------------------------------------- Modbus TCP server
def frame(tid, unit, pdu):
    return struct.pack(">HHHB", tid, 0, len(pdu) + 1, unit) + pdu

async def handle(reader, writer, args, st):
    peer = writer.get_extra_info("peername")
    print("[+] client connected: %s:%s" % peer[:2])
    models = list(MODELS) if args.model == "all" else [args.model]
    try:
        while True:
            hdr = await reader.readexactly(7)
            tid, pid, length, unit = struct.unpack(">HHHB", hdr)
            pdu = await reader.readexactly(length - 1)
            fn = pdu[0]
            st.requests += 1

            if st.mode == "drop":
                print("[!] mode=drop: closing connection")
                writer.close()
                return
            if st.mode == "timeout":
                continue                                          # never answer
            if st.mode == "exception":
                writer.write(frame(tid, unit, bytes([fn | 0x80, 0x04])))
                await writer.drain()
                continue

            if args.unit is not None and unit != args.unit:
                writer.write(frame(tid, unit, bytes([fn | 0x80, 0x0B])))   # gateway target failed to respond
                await writer.drain()
                if not args.quiet:
                    print("    unit %d fn%d -> exception 0x0B (expected unit %d)" % (unit, fn, args.unit))
                continue

            if fn not in (3, 4) or len(pdu) != 5:
                writer.write(frame(tid, unit, bytes([fn | 0x80, 0x01])))   # illegal function
                await writer.drain()
                continue

            addr, count = struct.unpack(">HH", pdu[1:5])
            vals = read_registers(models, fn, addr, count, st, args.strict) if 1 <= count <= 125 else None
            if vals is None:
                writer.write(frame(tid, unit, bytes([fn | 0x80, 0x02])))   # illegal data address
                if not args.quiet:
                    print("    unit %d fn%d %d x%d -> exception 0x02 (illegal address)" % (unit, fn, addr, count))
            else:
                writer.write(frame(tid, unit, bytes([fn, count * 2]) + b"".join(struct.pack(">H", v) for v in vals)))
                if not args.quiet:
                    print("    unit %d fn%d %d x%d -> %s" % (unit, fn, addr, count,
                          " ".join("%04X" % v for v in vals[:8]) + (" ..." if count > 8 else "")))
            await writer.drain()
    except (asyncio.IncompleteReadError, ConnectionResetError, BrokenPipeError):
        pass
    finally:
        print("[-] client disconnected: %s:%s" % peer[:2])
        try:
            writer.close()
        except Exception:
            pass

# --------------------------------------------------------------------------- Modbus RTU (RS485)
def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc

def rtu_frame(body):
    return body + struct.pack("<H", crc16(body))      # CRC low byte first

def rtu_reply(request, args, st):
    """request: 8 bytes with a good CRC. Returns the reply, or None to stay silent."""
    unit, fn, addr, count = struct.unpack(">BBHH", request[:6])
    st.requests += 1
    if st.mode in ("timeout", "drop"):
        return None
    if args.unit is not None and unit != args.unit:
        return None                                    # on RS485 other addresses stay silent
    if st.mode == "exception":
        return rtu_frame(bytes([unit, fn | 0x80, 0x04]))
    models = list(MODELS) if args.model == "all" else [args.model]
    vals = read_registers(models, fn, addr, count, st, args.strict) if 1 <= count <= 125 else None
    if vals is None:
        if not args.quiet:
            print("    rtu unit %d fn%d %d x%d -> exception 0x02 (illegal address)" % (unit, fn, addr, count))
        return rtu_frame(bytes([unit, fn | 0x80, 0x02]))
    if not args.quiet:
        print("    rtu unit %d fn%d %d x%d -> %s" % (unit, fn, addr, count,
              " ".join("%04X" % v for v in vals[:8]) + (" ..." if count > 8 else "")))
    return rtu_frame(bytes([unit, fn, count * 2]) + b"".join(struct.pack(">H", v) for v in vals))

def serve_serial(port, args, st):
    """Runs in its own thread. Handles read requests (function 3 and 4), which are 8 bytes long."""
    pending = b""
    while True:
        try:
            chunk = port.read(max(1, port.in_waiting))
        except Exception as e:                         # adapter unplugged, port closed...
            print("[!] serial port stopped: %s" % e)
            return
        if not chunk:
            pending = b""                              # a quiet line ends any partial frame
            continue
        pending += chunk
        while len(pending) >= 8:
            frame_in = pending[:8]
            if frame_in[1] in (3, 4) and crc16(frame_in[:6]) == struct.unpack("<H", frame_in[6:])[0]:
                reply = rtu_reply(frame_in, args, st)
                if reply:
                    time.sleep(0.005)                  # a short gap, as a real inverter leaves
                    port.write(reply)
                    port.flush()
                pending = pending[8:]
            else:
                pending = pending[1:]                  # not a request: slide along and resync

def start_serial(args, st):
    try:
        import serial
    except ImportError:
        print("--serial needs pyserial:  python -m pip install pyserial")
        sys.exit(1)
    try:
        port = serial.Serial(args.serial, args.baud, bytesize=8, parity=args.parity, stopbits=1, timeout=0.05)
    except (serial.SerialException, ValueError) as e:
        print("Could not open %s: %s" % (args.serial, e))
        sys.exit(1)
    print("Modbus RTU also answering on %s at %d baud, 8%s1" % (args.serial, args.baud, args.parity))
    threading.Thread(target=serve_serial, args=(port, args, st), daemon=True).start()

async def ticker(st, quiet_status):
    n = 0
    while True:
        await asyncio.sleep(0.5)
        st.update()
        n += 1
        if n % 10 == 0 and not quiet_status:
            print(st.line())

# --------------------------------------------------------------------------- console commands
def console(st):
    print("Type 'help' for commands.")
    while True:
        try:
            line = input().strip().lower().split()
        except EOFError:
            return
        if not line:
            continue
        cmd, rest = line[0], line[1:]
        try:
            if cmd in ("pv", "load", "batt") and rest:
                with st.lock:
                    setattr(st, cmd + "_o", float(rest[0]))
            elif cmd == "soc" and rest:
                with st.lock:
                    st.soc = clamp(float(rest[0]), 0, 100)
            elif cmd == "hold" and rest:
                with st.lock:
                    st.hold = rest[0] == "on"
            elif cmd == "auto":
                st.auto()
            elif cmd == "preset" and rest and rest[0] in PRESETS:
                st.preset(PRESETS[rest[0]])
            elif cmd == "mode" and rest and rest[0] in ("ok", "timeout", "exception", "drop"):
                st.mode = rest[0]
            elif cmd == "gridmode" and rest and rest[0] in GRID_MODES:
                with st.lock:
                    st.grid_mode = rest[0]
            elif cmd == "status":
                pass
            elif cmd in ("quit", "exit"):
                import os
                os._exit(0)
            else:
                print("commands: pv <kW> | load <kW> | batt <kW> | soc <%%> | hold on|off | auto | status\n"
                      "          preset <%s>\n          mode ok|timeout|exception|drop\n"
                      "          gridmode %s | quit" % ("|".join(PRESETS), "|".join(GRID_MODES)))
                continue
            st.update()
            print(st.line())
        except ValueError:
            print("bad number")

# --------------------------------------------------------------------------- main
def local_ips():
    ips = set()
    try:
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("10.255.255.255", 1))
        ips.add(s.getsockname()[0])
        s.close()
    except Exception:
        pass
    return sorted(ips) or ["<this PC's IP>"]

async def main_async(args):
    st = SimState(args.capacity, args.reserve, args.pv_peak, args.max_batt, args.speed, args.start_hour)
    if args.preset:
        st.preset(PRESETS[args.preset])
    server = await asyncio.start_server(lambda r, w: handle(r, w, args, st), args.host, args.port)
    print("Modbus TCP simulator listening on port %d  (models: %s)" % (args.port, args.model))
    print("Set the display's inverter IP to: %s   port: %d" % (", ".join(local_ips()), args.port))
    print("Unit IDs: sigenergy 247, deye and deye1p 1, goodwe 247 %s" %
          ("(only unit %d answers)" % args.unit if args.unit is not None else "(any unit answers; use --unit to enforce)"))
    if args.serial:
        start_serial(args, st)
    print(st.line())
    threading.Thread(target=console, args=(st,), daemon=True).start()
    async with server:
        await asyncio.gather(server.serve_forever(), ticker(st, args.quiet))

def main():
    p = argparse.ArgumentParser(description="Modbus TCP inverter simulator (Sigenergy / Deye / GoodWe)")
    p.add_argument("--model", choices=["all"] + list(MODELS), default="all")
    p.add_argument("--host", default="0.0.0.0")
    p.add_argument("--port", type=int, default=502)
    p.add_argument("--serial", help="also answer Modbus RTU on this serial port, e.g. COM5")
    p.add_argument("--baud", type=int, default=9600, help="RS485 speed (with --serial)")
    p.add_argument("--parity", choices=["N", "E", "O"], default="N", help="RS485 parity (with --serial)")
    p.add_argument("--unit", type=int, help="only answer this unit ID (others get exception 0x0B)")
    p.add_argument("--strict", action="store_true", help="only serve the registers the display reads; others raise 'illegal address'")
    p.add_argument("--preset", choices=list(PRESETS), help="fixed scenario instead of the simulated day")
    p.add_argument("--speed", type=float, default=60.0, help="sim-time multiplier (60 = 1 real minute is 1 sim hour)")
    p.add_argument("--start-hour", type=float, default=9.0)
    p.add_argument("--capacity", type=float, default=10.0, help="battery capacity kWh")
    p.add_argument("--reserve", type=float, default=10.0, help="minimum SoC %%")
    p.add_argument("--pv-peak", type=float, default=6.0, help="peak solar kW")
    p.add_argument("--max-batt", type=float, default=5.0, help="max battery charge/discharge kW")
    p.add_argument("-q", "--quiet", action="store_true", help="don't log individual requests/status lines")
    args = p.parse_args()
    try:
        asyncio.run(main_async(args))
    except KeyboardInterrupt:
        print("\nbye")
    except OSError as e:
        print("Could not start server: %s\nTry a different port, e.g.  --port 1502  (and set it on the display)" % e)
        sys.exit(1)

if __name__ == "__main__":
    main()

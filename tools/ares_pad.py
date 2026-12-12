#!/usr/bin/env python3
"""Drive an exported cart in ares through its GDB stub, with no keyboard or mouse (docs/COOP_SEASON.md "What was tested").
Controller input is written into the game's pad buffer (0x800311E0, 6 bytes a port: buttons u16, x, y, errno) at a
breakpoint right after osContGetReadData fills it (0x800006E0), for a number of polls.

Start ares in the background with its debug server on, from a copy of its settings (never your own):
    cp ~/Library/Application\ Support/ares/settings.bml /tmp/x/settings.bml
    # in the copy: DebugServer Enabled: true, UseIPv4: true; Audio Mute: true; Input Defocus: Block
    open -g -n -a /Applications/ares.app --args --settings-file /tmp/x/settings.bml --system "Nintendo 64" cart.z64
ares connects a controller on every port, so a cart sees four at power-on.

  tools/ares_pad.py peek                                 humans, four players, slot table, mode, Controller Select state
  tools/ares_pad.py press PORT BUTTONS_HEX [POLLS] ...   one after another (PORT 0 = controller 1), a gap of 8 polls
  tools/ares_pad.py w ADDR WORD_HEX | m ADDR LEN         write a word / read bytes
Buttons: A 8000 B 4000 Z 2000 START 1000 DU 0800 DD 0400 DL 0200 DR 0100.
A cart Season game, from power-on: press 0 1000, press 0 0400 6 0 0400 6 0 8000 6 (Season), 0 8000 (New), 0 8000 (the
first team), 0 8000 (Play Week), 0 8000 (Play). With Export → Co-op Season on, Controller Select comes up next.
"""
import socket, sys, time

POLL_DONE = 0x800006E0
PADS = 0x800311E0

def cksum(s): return sum(s.encode()) & 0xFF

class R:
    def __init__(s, port=9123):
        s.k = socket.create_connection(("127.0.0.1", port), timeout=60); s.buf = b""
        s.k.sendall(b"+")
    def raw(s, p): s.k.sendall(f"${p}#{cksum(p):02x}".encode())
    def send(s, p): s.raw(p); return s.recv()
    def recv(s):
        while True:
            while b"#" not in s.buf or len(s.buf) < s.buf.index(b"#") + 3:
                d = s.k.recv(65536)
                if not d: raise EOFError
                s.buf += d
            i = s.buf.find(b"$"); j = s.buf.index(b"#")
            if i < 0 or i > j: s.buf = s.buf[j + 3:]; continue
            p = s.buf[i + 1:j].decode(); s.buf = s.buf[j + 3:]
            s.k.sendall(b"+")
            return p
    def mem(s, a, n): return bytes.fromhex(s.send(f"m{a:x},{n:x}"))
    def w(s, a): return int.from_bytes(s.mem(a, 4), "big")
    def put(s, a, data): return s.send(f"M{a:x},{len(data):x}:{data.hex()}")
    def pc(s):
        g = s.send("g")
        return int(g[37 * 16:38 * 16], 16) & 0xFFFFFFFF if len(g) >= 38 * 16 else 0

def drain(r):
    r.k.settimeout(0.5)
    try:
        while True: r.recv()
    except (socket.timeout, TimeoutError): pass
    r.k.settimeout(60); r.buf = b""

def halt(r):
    r.k.sendall(b"\x03"); drain(r)

def go(r, bp):
    """continue to the next hit of breakpoint bp (ares re-hits a breakpoint at the same pc unless stepped past)"""
    r.send(f"z0,{bp:x},4"); r.raw("s"); r.recv(); r.send(f"Z0,{bp:x},4"); r.raw("c"); r.recv()

def press(r, port, buttons, polls):
    r.send(f"Z0,{POLL_DONE:x},4")
    r.raw("c"); r.recv()
    n = 0
    while n < polls:
        if r.pc() == POLL_DONE:
            r.put(PADS + 6 * port, buttons.to_bytes(2, "big")); n += 1
        go(r, POLL_DONE)
    for _ in range(8):  # let go for a few polls
        if r.pc() == POLL_DONE: r.put(PADS + 6 * port, b"\0\0")
        go(r, POLL_DONE)
    r.send(f"z0,{POLL_DONE:x},4")

def peek(r):
    print("humans", f"{r.w(0x802EA418):08X}", "copy", f"{r.w(0x802E94E8):08X}", "four", f"{r.w(0x80283BE8):08X}",
          "table", r.mem(0x8002AD94, 16).hex(), "mode", r.w(0x8028B998), "state", r.w(0x802EA420))
    print("pads", r.mem(PADS, 24).hex(), "count", r.mem(0x800311F8, 1).hex(), "flags", r.mem(0x8005DEFC, 4).hex())
    print("cs", r.mem(0x8029429C, 0x24).hex(), "result", r.mem(0x8001B474, 20).hex())
    print("shutters", f"{r.w(0x8028BF50):08X}", "plates", r.mem(0x8028BF68, 16).hex(), "play phase", r.w(0x802EA4A8), "kind", r.w(0x802EA508))

r = R()
halt(r)
cmd = sys.argv[1]
try:
    if cmd == "peek": peek(r)
    elif cmd == "press":
        a = sys.argv[2:]
        while a:
            port, b = int(a[0]), int(a[1], 16)
            polls = int(a[2]) if len(a) > 2 else 6
            press(r, port, b, polls); a = a[3:]
    elif cmd == "w": print(r.put(int(sys.argv[2], 16), int(sys.argv[3], 16).to_bytes(4, "big")))
    elif cmd == "m": print(r.mem(int(sys.argv[2], 16), int(sys.argv[3], 16)).hex())
finally:
    r.raw("c")
    time.sleep(0.2)

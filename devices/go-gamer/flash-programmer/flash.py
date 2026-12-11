#!/usr/bin/env python3
"""Mac side of the Go Gamer flash programmer (see README.md).

  python3 flash.py id                      wiring check: expect "EC"
  python3 flash.py probe                   which extra pins are address lines
  python3 flash.py dump backup-1.bin       read the whole chip (16 MB)
  python3 flash.py compare a.bin b.bin     two dumps must match
  python3 flash.py write new.bin           write a full image (only what changed)
  python3 flash.py verify new.bin          chip == file?

Images are the whole chip, word 0 first, each 16-bit word little-endian.
Options: --port /dev/cu.usbserial-XXXX (auto-picked if there is one),
--words N (default 0x800000 = 16 MB), --hold MASK (see README, step 6).
Needs: pip3 install pyserial
"""
import argparse, glob, struct, sys, time, zlib

try:
    import serial
except ImportError:
    sys.exit("pyserial is missing: run  pip3 install pyserial")

CHUNK = 0x1000          # words per read/write packet (8 KB)
SECTOR_MAX = 0x10000    # biggest erase block, in words (128 KB)


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbserial*") + glob.glob("/dev/cu.SLAB*")
                   + glob.glob("/dev/ttyUSB*"))
    if len(ports) != 1:
        sys.exit("pick a port with --port (found: %s)" % (", ".join(ports) or "none"))
    return ports[0]


class Prog:
    def __init__(self, port, hold):
        self.s = serial.Serial(port, 921600, timeout=30)
        # Opening the port may reset the ESP32 (its auto-reset circuit):
        # wait for its hello. If it didn't reset, it answers Z instead.
        try:
            self.s.dtr = False
            self.s.rts = False
        except OSError:
            pass
        self.s.timeout = 3
        if not self.s.readline().startswith(b"READY"):
            self.s.reset_input_buffer()
            self.s.write(b"Z\n")
            if self.s.readline().strip() != b"OK":
                sys.exit("no answer from the ESP32: is the programmer sketch on it?")
        self.s.timeout = 30
        if hold:
            self.cmd("H %x" % hold)

    def cmd(self, text):
        self.s.write((text + "\n").encode())
        l = self.s.readline().decode(errors="replace").strip()
        if not l:
            sys.exit("no answer to %r" % text)
        if l.startswith("ERR"):
            raise IOError("%s -> %s" % (text, l))
        return l

    def read(self, addr, n):
        for attempt in range(5):
            self.s.write(b"R %x %x\n" % (addr, n))
            data = self.s.read(2 * n + 4)
            if len(data) == 2 * n + 4:
                body, crc = data[:-4], struct.unpack("<I", data[-4:])[0]
                if zlib.crc32(body) == crc:
                    return body
            self.s.reset_input_buffer()
        sys.exit("read at %06X keeps failing" % addr)

    def crc(self, addr, n):
        return int(self.cmd("C %x %x" % (addr, n)).split()[1], 16)

    def blank(self, addr, n):
        return self.cmd("B %x %x" % (addr, n)).split()[1] == "1"

    def write(self, addr, body):
        n = len(body) // 2
        if self.cmd("W %x %x" % (addr, n)) != "SEND":
            raise IOError("programmer did not ask for data")
        self.s.write(body + struct.pack("<I", zlib.crc32(body)))
        l = self.s.readline().decode().strip()
        if l != "OK":
            raise IOError("write at %06X: %s" % (addr, l))


def bar(done, total, t0, what):
    pct = 100 * done / total
    rate = done * 2 / max(time.time() - t0, 0.01) / 1024
    print("\r%s %5.1f%%  %6.0f KB/s" % (what, pct, rate), end="", flush=True)


def do_dump(p, out, words):
    t0 = time.time()
    with open(out, "wb") as f:
        for a in range(0, words, CHUNK):
            f.write(p.read(a, min(CHUNK, words - a)))
            bar(a + CHUNK, words, t0, "reading")
    print("\nsaved %s, crc32 %08X" % (out, zlib.crc32(open(out, "rb").read())))


def load(path, words):
    img = open(path, "rb").read()
    if len(img) != 2 * words:
        sys.exit("%s is %d bytes; a full image is %d" % (path, len(img), 2 * words))
    return img


def do_write(p, path, words):
    img = load(path, words)
    chunk_of = lambda a: img[2 * a: 2 * (a + CHUNK)]
    blank = lambda b: b.count(b"\xff") == len(b)

    print("finding what changed...")
    todo = set()
    for a in range(0, words, CHUNK):
        if p.crc(a, CHUNK) != zlib.crc32(chunk_of(a)):
            todo.add(a)
    print("%d of %d chunks differ" % (len(todo), words // CHUNK))
    if not todo:
        return

    # Erase where needed. The chip's sector sizes aren't assumed: after each
    # erase, look around for chunks that went blank but shouldn't be, and
    # add them to the list so they get written back from the image.
    for a in sorted(todo):
        if p.blank(a, CHUNK):
            continue                    # already blank: nothing to erase
        print("erase at %06X: %s ms" % (a, p.cmd("E %x" % a).split()[1]))
        lo, hi = max(0, a - SECTOR_MAX), min(words, a + SECTOR_MAX)
        for b in range(lo, hi, CHUNK):
            if b not in todo and not blank(chunk_of(b)) and p.blank(b, CHUNK):
                todo.add(b)             # erased with the sector: write it back

    t0 = time.time()
    order = sorted(todo)
    for i, a in enumerate(order):
        if not blank(chunk_of(a)):
            p.write(a, chunk_of(a))
        bar(i + 1, len(order), t0, "writing")
    print()
    do_verify(p, path, words, quick=order)


def do_verify(p, path, words, quick=None):
    img = load(path, words)
    bad = []
    for a in quick if quick is not None else range(0, words, CHUNK):
        if p.crc(a, CHUNK) != zlib.crc32(img[2 * a: 2 * (a + CHUNK)]):
            bad.append(a)
    if bad:
        sys.exit("VERIFY FAILED at word %s" % ", ".join("%06X" % a for a in bad[:10]))
    print("verify OK")


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("op", choices=["id", "probe", "dump", "compare", "write", "verify"])
    ap.add_argument("files", nargs="*")
    ap.add_argument("--port")
    ap.add_argument("--words", type=lambda s: int(s, 0), default=0x800000)
    ap.add_argument("--hold", type=lambda s: int(s, 0), default=0)
    a = ap.parse_args()

    if a.op == "compare":
        x, y = (open(f, "rb").read() for f in a.files[:2])
        if x == y:
            print("identical, crc32 %08X" % zlib.crc32(x))
        else:
            first = next(i for i in range(min(len(x), len(y))) if x[i] != y[i]) \
                if len(x) == len(y) else 0
            sys.exit("DIFFERENT (sizes %d / %d, first difference at byte %X)"
                     % (len(x), len(y), first))
        return

    p = Prog(a.port or find_port(), a.hold)
    if a.op == "id":
        l = p.cmd("I")
        print(l)
        print("wiring OK: Samsung flash answered" if l.split()[1].endswith("EC")
              else "NOT OK: expected EC. Check wiring and power, write nothing yet.")
    elif a.op == "probe":
        p.s.write(b"P\n")
        while True:
            l = p.s.readline().decode().strip()
            print(l)
            if l == "OK" or l.startswith("ERR") or not l:
                break
    elif a.op == "dump":
        do_dump(p, a.files[0], a.words)
    elif a.op == "write":
        do_write(p, a.files[0], a.words)
    elif a.op == "verify":
        do_verify(p, a.files[0], a.words)


if __name__ == "__main__":
    main()

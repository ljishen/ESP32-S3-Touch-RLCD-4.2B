"""Transport-neutral device API for scenario scripts.

A transport (tools/simctl.py for the simulator, tools/board.py for the board)
provides command(line, until=None) -> list of reply lines; Device adds the calls
scenarios use, so one script runs against either.
"""
import base64
import json
import struct
import time
import zlib

WIDTH, HEIGHT = 400, 300
STRIDE = WIDTH // 8


def write_png(path, pixels, width=WIDTH, height=HEIGHT):
    """Writes a row-major 1-bit frame (MSB left, 1 = black) as a 1-bit greyscale PNG."""
    stride = (width + 7) // 8
    rows = bytearray()
    for y in range(height):
        rows.append(0)  # filter: none
        rows.extend(b ^ 0xFF for b in pixels[y * stride:(y + 1) * stride])  # PNG: 1 = white

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", width, height, 1, 0, 0, 0, 0)
    with open(path, "wb") as out:
        out.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                  chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


class CommandError(RuntimeError):
    pass


class Device:
    """Calls shared by every transport. Subclasses implement command()."""

    # Real time to let the UI come to rest after a gesture; the simulator settles
    # by itself in virtual time and sets this to 0.
    settle_seconds = 0.5

    def command(self, line, until=None):
        raise NotImplementedError

    def request(self, line):
        """Sends a one-line command and returns its status line; raises on ERR."""
        status = ("OK", "ERR", "PONG", "STATE", "PERF")
        reply = self.command(line, until=lambda text: text.split(" ", 1)[0] in status)
        if not reply or reply[-1].startswith("ERR"):
            raise CommandError(f"{line!r}: {reply[-1] if reply else 'no reply'}")
        return reply[-1]

    def _gesture(self, line):
        """Gestures answer "OK <ms>": how long the device takes to play them."""
        parts = self.request(line).split()
        self.advance(int(parts[1]) if len(parts) > 1 else 0)
        if self.settle_seconds:
            time.sleep(self.settle_seconds)

    def advance(self, ms):
        """Lets `ms` of device time pass."""
        time.sleep(ms / 1000.0)

    def ping(self):
        return self.request("ping").split(" ", 1)[1]

    def tap(self, x, y):
        self._gesture(f"tap {x} {y}")

    def hold(self, x, y, ms=800):
        self._gesture(f"hold {x} {y} {ms}")

    def swipe(self, x0, y0, x1, y1, ms=300):
        """A flick: the finger lifts while still moving."""
        self._gesture(f"swipe {x0} {y0} {x1} {y1} {ms}")

    def drag(self, x0, y0, x1, y1, ms=400):
        """A drag that stops before the finger lifts: no momentum."""
        self._gesture(f"drag {x0} {y0} {x1} {y1} {ms}")

    def touch(self, phase, x, y):
        """One raw sample: phase is "down", "move" or "up"."""
        self.request(f"touch {phase} {x} {y}")

    def key(self, name, long=False):
        self._gesture(f"key {name}" + (" long" if long else ""))

    def state(self):
        return json.loads(self.request("state").split(" ", 1)[1])

    def perf(self, reset=False):
        if reset:
            self.request("perf reset")
            return {}
        return json.loads(self.request("perf").split(" ", 1)[1])

    def frame(self):
        """The presented frame: 15000 bytes, row-major, MSB left, 1 = black."""
        reply = self.command("shot", until="END")
        start = max(i for i, text in enumerate(reply) if text.startswith("SHOT "))
        crc = int(reply[start].split()[-1], 16)
        data = b"".join(base64.b64decode(text) for text in reply[start + 1:-1])
        if len(data) != STRIDE * HEIGHT or zlib.crc32(data) != crc:
            raise CommandError("shot: frame failed its checksum")
        return data

    def shot(self, path):
        """Saves the presented frame as a PNG and returns the path."""
        write_png(path, self.frame())
        return path

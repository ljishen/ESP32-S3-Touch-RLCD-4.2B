#!/usr/bin/env python3
"""Talk to the board's debug console over USB Serial/JTAG.

    board.py shot out.png          save what the panel shows as a PNG
    board.py send "<line>"         send one command and print the reply
    board.py log [seconds]         print everything the board says

Needs pyserial; tools/board.sh runs this inside the IDF container, which has it.
The Board class is the transport that scenario scripts build on.
"""
import argparse
import base64
import os
import re
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from devctl import HEIGHT, STRIDE, WIDTH, Device, write_png  # noqa: E402

FRAME_BYTES = STRIDE * HEIGHT

# "I (1234) tag: text", possibly wrapped in colour escapes.
LOG_LINE = re.compile(r"^(\x1b\[[0-9;]*m)?[EWIDV] \(\d+\) ")
BASE64_LINE = re.compile(r"^[A-Za-z0-9+/]+={0,2}$")


class Board(Device):
    """A line-oriented connection to the firmware's console."""

    def __init__(self, port=None, timeout=0.1):
        import serial

        # Open with pyserial's defaults, which assert DTR and RTS together.
        # Changing only one of them resets the chip through the USB
        # Serial/JTAG peripheral, so the lines are never touched afterwards.
        self.serial = serial.Serial(port or os.environ.get("ESPPORT", "/dev/ttyACM0"), 115200, timeout=timeout)
        self.pending = b""
        self.log = []  # firmware log lines seen while waiting for replies

    def close(self):
        self.serial.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def read_line(self, deadline):
        """Returns the next complete line without its ending, or None at the deadline."""
        while True:
            end = self.pending.find(b"\n")
            if end >= 0:
                line, self.pending = self.pending[:end], self.pending[end + 1:]
                return line.rstrip(b"\r").decode("utf-8", "replace")
            if time.monotonic() >= deadline:
                return None
            self.pending += self.serial.read(4096)

    def command(self, line, until=None, timeout=5.0, quiet=0.3):
        """Sends a line and returns the reply lines.

        The reply ends at the first line for which `until` holds (a string to
        match exactly, or a predicate); without `until`, when the board has
        been quiet for `quiet` seconds after the first reply line. Firmware log
        lines are kept apart in self.log.
        """
        done = (lambda text: text == until) if isinstance(until, str) else until
        self.serial.reset_input_buffer()
        self.pending = b""
        self.serial.write(line.encode() + b"\n")
        reply = []
        deadline = time.monotonic() + timeout
        while True:
            wait = deadline if done or not reply else min(deadline, time.monotonic() + quiet)
            text = self.read_line(wait)
            if text is None:
                if done or not reply:
                    raise TimeoutError(f"no complete reply to {line!r}: {reply[-3:]}")
                return reply
            if LOG_LINE.match(text):
                self.log.append(text)
                continue
            if text:
                reply.append(text)
            if done and done(text):
                return reply

    def wait_ready(self, timeout=15.0):
        """Waits until the firmware answers ping (after a reset or a flash)."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                reply = self.command("ping", until=lambda text: text.startswith("PONG"), timeout=1.0)
                return reply[-1]
            except TimeoutError:
                pass
        raise TimeoutError("the board does not answer ping")

    def frame(self):
        """The presented frame (row-major, 1 = black). A dump damaged on the way is fetched again."""
        for _ in range(3):
            reply = self.command("shot", until="END", timeout=10.0)
            headers = [i for i, text in enumerate(reply) if text.startswith("SHOT ")]
            if not headers:
                continue
            start = headers[-1]
            crc = int(reply[start].split()[-1], 16)
            data = b"".join(base64.b64decode(text) for text in reply[start + 1:-1] if BASE64_LINE.match(text))
            if len(data) == FRAME_BYTES and zlib.crc32(data) == crc:
                return data
        raise RuntimeError("no checksum-valid reply to 'shot'")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", default=None, help="serial port (default $ESPPORT or /dev/ttyACM0)")
    actions = parser.add_subparsers(dest="action", required=True)
    shot = actions.add_parser("shot", help="save the presented frame as a PNG")
    shot.add_argument("path")
    send = actions.add_parser("send", help="send a command line and print the reply")
    send.add_argument("line")
    send.add_argument("--until", help="reply line that ends the reply (default: until the board is quiet)")
    send.add_argument("--timeout", type=float, default=5.0)
    log = actions.add_parser("log", help="print the board's output")
    log.add_argument("seconds", type=float, nargs="?", default=5.0)
    args = parser.parse_args()

    with Board(args.port) as board:
        if args.action == "shot":
            pixels = board.frame()
            write_png(args.path, pixels)
            print(f"{args.path}  {WIDTH}x{HEIGHT}  crc32={zlib.crc32(pixels):08x}")
        elif args.action == "send":
            for text in board.command(args.line, until=args.until, timeout=args.timeout):
                print(text)
        else:
            deadline = time.monotonic() + args.seconds
            while (text := board.read_line(deadline)) is not None:
                print(text, flush=True)


if __name__ == "__main__":
    sys.exit(main())

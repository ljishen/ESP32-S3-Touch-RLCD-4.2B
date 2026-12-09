#!/usr/bin/env python3
"""Drive the simulator (build/host/sim) from Python.

    with Sim() as sim:
        sim.tap(200, 150)
        sim.shot("out.png")
        print(sim.state())

Time is virtual: gestures play and the UI settles before a call returns, and
advance(ms) is the only other way time passes. Run as a script, it is a console:
lines typed on stdin go to the simulator.
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from devctl import CommandError, Device  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_BINARY = os.path.join(ROOT, "build", "host", "sim")


class Sim(Device):
    settle_seconds = 0  # the simulator settles in virtual time before it reads on

    def __init__(self, binary=None, args=()):
        """`args` are the simulator's flags, e.g. ["--demo"] or ["--fresh"]."""
        self.process = subprocess.Popen([binary or DEFAULT_BINARY, *args], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True, bufsize=1)

    def close(self):
        if self.process.poll() is None:
            try:
                self.process.stdin.write("quit\n")
                self.process.stdin.close()
            except BrokenPipeError:
                pass
            self.process.wait(timeout=5)
        self.process.stdout.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def command(self, line, until=None):
        """Sends a line; returns the reply lines up to the one `until` accepts
        (a string to match, or a predicate; default: the first line)."""
        done = (lambda text: text == until) if isinstance(until, str) else until
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()
        reply = []
        while True:
            text = self.process.stdout.readline()
            if not text:
                raise CommandError(f"simulator exited during {line!r} (status {self.process.poll()})")
            reply.append(text.rstrip("\n"))
            if done is None or done(reply[-1]):
                return reply

    def advance(self, ms):
        if ms > 0:
            self.request(f"advance {ms}")

    def _gesture(self, line):
        self.request(line)  # the simulator plays the gesture and settles by itself

    def shot(self, path):
        """Lets the simulator write the PNG itself."""
        os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
        self.request(f"shot {path}")
        return path

    def record(self, directory, ms):
        """Saves one PNG per frame (frame_0000.png, ...) for the next `ms` of time."""
        os.makedirs(directory, exist_ok=True)
        self.request(f"record {directory} {ms}")

    def settle(self, on):
        """Whether commands are followed by running until the UI rests (default on)."""
        self.request("settle on" if on else "settle off")


if __name__ == "__main__":
    with Sim() as sim:
        for typed in sys.stdin:
            typed = typed.strip()
            if not typed:
                continue
            ends = "END" if typed == "shot" else None
            try:
                print("\n".join(sim.command(typed, until=ends)), flush=True)
            except CommandError as error:
                sys.exit(str(error))

#!/usr/bin/env python3
"""Writes the picture fixtures used by tests/unit/photos_test.cpp. Requires Pillow.

Every picture shows the same scene so the tests can check orientation and fit: white,
with the top-left quarter black. The files are checked in; rerun only to change them.
"""
from pathlib import Path

from PIL import Image

HERE = Path(__file__).resolve().parent


def scene(width, height, mode="RGB"):
    image = Image.new(mode, (width, height), "white")
    image.paste("black", (0, 0, width // 2, height // 2))
    return image


def main():
    small = scene(320, 240)
    small.save(HERE / "baseline.jpg", quality=85)
    small.save(HERE / "progressive.jpg", quality=85, progressive=True)
    small.save(HERE / "rgb.png")
    scene(320, 240, "L").save(HERE / "grey.png")
    scene(320, 240, "RGBA").save(HERE / "rgba.png")
    # Stored on its side, as a phone does for a portrait shot: orientation 6 means
    # "turn 90 degrees clockwise to view".
    exif = Image.Exif()
    exif[0x0112] = 6
    small.transpose(Image.Transpose.ROTATE_90).save(HERE / "turned.jpg", quality=85, exif=exif)
    # A phone-sized photo. Flat areas keep the file small.
    scene(4000, 3000).save(HERE / "12mp.jpg", quality=70)
    # Too large for the whole-image decoder that progressive files need.
    scene(2000, 1500).save(HERE / "progressive_3mp.jpg", quality=70, progressive=True)
    data = (HERE / "baseline.jpg").read_bytes()
    (HERE / "truncated.jpg").write_bytes(data[: len(data) // 2])
    (HERE / "not_a_picture.jpg").write_bytes(b"This is text, not a JPEG.\n")


if __name__ == "__main__":
    main()

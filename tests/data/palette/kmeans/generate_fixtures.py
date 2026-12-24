#!/usr/bin/env python3
"""Regenerate the gradient, rare-color and FP32 soft-bin inputs.

This is an offline authoring tool, never invoked by a test. References in
references.json are reviewed regression anchors and are not regenerated here.
"""
import argparse
import colorsys
import importlib.util
import struct
import zlib
from pathlib import Path


def soft_bin_tiff():
    # Repeat each Q10 color in an 8x8 patch to exercise atomic carries.
    size = 128
    colors = []
    for i in range(256):
        if i < 12:
            pixel = (1023 / 1024,) * 3
        elif i == 12:
            pixel = (0.0, 1.0, 0.5)
        else:
            pixel = tuple(((a * i + b * (i // 16)) % 1024) / 1024
                          for a, b in ((13, 17), (29, 7), (41, 3)))
        colors.append(struct.pack("<3f", *pixel))
    pixels = b"".join(colors[y//8*16 + x//8]
                      for y in range(size) for x in range(size))
    # Unprofiled RGB with one Deflate-compressed binary32 strip.
    strip = zlib.compress(pixels)
    extra = 8 + 2 + 11 * 12 + 4
    tags = [
        (256, 4, 1, size), (257, 4, 1, size), (258, 3, 3, extra),
        (259, 3, 1, 8), (262, 3, 1, 2), (273, 4, 1, extra + 12),
        (277, 3, 1, 3), (278, 4, 1, size), (279, 4, 1, len(strip)),
        (284, 3, 1, 1), (339, 3, 3, extra + 6),
    ]
    directory = b"".join(struct.pack("<HHII", *tag) for tag in tags)
    return (struct.pack("<2sHIH", b"II", 42, 8, len(tags)) + directory +
            struct.pack("<I6H", 0, 32, 32, 32, 3, 3, 3) + strip)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    directory = Path(__file__).resolve().parent
    source = directory.parents[3] / "tools/generate_palette_pipeline_suite_fixtures.py"
    spec = importlib.util.spec_from_file_location("palette_fixtures", source)
    generator = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(generator)
    # An odd stride permutes all 256 locations, without collision retries.
    rare = {
        (i * 73 + 19) % 256: tuple(round(channel * 255) for channel in
            colorsys.hsv_to_rgb((i * .6180339887498949) % 1,
                .72 + .27 * (i % 7) / 6, .70 + .29 * (i % 11) / 10))
        for i in range(32)
    }

    def rare_pixel(x, y, width, height):
        return rare.get(y * width + x, (24 + x * 13 + (y // 4) * 3,) * 3)

    fixtures = {
        "gradient-16.png": generator.encode_png(16, 16, generator.smooth_gradient),
        "rare-16.png": generator.encode_png(16, 16, rare_pixel),
        "soft-bin-128.tiff": soft_bin_tiff(),
    }
    for name, data in fixtures.items():
        path = directory / name
        if args.check:
            if path.read_bytes() != data:
                raise SystemExit("fixture differs: " + str(path))
        else:
            path.write_bytes(data)


if __name__ == "__main__":
    main()

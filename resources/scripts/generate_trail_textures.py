#!/usr/bin/env python3
"""Generate the procedural textures used by the trail effect shaders."""

import math
import random
import struct
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUTPUT_DIR = ROOT / "resources" / "textures"


def smoothstep(edge0, edge1, x):
    if edge0 == edge1:
        return 0.0 if x < edge0 else 1.0
    t = max(0.0, min(1.0, (x - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def write_png(path, width, height, pixels):
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)
        raw.extend(pixels[y * stride:(y + 1) * stride])

    def chunk(tag, data):
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    with path.open("wb") as file:
        file.write(b"\x89PNG\r\n\x1a\n")
        file.write(chunk(b"IHDR", header))
        file.write(chunk(b"IDAT", zlib.compress(bytes(raw), 9)))
        file.write(chunk(b"IEND", b""))


def make_gradient(width=512, height=128):
    pixels = bytearray(width * height * 4)
    for y in range(height):
        v = y / (height - 1) if height > 1 else 0.0
        edge = 1.0 - abs(2.0 * v - 1.0)
        core = edge ** 2.0
        for x in range(width):
            u = x / (width - 1) if width > 1 else 0.0
            fade_in = smoothstep(0.0, 0.12, u)
            fade_out = smoothstep(0.0, 0.12, 1.0 - u)
            pulse = 0.85 + 0.15 * math.sin(u * math.tau * 3.0)
            alpha = core * fade_in * fade_out * pulse
            value = int(max(0.0, min(1.0, alpha)) * 255)
            index = (y * width + x) * 4
            pixels[index:index + 4] = bytes((255, 255, 255, value))
    return width, height, pixels


def periodic_value_noise(size, period, rng):
    grid = [[rng.random() for _ in range(period)] for _ in range(period)]
    values = [0.0] * (size * size)
    scale = period / size

    for y in range(size):
        fy = y * scale
        iy = int(fy)
        ty = fy - iy
        sy = ty * ty * (3.0 - 2.0 * ty)
        y0 = iy % period
        y1 = (iy + 1) % period

        for x in range(size):
            fx = x * scale
            ix = int(fx)
            tx = fx - ix
            sx = tx * tx * (3.0 - 2.0 * tx)
            x0 = ix % period
            x1 = (ix + 1) % period

            top = grid[y0][x0] + (grid[y0][x1] - grid[y0][x0]) * sx
            bottom = grid[y1][x0] + (grid[y1][x1] - grid[y1][x0]) * sx
            values[y * size + x] = top + (bottom - top) * sy

    return values


def make_noise(size=512):
    rng = random.Random(20261211)
    values = [0.0] * (size * size)
    amplitude = 0.5
    period = 4

    for _ in range(5):
        layer = periodic_value_noise(size, period, rng)
        for index, value in enumerate(layer):
            values[index] += value * amplitude
        amplitude *= 0.5
        period *= 2

    minimum = min(values)
    maximum = max(values)
    scale = 1.0 / (maximum - minimum) if maximum > minimum else 1.0

    pixels = bytearray(size * size * 4)
    for index, value in enumerate(values):
        normalized = max(0.0, min(1.0, (value - minimum) * scale))
        gray = int(normalized * 255)
        offset = index * 4
        pixels[offset:offset + 4] = bytes((gray, gray, gray, 255))

    return size, size, pixels


def make_glow(size=512):
    pixels = bytearray(size * size * 4)
    center = (size - 1) / 2.0
    radius = size / 2.0

    for y in range(size):
        for x in range(size):
            dx = (x - center) / radius
            dy = (y - center) / radius
            distance = math.sqrt(dx * dx + dy * dy)
            edge = max(0.0, 1.0 - distance)
            alpha = int(edge * edge * 255)
            index = (y * size + x) * 4
            pixels[index:index + 4] = bytes((255, 255, 255, alpha))

    return size, size, pixels


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    textures = (
        ("trail_gradient.png", make_gradient()),
        ("noise_perlin.png", make_noise()),
        ("particle_glow.png", make_glow()),
    )

    for name, (width, height, pixels) in textures:
        path = OUTPUT_DIR / name
        write_png(path, width, height, pixels)
        print(f"wrote {path} ({width}x{height})")


if __name__ == "__main__":
    main()
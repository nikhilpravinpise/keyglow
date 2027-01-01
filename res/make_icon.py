"""Draws res/keyglow.ico, a dark rounded tile with the keyboard's four lit zones, and keyglow-off.ico, the
same with the zones unlit, for the tray while KeyGlow is off. Standard library only."""
import pathlib
import struct
import zlib

ZONES = [(255, 64, 96), (255, 170, 40), (60, 214, 140), (64, 140, 255)]


def pixel(x, y, size, zones):
    s = size / 32
    u, v = (x + 0.5) / s, (y + 0.5) / s  # work on a 32 unit grid

    def inside(left, top, right, bottom, radius):
        cx = min(max(u, left + radius), right - radius)
        cy = min(max(v, top + radius), bottom - radius)
        return (u - cx) ** 2 + (v - cy) ** 2 <= radius**2

    if not inside(0, 0, 32, 32, 7):
        return (0, 0, 0, 0)
    for i, colour in enumerate(zones):
        if inside(4 + i * 6.2, 9, 4 + i * 6.2 + 5.4, 23, 1.8):
            return (*colour, 255)
    return (24, 26, 32, 255)


def png(size, zones):
    rows = b""
    for y in range(size):
        rows += b"\0"
        for x in range(size):
            samples = [pixel(x + dx / 4 - 0.375, y + dy / 4 - 0.375, size, zones) for dx in range(4) for dy in range(4)]
            alpha = sum(p[3] for p in samples)
            rgb = [sum(p[i] * p[3] for p in samples) // alpha if alpha else 0 for i in range(3)]
            rows += bytes([*rgb, alpha // 16])

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    header = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(rows, 9)) + chunk(b"IEND", b"")


def icon(name, zones):
    sizes = [16, 20, 24, 32, 40, 48, 64, 256]
    images = [png(n, zones) for n in sizes]
    offset = 6 + 16 * len(sizes)
    out = struct.pack("<HHH", 0, 1, len(sizes))
    for n, data in zip(sizes, images):
        out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(data), offset)
        offset += len(data)
    pathlib.Path(__file__).with_name(name).write_bytes(out + b"".join(images))


icon("keyglow.ico", ZONES)
icon("keyglow-off.ico", [(92, 96, 110)] * 4)

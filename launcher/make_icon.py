"""Write the launcher's Windows icon (our own drawing, no game art): an orange BMX bike on a dark rounded square.
usage: python -I make_icon.py OUT.ico      (build_exe.sh runs it; Python's standard library only)"""
import math, struct, sys, zlib

BG, FG = (27, 31, 42), (242, 140, 40)


def seg(px, py, ax, ay, bx, by):
    """distance from (px, py) to the segment a-b"""
    dx, dy = bx - ax, by - ay
    t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)))
    return math.hypot(px - ax - t * dx, py - ay - t * dy)


def draw(n):
    """n x n RGBA rows, drawn in a 256-unit square and scaled"""
    s = 256.0 / n
    rear, front, r = (74, 160), (182, 160), 44
    frame = [(rear, (118, 160)), ((118, 160), (160, 96)), ((160, 96), (104, 96)), ((104, 96), (118, 160)),
             ((104, 96), rear), ((160, 96), front), ((160, 96), (150, 72)), ((140, 72), (166, 72)),
             ((104, 96), (98, 82)), ((88, 82), (110, 82))]
    rows = []
    for y in range(n):
        row = bytearray()
        for x in range(n):
            px, py = (x + 0.5) * s, (y + 0.5) * s
            # rounded square, radius 44
            qx, qy = max(abs(px - 128) - 84, 0), max(abs(py - 128) - 84, 0)
            box = math.hypot(qx, qy) - 44
            a_box = max(0.0, min(1.0, 0.5 - box / s))
            d = min(abs(math.hypot(px - c[0], py - c[1]) - r) for c in (rear, front))   # the wheels' rims
            d = min([d] + [seg(px, py, a[0], a[1], b[0], b[1]) for a, b in frame])
            a_fg = max(0.0, min(1.0, 0.5 - (d - 7) / s))                              # 14 units thick
            c = [round(BG[i] + (FG[i] - BG[i]) * a_fg) for i in range(3)]
            row += bytes(c + [round(255 * a_box)])
        rows.append(bytes(row))
    return rows


def png(n):
    rows = draw(n)
    raw = b"".join(b"\0" + r for r in rows)
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def ico(sizes=(16, 24, 32, 48, 64, 256)):
    images = [png(n) for n in sizes]
    out = struct.pack("<HHH", 0, 1, len(sizes))
    off = 6 + 16 * len(sizes)
    for n, im in zip(sizes, images):
        out += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(im), off)
        off += len(im)
    return out + b"".join(images)


if __name__ == "__main__":
    data = ico()
    assert data[:4] == b"\0\0\1\0" and len(data) > 1000   # an ICO header with its images
    with open(sys.argv[1], "wb") as f:
        f.write(data)

"""Small, analytic RGBA16F cubes; no captured scene content or prefiltering."""
from pathlib import Path
import struct

ROOT = Path(__file__).parent
FACE_COLORS = [(1, 0, 0), (0, 1, 1), (0, 1, 0), (1, 0, 1), (0, 0, 1), (1, 1, 0)]

def write(name, colors):
    size, levels = 4, 3
    pixels = bytearray()
    for face in range(6):
        for mip in range(levels):
            color = colors(face, mip)
            pixels += struct.pack("<4e", *color, 1) * (max(1, size >> mip) ** 2)
    header = struct.pack("<4I2Q9fif2Q4I", 0x4C465244, 2, size, levels,
                         0x51, 1, 0, 0, 0, -1, -1, -1, 1, 1, 1,
                         0, .5, 0, 0, 0, 0, len(pixels), 2)
    assert len(header) == 108
    (ROOT / name).write_bytes(header + pixels)

write("roughness.ductreflection", lambda face, mip: [(1, 0, 0), (0, 1, 0), (0, 0, 1)][mip])
write("red.ductreflection", lambda face, mip: (1, 0, 0))
write("green.ductreflection", lambda face, mip: (0, 1, 0))
write("directions.ductreflection", lambda face, mip: FACE_COLORS[face])

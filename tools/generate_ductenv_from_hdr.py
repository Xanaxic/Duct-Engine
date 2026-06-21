#!/usr/bin/env python3
"""Generate a Duct .ductenv resource from a Radiance RGBE HDR image."""

from __future__ import annotations

import argparse
import math
import struct
from array import array
from pathlib import Path


MAGIC_DENV = 0x564E4544
VERSION = 1
RGBA16F_BYTES_PER_TEXEL = 8


class DuctEnvError(RuntimeError):
    pass


def read_line(data: bytes, offset: int) -> tuple[bytes, int]:
    next_line = data.find(b"\n", offset)
    if next_line < 0:
        raise DuctEnvError("Unexpected EOF while reading HDR header")
    line = data[offset:next_line].rstrip(b"\r")
    return line, next_line + 1


def parse_resolution(line: bytes) -> tuple[int, int]:
    parts = line.decode("ascii", errors="strict").split()
    if len(parts) != 4 or parts[0] != "-Y" or parts[2] != "+X":
        raise DuctEnvError(f"Unsupported HDR orientation: {line!r}")
    height = int(parts[1])
    width = int(parts[3])
    if width <= 0 or height <= 0:
        raise DuctEnvError("HDR dimensions must be positive")
    return width, height


def decode_rgbe_pixel(r: int, g: int, b: int, e: int) -> tuple[float, float, float]:
    if e == 0:
        return 0.0, 0.0, 0.0
    scale = math.ldexp(1.0, e - (128 + 8))
    return r * scale, g * scale, b * scale


def read_hdr(path: Path) -> tuple[int, int, array]:
    data = path.read_bytes()
    offset = 0
    saw_format = False
    width = 0
    height = 0

    while True:
        line, offset = read_line(data, offset)
        if line.startswith(b"FORMAT="):
            saw_format = line == b"FORMAT=32-bit_rle_rgbe"
        if line.startswith((b"-Y", b"+Y")):
            width, height = parse_resolution(line)
            break

    if not saw_format:
        raise DuctEnvError("HDR file is not FORMAT=32-bit_rle_rgbe")
    if width < 8 or width > 0x7FFF:
        raise DuctEnvError("Unsupported HDR scanline width for RGBE RLE")

    pixels = array("f")
    pixels.extend([0.0] * (width * height * 3))

    channels = [bytearray(width), bytearray(width), bytearray(width), bytearray(width)]
    for y in range(height):
        if offset + 4 > len(data):
            raise DuctEnvError("Unexpected EOF before HDR scanline")
        if data[offset] != 2 or data[offset + 1] != 2:
            raise DuctEnvError("Unsupported old-style HDR scanline encoding")
        encoded_width = (data[offset + 2] << 8) | data[offset + 3]
        offset += 4
        if encoded_width != width:
            raise DuctEnvError("HDR scanline width mismatch")

        for channel in channels:
            x = 0
            while x < width:
                if offset >= len(data):
                    raise DuctEnvError("Unexpected EOF inside HDR scanline")
                code = data[offset]
                offset += 1
                if code > 128:
                    count = code - 128
                    if count == 0 or x + count > width or offset >= len(data):
                        raise DuctEnvError("Invalid HDR run-length packet")
                    value = data[offset]
                    offset += 1
                    channel[x : x + count] = bytes([value]) * count
                    x += count
                else:
                    count = code
                    if count == 0 or x + count > width or offset + count > len(data):
                        raise DuctEnvError("Invalid HDR literal packet")
                    channel[x : x + count] = data[offset : offset + count]
                    offset += count
                    x += count

        row_base = y * width * 3
        for x in range(width):
            r, g, b = decode_rgbe_pixel(
                channels[0][x], channels[1][x], channels[2][x], channels[3][x]
            )
            out = row_base + x * 3
            pixels[out] = r
            pixels[out + 1] = g
            pixels[out + 2] = b

    return width, height, pixels


def clamp_half(value: float) -> float:
    if not math.isfinite(value) or value <= 0.0:
        return 0.0
    return min(value, 65504.0)


def sample_equirect(
    pixels: array, width: int, height: int, direction: tuple[float, float, float]
) -> tuple[float, float, float]:
    x, y, z = direction
    inv_len = 1.0 / math.sqrt(max(x * x + y * y + z * z, 1.0e-20))
    x *= inv_len
    y *= inv_len
    z *= inv_len

    u = math.atan2(z, x) / (2.0 * math.pi) + 0.5
    v = math.acos(max(-1.0, min(1.0, y))) / math.pi
    src_x = u * width - 0.5
    src_y = v * height - 0.5

    x0 = math.floor(src_x)
    y0 = math.floor(src_y)
    tx = src_x - x0
    ty = src_y - y0
    x0i = int(x0) % width
    x1i = (x0i + 1) % width
    y0i = max(0, min(height - 1, int(y0)))
    y1i = max(0, min(height - 1, y0i + 1))

    def px(ix: int, iy: int) -> tuple[float, float, float]:
        base = (iy * width + ix) * 3
        return pixels[base], pixels[base + 1], pixels[base + 2]

    c00 = px(x0i, y0i)
    c10 = px(x1i, y0i)
    c01 = px(x0i, y1i)
    c11 = px(x1i, y1i)
    return tuple(
        (c00[i] * (1.0 - tx) + c10[i] * tx) * (1.0 - ty)
        + (c01[i] * (1.0 - tx) + c11[i] * tx) * ty
        for i in range(3)
    )


def cube_direction(face: int, u: float, v: float) -> tuple[float, float, float]:
    if face == 0:
        return 1.0, -v, -u
    if face == 1:
        return -1.0, -v, u
    if face == 2:
        return u, 1.0, v
    if face == 3:
        return u, -1.0, -v
    if face == 4:
        return u, -v, 1.0
    return -u, -v, -1.0


def make_cube_faces(pixels: array, width: int, height: int, size: int) -> list[array]:
    faces: list[array] = []
    for face_index in range(6):
        face = array("f")
        face.extend([0.0] * (size * size * 3))
        for y in range(size):
            v = 2.0 * ((y + 0.5) / size) - 1.0
            for x in range(size):
                u = 2.0 * ((x + 0.5) / size) - 1.0
                r, g, b = sample_equirect(
                    pixels, width, height, cube_direction(face_index, u, v)
                )
                out = (y * size + x) * 3
                face[out] = r
                face[out + 1] = g
                face[out + 2] = b
        faces.append(face)
    return faces


def downsample_face(face: array, size: int) -> array:
    next_size = max(1, size // 2)
    out = array("f")
    out.extend([0.0] * (next_size * next_size * 3))
    for y in range(next_size):
        for x in range(next_size):
            accum = [0.0, 0.0, 0.0]
            samples = 0
            for oy in range(2):
                for ox in range(2):
                    sx = min(size - 1, x * 2 + ox)
                    sy = min(size - 1, y * 2 + oy)
                    base = (sy * size + sx) * 3
                    accum[0] += face[base]
                    accum[1] += face[base + 1]
                    accum[2] += face[base + 2]
                    samples += 1
            base_out = (y * next_size + x) * 3
            out[base_out] = accum[0] / samples
            out[base_out + 1] = accum[1] / samples
            out[base_out + 2] = accum[2] / samples
    return out


def mip_count(size: int) -> int:
    count = 0
    while size > 0:
        count += 1
        size //= 2
    return count


def pack_mipped_faces(base_faces: list[array], size: int, levels: int) -> bytes:
    out = bytearray()
    pixel = struct.Struct("<eeee")
    # .ductenv cube blobs are face-major because the runtime uploads one face/lod
    # subresource at a time and computes offsets as face chain + mip offset.
    for base_face in base_faces:
        face = array("f", base_face)
        current_size = size
        for _level in range(levels):
            for index in range(0, len(face), 3):
                out += pixel.pack(
                    clamp_half(face[index]),
                    clamp_half(face[index + 1]),
                    clamp_half(face[index + 2]),
                    1.0,
                )
            if current_size > 1:
                face = downsample_face(face, current_size)
                current_size //= 2
    return bytes(out)


def resize_faces(base_faces: list[array], base_size: int, target_size: int) -> list[array]:
    if target_size > base_size:
        raise DuctEnvError("target cube size must not exceed base cube size")
    faces = [array("f", face) for face in base_faces]
    size = base_size
    while size > target_size:
        faces = [downsample_face(face, size) for face in faces]
        size //= 2
    return faces


def write_ductenv(
    output: Path,
    env_pixels: bytes,
    env_size: int,
    env_mips: int,
    irradiance_pixels: bytes,
    irradiance_size: int,
    prefilter_pixels: bytes,
    prefilter_size: int,
    prefilter_mips: int,
) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack(
        "<IIIIIIIIfIIII",
        MAGIC_DENV,
        VERSION,
        0,
        env_size,
        env_mips,
        irradiance_size,
        prefilter_size,
        prefilter_mips,
        float(prefilter_mips - 1),
        len(env_pixels),
        len(irradiance_pixels),
        len(prefilter_pixels),
        0,
    )
    output.write_bytes(header + env_pixels + irradiance_pixels + prefilter_pixels)


def require_power_of_two(value: int, name: str) -> None:
    if value <= 0 or value & (value - 1):
        raise DuctEnvError(f"{name} must be a positive power of two")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--env-size", type=int, default=512)
    parser.add_argument("--irradiance-size", type=int, default=32)
    parser.add_argument("--prefilter-size", type=int, default=256)
    args = parser.parse_args()

    try:
        require_power_of_two(args.env_size, "env-size")
        require_power_of_two(args.irradiance_size, "irradiance-size")
        require_power_of_two(args.prefilter_size, "prefilter-size")
        if args.irradiance_size > args.env_size or args.prefilter_size > args.env_size:
            raise DuctEnvError("derived cube sizes must not exceed env-size")

        width, height, hdr_pixels = read_hdr(args.input)
        base_faces = make_cube_faces(hdr_pixels, width, height, args.env_size)

        env_mips = mip_count(args.env_size)
        prefilter_mips = mip_count(args.prefilter_size)
        env_pixels = pack_mipped_faces(base_faces, args.env_size, env_mips)
        irradiance_pixels = pack_mipped_faces(
            resize_faces(base_faces, args.env_size, args.irradiance_size),
            args.irradiance_size,
            1,
        )
        prefilter_pixels = pack_mipped_faces(
            resize_faces(base_faces, args.env_size, args.prefilter_size),
            args.prefilter_size,
            prefilter_mips,
        )

        write_ductenv(
            args.output,
            env_pixels,
            args.env_size,
            env_mips,
            irradiance_pixels,
            args.irradiance_size,
            prefilter_pixels,
            args.prefilter_size,
            prefilter_mips,
        )
    except (OSError, ValueError, DuctEnvError) as exc:
        print(f"generate_ductenv_from_hdr: {exc}")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

#!/usr/bin/env python3
"""Generate a Duct .ductenv resource from a Radiance RGBE HDR image."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import struct
import subprocess
import tempfile
from array import array
from pathlib import Path


MAGIC_DENV = 0x564E4544
VERSION = 2
BAKER_VERSION = "ductenv-cpu-ibl-v2"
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


def dot(a: tuple[float, float, float], b: tuple[float, float, float]) -> float:
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def cross(a: tuple[float, float, float], b: tuple[float, float, float]) -> tuple[float, float, float]:
    return (
        a[1] * b[2] - a[2] * b[1],
        a[2] * b[0] - a[0] * b[2],
        a[0] * b[1] - a[1] * b[0],
    )


def normalize(v: tuple[float, float, float]) -> tuple[float, float, float]:
    length_sq = max(dot(v, v), 1.0e-20)
    inv_len = 1.0 / math.sqrt(length_sq)
    return v[0] * inv_len, v[1] * inv_len, v[2] * inv_len


def tangent_frame(n: tuple[float, float, float]) -> tuple[tuple[float, float, float], tuple[float, float, float]]:
    # Choose an axis that is not parallel to n so the generated basis stays stable near the poles.
    up = (0.0, 1.0, 0.0) if abs(n[1]) < 0.999 else (1.0, 0.0, 0.0)
    tangent = normalize(cross(up, n))
    bitangent = cross(n, tangent)
    return tangent, bitangent


def to_world(
    local: tuple[float, float, float],
    n: tuple[float, float, float],
    tangent: tuple[float, float, float],
    bitangent: tuple[float, float, float],
) -> tuple[float, float, float]:
    return normalize(
        (
            tangent[0] * local[0] + bitangent[0] * local[1] + n[0] * local[2],
            tangent[1] * local[0] + bitangent[1] * local[1] + n[1] * local[2],
            tangent[2] * local[0] + bitangent[2] * local[1] + n[2] * local[2],
        )
    )


def radical_inverse_vdc(bits: int) -> float:
    bits = ((bits << 16) | (bits >> 16)) & 0xFFFFFFFF
    bits = (((bits & 0x55555555) << 1) | ((bits & 0xAAAAAAAA) >> 1)) & 0xFFFFFFFF
    bits = (((bits & 0x33333333) << 2) | ((bits & 0xCCCCCCCC) >> 2)) & 0xFFFFFFFF
    bits = (((bits & 0x0F0F0F0F) << 4) | ((bits & 0xF0F0F0F0) >> 4)) & 0xFFFFFFFF
    bits = (((bits & 0x00FF00FF) << 8) | ((bits & 0xFF00FF00) >> 8)) & 0xFFFFFFFF
    return bits * 2.3283064365386963e-10


def hammersley(index: int, count: int) -> tuple[float, float]:
    return index / float(count), radical_inverse_vdc(index)


def cosine_sample_hemisphere(xi: tuple[float, float]) -> tuple[float, float, float]:
    phi = 2.0 * math.pi * xi[0]
    sin_theta = math.sqrt(xi[1])
    cos_theta = math.sqrt(max(0.0, 1.0 - xi[1]))
    return math.cos(phi) * sin_theta, math.sin(phi) * sin_theta, cos_theta


def importance_sample_ggx(
    xi: tuple[float, float], n: tuple[float, float, float], roughness: float
) -> tuple[float, float, float]:
    a = roughness * roughness
    phi = 2.0 * math.pi * xi[0]
    denom = 1.0 + (a * a - 1.0) * xi[1]
    cos_theta = math.sqrt(max(0.0, (1.0 - xi[1]) / max(denom, 1.0e-8)))
    sin_theta = math.sqrt(max(0.0, 1.0 - cos_theta * cos_theta))
    tangent, bitangent = tangent_frame(n)
    return to_world(
        (math.cos(phi) * sin_theta, math.sin(phi) * sin_theta, cos_theta),
        n,
        tangent,
        bitangent,
    )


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


def bake_irradiance_faces(
    pixels: array, width: int, height: int, size: int, sample_count: int
) -> list[array]:
    if sample_count <= 0:
        raise DuctEnvError("irradiance sample count must be positive")

    faces: list[array] = []
    for face_index in range(6):
        face = array("f")
        face.extend([0.0] * (size * size * 3))
        for y in range(size):
            v = 2.0 * ((y + 0.5) / size) - 1.0
            for x in range(size):
                u = 2.0 * ((x + 0.5) / size) - 1.0
                n = normalize(cube_direction(face_index, u, v))
                tangent, bitangent = tangent_frame(n)
                accum = [0.0, 0.0, 0.0]
                for sample in range(sample_count):
                    world_dir = to_world(
                        cosine_sample_hemisphere(hammersley(sample, sample_count)),
                        n,
                        tangent,
                        bitangent,
                    )
                    radiance = sample_equirect(pixels, width, height, world_dir)
                    accum[0] += radiance[0]
                    accum[1] += radiance[1]
                    accum[2] += radiance[2]
                out = (y * size + x) * 3
                face[out] = math.pi * accum[0] / sample_count
                face[out + 1] = math.pi * accum[1] / sample_count
                face[out + 2] = math.pi * accum[2] / sample_count
        faces.append(face)
    return faces


def bake_prefilter_mip_faces(
    pixels: array,
    width: int,
    height: int,
    size: int,
    roughness: float,
    sample_count: int,
) -> list[array]:
    if sample_count <= 0:
        raise DuctEnvError("prefilter sample count must be positive")

    faces: list[array] = []
    for face_index in range(6):
        face = array("f")
        face.extend([0.0] * (size * size * 3))
        for y in range(size):
            v = 2.0 * ((y + 0.5) / size) - 1.0
            for x in range(size):
                u = 2.0 * ((x + 0.5) / size) - 1.0
                n = normalize(cube_direction(face_index, u, v))
                view = n
                accum = [0.0, 0.0, 0.0]
                total_weight = 0.0
                for sample in range(sample_count):
                    halfway = importance_sample_ggx(hammersley(sample, sample_count), n, roughness)
                    v_dot_h = max(dot(view, halfway), 0.0)
                    light = normalize(
                        (
                            2.0 * v_dot_h * halfway[0] - view[0],
                            2.0 * v_dot_h * halfway[1] - view[1],
                            2.0 * v_dot_h * halfway[2] - view[2],
                        )
                    )
                    n_dot_l = max(dot(n, light), 0.0)
                    if n_dot_l > 0.0:
                        radiance = sample_equirect(pixels, width, height, light)
                        accum[0] += radiance[0] * n_dot_l
                        accum[1] += radiance[1] * n_dot_l
                        accum[2] += radiance[2] * n_dot_l
                        total_weight += n_dot_l
                out = (y * size + x) * 3
                if total_weight > 0.0:
                    face[out] = accum[0] / total_weight
                    face[out + 1] = accum[1] / total_weight
                    face[out + 2] = accum[2] / total_weight
                else:
                    fallback = sample_equirect(pixels, width, height, n)
                    face[out] = fallback[0]
                    face[out + 1] = fallback[1]
                    face[out + 2] = fallback[2]
        faces.append(face)
    return faces


def bake_prefilter_face_mips(
    pixels: array,
    width: int,
    height: int,
    base_faces: list[array],
    env_size: int,
    prefilter_size: int,
    levels: int,
    sample_count: int,
) -> list[list[array]]:
    if levels <= 0:
        raise DuctEnvError("prefilter mip level count must be positive")

    first_mip = resize_faces(base_faces, env_size, prefilter_size)
    face_chains: list[list[array]] = [[array("f", face)] for face in first_mip]
    max_lod = max(1, levels - 1)
    for mip in range(1, levels):
        mip_size = max(1, prefilter_size >> mip)
        roughness = mip / float(max_lod)
        mip_faces = bake_prefilter_mip_faces(
            pixels, width, height, mip_size, roughness, sample_count
        )
        for face_index in range(6):
            face_chains[face_index].append(mip_faces[face_index])
    return face_chains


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


def pack_face_mip_chains(face_chains: list[list[array]]) -> bytes:
    if len(face_chains) != 6:
        raise DuctEnvError("cube payload requires exactly 6 faces")

    out = bytearray()
    pixel = struct.Struct("<eeee")
    for chain in face_chains:
        for face in chain:
            for index in range(0, len(face), 3):
                out += pixel.pack(
                    clamp_half(face[index]),
                    clamp_half(face[index + 1]),
                    clamp_half(face[index + 2]),
                    1.0,
                )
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
        "<IIIIIIIIfIIIIIII",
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
        2,  # DTEX/DENV stable format tag: RGBA16F. Not the C++ enum ordinal.
        2,
        2,
    )
    output.write_bytes(header + env_pixels + irradiance_pixels + prefilter_pixels)


def _metadata_path(path: Path) -> str:
    # Sidecars are checked on Linux even when generated on Windows.
    return path.as_posix()


def write_metadata(
    output: Path,
    metadata_output: Path,
    input_path: Path,
    env_size: int,
    env_mips: int,
    irradiance_size: int,
    irradiance_samples: int,
    prefilter_size: int,
    prefilter_mips: int,
    prefilter_samples: int,
    source_url: str | None = None,
    source_license: str | None = None,
    encoder_report: dict | None = None,
) -> None:
    metadata_output.parent.mkdir(parents=True, exist_ok=True)
    output_bytes = output.read_bytes()
    input_bytes = input_path.read_bytes()
    if len(output_bytes) < 64 or struct.unpack_from("<II", output_bytes) != (MAGIC_DENV, VERSION):
        raise DuctEnvError("Metadata requires a complete DENV v2 output")
    formats = {2: "RGBA16F", 11: "BC6H_UF16"}
    tags = struct.unpack_from("<III", output_bytes, 52)
    if any(tag not in formats for tag in tags):
        raise DuctEnvError("Unsupported environment segment format")
    metadata = {
        "tool": "generate_ductenv_from_hdr.py",
        "baker_version": BAKER_VERSION,
        "input": _metadata_path(input_path),
        "input_sha256": hashlib.sha256(input_bytes).hexdigest(),
        "output": _metadata_path(output),
        "output_sha256": hashlib.sha256(output_bytes).hexdigest(),
        "format": {
            "magic": "DENV",
            "version": VERSION,
            "payload_layout": "face-major mip chains",
            "segment_formats": dict(
                zip(("env", "irradiance", "prefilter"), (formats[tag] for tag in tags))
            ),
        },
        "parameters": {
            "env_size": env_size,
            "env_mips": env_mips,
            "irradiance_size": irradiance_size,
            "irradiance_samples": irradiance_samples,
            "prefilter_size": prefilter_size,
            "prefilter_mips": prefilter_mips,
            "prefilter_samples": prefilter_samples,
        },
    }
    if encoder_report is not None:
        metadata["encoder_profile"] = encoder_report["encoder_profile"]
    if source_url is not None:
        metadata["source_url"] = source_url
    if source_license is not None:
        metadata["source_license"] = source_license
    metadata_output.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")


def require_power_of_two(value: int, name: str) -> None:
    if value <= 0 or value & (value - 1):
        raise DuctEnvError(f"{name} must be a positive power of two")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--importer", required=True, type=Path)
    parser.add_argument("--env-size", type=int, default=512)
    parser.add_argument("--irradiance-size", type=int, default=32)
    parser.add_argument("--prefilter-size", type=int, default=256)
    parser.add_argument("--irradiance-samples", type=int, default=128)
    parser.add_argument("--prefilter-samples", type=int, default=64)
    parser.add_argument("--metadata-output", type=Path)
    parser.add_argument("--source-url")
    parser.add_argument("--source-license")
    args = parser.parse_args()

    try:
        require_power_of_two(args.env_size, "env-size")
        require_power_of_two(args.irradiance_size, "irradiance-size")
        require_power_of_two(args.prefilter_size, "prefilter-size")
        if args.irradiance_size > args.env_size or args.prefilter_size > args.env_size:
            raise DuctEnvError("derived cube sizes must not exceed env-size")
        if args.irradiance_samples <= 0 or args.prefilter_samples <= 0:
            raise DuctEnvError("IBL sample counts must be positive")

        width, height, hdr_pixels = read_hdr(args.input)
        base_faces = make_cube_faces(hdr_pixels, width, height, args.env_size)

        env_mips = mip_count(args.env_size)
        prefilter_mips = mip_count(args.prefilter_size)
        env_pixels = pack_mipped_faces(base_faces, args.env_size, env_mips)
        irradiance_pixels = pack_mipped_faces(
            bake_irradiance_faces(
                hdr_pixels, width, height, args.irradiance_size, args.irradiance_samples
            ),
            args.irradiance_size,
            1,
        )
        prefilter_pixels = pack_face_mip_chains(
            bake_prefilter_face_mips(
                hdr_pixels,
                width,
                height,
                base_faces,
                args.env_size,
                args.prefilter_size,
                prefilter_mips,
                args.prefilter_samples,
            )
        )

        temporary_root = Path(__file__).resolve().parents[1] / "build" / "environment_generation"
        temporary_root.mkdir(parents=True, exist_ok=True)
        # Retain this build-only intermediate for quality/provenance inspection; never in resources.
        intermediate = (
            Path(tempfile.mkdtemp(prefix="environment-", dir=temporary_root)) / "uncompressed.ductenv"
        )
        write_ductenv(
            intermediate,
            env_pixels,
            args.env_size,
            env_mips,
            irradiance_pixels,
            args.irradiance_size,
            prefilter_pixels,
            args.prefilter_size,
            prefilter_mips,
        )
        print(f"Uncompressed environment: {intermediate}", flush=True)
        completed = subprocess.run(
            [str(args.importer.resolve()), "--compress-environment", str(intermediate),
             "--output", str(args.output.resolve())],
            check=True, capture_output=True, text=True,
        )
        print(completed.stdout, end="", flush=True)
        report = next(
            (json.loads(line) for line in completed.stdout.splitlines()
             if line.startswith('{"encoder_profile":')),
            None,
        )
        if report is None:
            raise DuctEnvError("Environment importer did not return an encoding report")
        if args.metadata_output is not None:
            write_metadata(
                args.output,
                args.metadata_output,
                args.input,
                args.env_size,
                env_mips,
                args.irradiance_size,
                args.irradiance_samples,
                args.prefilter_size,
                prefilter_mips,
                args.prefilter_samples,
                args.source_url,
                args.source_license,
                report,
            )
    except (OSError, ValueError, DuctEnvError, subprocess.CalledProcessError) as exc:
        if isinstance(exc, subprocess.CalledProcessError):
            print(exc.stdout, end="")
            print(exc.stderr, end="")
        print(f"generate_ductenv_from_hdr: {exc}")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

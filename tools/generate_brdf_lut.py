#!/usr/bin/env python3
"""Generate Duct's split-sum GGX BRDF LUT as a .ducttex resource."""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import struct
from pathlib import Path

MAGIC_DTEX = 0x58455444
VERSION = 3
TEXTURE_FORMAT_R16G16_SFLOAT = 3
TOOL_VERSION = "brdf-lut-cpu-v1"


class BrdfLutError(RuntimeError):
    pass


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


def geometry_schlick_ggx(n_dot_v: float, roughness: float) -> float:
    a = roughness
    k = (a * a) * 0.5
    denom = n_dot_v * (1.0 - k) + k
    if denom <= 0.0:
        return 0.0
    return n_dot_v / denom


def geometry_smith(n_dot_v: float, n_dot_l: float, roughness: float) -> float:
    return geometry_schlick_ggx(n_dot_v, roughness) * geometry_schlick_ggx(
        n_dot_l, roughness
    )


def integrate_brdf(n_dot_v: float, roughness: float, sample_count: int) -> tuple[float, float]:
    if sample_count <= 0:
        raise BrdfLutError("sample count must be positive")

    n = (0.0, 0.0, 1.0)
    view = (math.sqrt(max(0.0, 1.0 - n_dot_v * n_dot_v)), 0.0, n_dot_v)
    accum_a = 0.0
    accum_b = 0.0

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

        n_dot_l = max(light[2], 0.0)
        n_dot_h = max(halfway[2], 0.0)
        if n_dot_l > 0.0 and n_dot_h > 0.0 and n_dot_v > 0.0:
            g = geometry_smith(n_dot_v, n_dot_l, roughness)
            g_vis = (g * v_dot_h) / max(n_dot_h * n_dot_v, 1.0e-8)
            fresnel = (1.0 - v_dot_h) ** 5.0
            accum_a += (1.0 - fresnel) * g_vis
            accum_b += fresnel * g_vis

    return accum_a / sample_count, accum_b / sample_count


def clamp_half(value: float) -> float:
    if not math.isfinite(value) or value <= 0.0:
        return 0.0
    return min(value, 65504.0)


def generate_pixels(size: int, sample_count: int) -> bytes:
    if size <= 0:
        raise BrdfLutError("size must be positive")

    pixel = struct.Struct("<ee")
    out = bytearray()
    for y in range(size):
        roughness = (y + 0.5) / size
        for x in range(size):
            n_dot_v = (x + 0.5) / size
            scale, bias = integrate_brdf(n_dot_v, roughness, sample_count)
            out += pixel.pack(clamp_half(scale), clamp_half(bias))
    return bytes(out)


def write_ducttex(output: Path, size: int, pixels: bytes) -> None:
    expected_size = size * size * 4
    if len(pixels) != expected_size:
        raise BrdfLutError(f"pixel payload size mismatch: have {len(pixels)}, expected {expected_size}")

    output.parent.mkdir(parents=True, exist_ok=True)
    header = struct.pack(
        "<IIIIIII",
        MAGIC_DTEX,
        VERSION,
        0,
        size,
        size,
        TEXTURE_FORMAT_R16G16_SFLOAT,
        1,
    )
    output.write_bytes(header + pixels)


def _metadata_path(path: Path) -> str:
    # Sidecars are checked on Linux even when generated on Windows.
    return path.as_posix()


def write_metadata(output: Path, metadata_output: Path, size: int, sample_count: int) -> None:
    metadata_output.parent.mkdir(parents=True, exist_ok=True)
    metadata = {
        "tool": "generate_brdf_lut.py",
        "tool_version": TOOL_VERSION,
        "output": _metadata_path(output),
        "output_sha256": hashlib.sha256(output.read_bytes()).hexdigest(),
        "format": {
            "magic": "DTEX",
            "version": VERSION,
            "texture_format": "R16G16_SFloat",
        },
        "parameters": {
            "size": size,
            "samples": sample_count,
            "distribution": "GGX split-sum",
        },
    }
    metadata_output.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--size", type=int, default=256)
    parser.add_argument("--samples", type=int, default=256)
    parser.add_argument("--metadata-output", type=Path)
    args = parser.parse_args()

    try:
        pixels = generate_pixels(args.size, args.samples)
        write_ducttex(args.output, args.size, pixels)
        if args.metadata_output is not None:
            write_metadata(args.output, args.metadata_output, args.size, args.samples)
    except (OSError, ValueError, BrdfLutError) as exc:
        print(f"generate_brdf_lut: {exc}")
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

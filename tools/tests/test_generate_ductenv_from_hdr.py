from array import array
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import struct

import pytest


def load_generator_module():
    script = Path(__file__).resolve().parents[1] / "generate_ductenv_from_hdr.py"
    spec = importlib.util.spec_from_file_location("generate_ductenv_from_hdr", script)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def face_with_value(value: float) -> array:
    pixels = array("f")
    for _ in range(4):
        pixels.extend([value, value + 0.25, value + 0.5])
    return pixels


def texels(blob: bytes):
    pixel = struct.Struct("<eeee")
    return [pixel.unpack_from(blob, offset) for offset in range(0, len(blob), pixel.size)]


def test_pack_mipped_faces_is_face_major():
    generator = load_generator_module()
    faces = [face_with_value(float(face_index + 1)) for face_index in range(6)]

    blob = generator.pack_mipped_faces(faces, 2, 2)
    decoded = texels(blob)

    assert len(decoded) == 30
    assert decoded[0][0] == 1.0
    assert decoded[3][0] == 1.0
    assert decoded[4][0] == 1.0
    assert decoded[5][0] == 2.0


def constant_pixels(width: int, height: int, color: tuple[float, float, float]) -> array:
    pixels = array("f")
    for _ in range(width * height):
        pixels.extend(color)
    return pixels


def directional_pixels(width: int, height: int) -> array:
    pixels = array("f")
    for y in range(height):
        v = (y + 0.5) / height
        theta = v * math.pi
        for x in range(width):
            u = (x + 0.5) / width
            phi = (u - 0.5) * 2.0 * math.pi
            direction_x = math.sin(theta) * math.cos(phi)
            hot = 8.0 if direction_x > 0.85 else 0.25
            pixels.extend([hot, 0.0, 0.0])
    return pixels


def test_irradiance_convolution_uses_cosine_weighted_energy():
    generator = load_generator_module()
    pixels = constant_pixels(8, 4, (2.0, 4.0, 8.0))

    faces = generator.bake_irradiance_faces(pixels, 8, 4, 2, 16)

    first = faces[0]
    assert first[0] == pytest.approx(2.0 * math.pi, rel=1.0e-4)
    assert first[1] == pytest.approx(4.0 * math.pi, rel=1.0e-4)
    assert first[2] == pytest.approx(8.0 * math.pi, rel=1.0e-4)


def test_prefilter_mip_chain_changes_with_roughness():
    generator = load_generator_module()
    pixels = directional_pixels(32, 16)
    base_faces = generator.make_cube_faces(pixels, 32, 16, 4)

    chains = generator.bake_prefilter_face_mips(pixels, 32, 16, base_faces, 4, 4, 3, 64)

    plus_x_chain = chains[0]
    mip0_center = plus_x_chain[0][(2 * 4 + 2) * 3]
    mip2_only_texel = plus_x_chain[2][0]
    assert mip0_center > mip2_only_texel
    assert abs(mip0_center - mip2_only_texel) > 0.5


def test_ductenv_bake_golden_hash_is_stable(tmp_path):
    generator = load_generator_module()
    pixels = []
    for y in range(4):
        for x in range(8):
            pixels.extend((0.1 + x / 8, 0.2 + y / 4, 0.3 + (x + y) / 12))

    base_faces = generator.make_cube_faces(pixels, 8, 4, 4)
    env_mips = generator.mip_count(4)
    prefilter_mips = generator.mip_count(4)
    env_pixels = generator.pack_mipped_faces(base_faces, 4, env_mips)
    irradiance_pixels = generator.pack_mipped_faces(
        generator.bake_irradiance_faces(pixels, 8, 4, 2, 16), 2, 1
    )
    prefilter_pixels = generator.pack_face_mip_chains(
        generator.bake_prefilter_face_mips(pixels, 8, 4, base_faces, 4, 4, prefilter_mips, 16)
    )

    output = tmp_path / "golden.ductenv"
    generator.write_ductenv(
        output, env_pixels, 4, env_mips, irradiance_pixels, 2, prefilter_pixels, 4, prefilter_mips
    )

    assert hashlib.sha256(output.read_bytes()).hexdigest() == (
        "b94b7447faac91e79919867d54906af978adfb2e1d4ed9315fc314b6ce2906e0"
    )


def test_metadata_records_baker_version_and_hash(tmp_path):
    generator = load_generator_module()
    output = tmp_path / "sample.ductenv"
    input_path = tmp_path / "input.hdr"
    metadata = tmp_path / "sample.ductenv.meta.json"
    generator.write_ductenv(output, bytes(6*8), 1, 1, bytes(6*8), 1, bytes(6*8), 1, 1)
    input_path.write_bytes(b"input-hdr-bytes")

    generator.write_metadata(
        output,
        metadata,
        input_path,
        4,
        3,
        2,
        16,
        4,
        3,
        32,
        "https://polyhaven.com/a/kiara_1_dawn",
        "CC0",
    )

    data = json.loads(metadata.read_text(encoding="utf-8"))
    assert data["format"]["version"] == 2
    assert data["format"]["segment_formats"] == {"env": "RGBA16F", "irradiance": "RGBA16F", "prefilter": "RGBA16F"}
    assert data["baker_version"] == generator.BAKER_VERSION
    assert "\\" not in data["input"]
    assert "\\" not in data["output"]
    assert data["parameters"]["prefilter_samples"] == 32
    assert len(data["input_sha256"]) == 64
    assert len(data["output_sha256"]) == 64
    assert data["source_url"] == "https://polyhaven.com/a/kiara_1_dawn"
    assert data["source_license"] == "CC0"

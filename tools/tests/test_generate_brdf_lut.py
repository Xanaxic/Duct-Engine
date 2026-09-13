import importlib.util
import json
from pathlib import Path
import re
import struct


def load_generator_module():
    script = Path(__file__).resolve().parents[1] / "generate_brdf_lut.py"
    spec = importlib.util.spec_from_file_location("generate_brdf_lut", script)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def test_integrate_brdf_returns_finite_split_sum_terms():
    generator = load_generator_module()

    scale, bias = generator.integrate_brdf(0.75, 0.5, 64)

    assert 0.0 <= scale <= 1.25
    assert 0.0 <= bias <= 1.0


def test_generated_ducttex_header_and_payload_size(tmp_path):
    generator = load_generator_module()
    output = tmp_path / "brdf_lut.ducttex"
    pixels = generator.generate_pixels(4, 16)

    generator.write_ducttex(output, 4, pixels)
    data = output.read_bytes()
    header = struct.unpack("<IIIIIII", data[:28])

    assert header == (
        generator.MAGIC_DTEX,
        generator.VERSION,
        0,
        4,
        4,
        generator.TEXTURE_FORMAT_R16G16_SFLOAT,
        0,
    )
    assert len(data) == 28 + 4 * 4 * 4


def test_generator_version_matches_cpp_texture_loader():
    generator = load_generator_module()
    texture_resource = (
        Path(__file__).resolve().parents[2]
        / "engine"
        / "resource"
        / "resource_types"
        / "texture_resource.cpp"
    )
    match = re.search(r"kFormatVersion1\s*=\s*(\d+)",
                      texture_resource.read_text(encoding="utf-8"))

    assert match is not None
    assert generator.VERSION == int(match.group(1))


def test_metadata_records_hash_and_generation_parameters(tmp_path):
    generator = load_generator_module()
    output = tmp_path / "brdf_lut.ducttex"
    metadata = tmp_path / "brdf_lut.ducttex.meta.json"

    generator.write_ducttex(output, 2, generator.generate_pixels(2, 8))
    generator.write_metadata(output, metadata, 2, 8)

    data = json.loads(metadata.read_text(encoding="utf-8"))
    assert data["tool_version"] == generator.TOOL_VERSION
    assert "\\" not in data["output"]
    assert data["parameters"]["samples"] == 8
    assert len(data["output_sha256"]) == 64

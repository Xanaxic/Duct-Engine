import hashlib
import json
import re
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]


def _read_cpp_constant(path: Path, name: str) -> int:
    text = path.read_text(encoding="utf-8")
    match = re.search(rf"{re.escape(name)}\s*=\s*(\d+)", text)
    assert match is not None, f"{name} not found in {path}"
    return int(match.group(1))


def _resource_output_path(metadata_path: Path, metadata: dict) -> Path:
    output = metadata.get("output")
    assert isinstance(output, str) and output
    return REPO_ROOT / Path(output)


def test_engine_resource_sidecar_hashes_match_checked_in_binaries():
    metadata_files = sorted((REPO_ROOT / "resources" / "engine").glob("*.meta.json"))
    assert metadata_files, "expected engine resource metadata sidecars"

    for metadata_path in metadata_files:
        metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
        output_path = _resource_output_path(metadata_path, metadata)
        assert output_path.is_file(), f"{metadata_path} points at missing {output_path}"

        digest = hashlib.sha256(output_path.read_bytes()).hexdigest()
        assert digest == metadata.get("output_sha256"), metadata_path


def test_engine_resource_sidecar_versions_match_runtime_loaders():
    texture_version = _read_cpp_constant(
        REPO_ROOT / "engine" / "resource" / "resource_types" / "texture_resource.cpp",
        "kVersionV0",
    )
    environment_version = _read_cpp_constant(
        REPO_ROOT / "engine" / "resource" / "resource_types" / "environment_resource.cpp",
        "kVersionV1",
    )

    expected_by_suffix = {
        ".ducttexture": ("DTEX", texture_version),
        ".ductenv": ("DENV", environment_version),
    }

    for metadata_path in sorted((REPO_ROOT / "resources" / "engine").glob("*.meta.json")):
        metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
        output_path = _resource_output_path(metadata_path, metadata)
        expected = expected_by_suffix.get(output_path.suffix)
        if expected is None:
            continue

        expected_magic, expected_version = expected
        format_metadata = metadata.get("format")
        assert isinstance(format_metadata, dict), metadata_path
        assert format_metadata.get("magic") == expected_magic
        assert format_metadata.get("version") == expected_version

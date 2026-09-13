import hashlib
import json
import re
from pathlib import Path, PurePosixPath, PureWindowsPath


REPO_ROOT = Path(__file__).resolve().parents[2]


def _read_cpp_constant(path: Path, name: str) -> int:
    text = path.read_text(encoding="utf-8")
    match = re.search(rf"{re.escape(name)}\s*=\s*(\d+)", text)
    assert match is not None, f"{name} not found in {path}"
    return int(match.group(1))


def _repo_relative_posix_path(metadata_path: Path, value: object, field_name: str) -> Path:
    assert isinstance(value, str) and value, f"{metadata_path}: {field_name} must be set"
    assert "\\" not in value, f"{metadata_path}: {field_name} must use POSIX separators"

    relative_path = PurePosixPath(value)
    assert not relative_path.is_absolute(), f"{metadata_path}: {field_name} must be repo-relative"
    assert not PureWindowsPath(value).is_absolute(), (
        f"{metadata_path}: {field_name} must not use an absolute Windows path"
    )
    assert ".." not in relative_path.parts, f"{metadata_path}: {field_name} must not escape repo"
    return REPO_ROOT.joinpath(*relative_path.parts)


def _resource_output_path(metadata_path: Path, metadata: dict) -> Path:
    return _repo_relative_posix_path(metadata_path, metadata.get("output"), "output")


def test_engine_resource_sidecar_file_paths_are_repo_relative_posix():
    for metadata_path in sorted((REPO_ROOT / "resources" / "engine").glob("*.meta.json")):
        metadata = json.loads(metadata_path.read_text(encoding="utf-8"))
        for field_name in ("input", "output"):
            if field_name in metadata:
                _repo_relative_posix_path(metadata_path, metadata.get(field_name), field_name)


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
        "kFormatVersion1",
    )
    environment_version = _read_cpp_constant(
        REPO_ROOT / "engine" / "resource" / "resource_types" / "environment_resource.cpp",
        "kFormatVersion1",
    )
    mesh_version = _read_cpp_constant(
        REPO_ROOT / "engine" / "resource" / "resource_types" / "mesh_resource.cpp",
        "kVersionCurrent",
    )
    material_version = _read_cpp_constant(
        REPO_ROOT / "engine" / "resource" / "resource_types" / "material_resource.cpp",
        "kFormatVersionCurrent",
    )

    expected_by_suffix = {
        ".ducttex": ("DTEX", texture_version),
        ".ductenv": ("DENV", environment_version),
        ".ductmesh": ("DMSH", mesh_version),
        ".ductmat": ("DMAT", material_version),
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

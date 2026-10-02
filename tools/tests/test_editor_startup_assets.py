import importlib.util
import json
import shutil
import struct
import sys
from pathlib import Path

import pytest


REPO_ROOT = Path(__file__).resolve().parents[2]
CHECKER_PATH = REPO_ROOT / "tools/startup_assets/check_editor_startup_assets.py"
MANIFEST_PATH = Path("resources/engine/startup/editor/editor_startup_assets.json")

SPEC = importlib.util.spec_from_file_location("editor_startup_asset_checker", CHECKER_PATH)
assert SPEC is not None and SPEC.loader is not None
CHECKER = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = CHECKER
SPEC.loader.exec_module(CHECKER)


def _manifest(repo_root: Path) -> dict:
    return json.loads((repo_root / MANIFEST_PATH).read_text(encoding="utf-8"))


def _write_manifest(repo_root: Path, manifest: dict) -> None:
    path = repo_root / MANIFEST_PATH
    path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def _copy_bundle(tmp_path: Path) -> Path:
    manifest = _manifest(REPO_ROOT)
    relative_files = {
        MANIFEST_PATH,
        Path(manifest["master"]["path"]),
        Path(manifest["generator"]),
        Path(manifest["readme"]),
    }
    for background in manifest["backgrounds"]:
        relative_files.add(Path(background["path"]))
    for font in manifest["fonts"]:
        relative_files.update(
            {
                Path(font["path"]),
                Path(font["sourcePath"]),
                Path(font["licensePath"]),
                Path(font["sourceLicensePath"]),
            }
        )
    for relative in relative_files:
        destination = tmp_path / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(REPO_ROOT / relative, destination)
    return tmp_path


def _strip_jpeg_icc(data: bytes) -> bytes:
    assert data.startswith(b"\xFF\xD8")
    output = bytearray(data[:2])
    offset = 2
    while offset < len(data):
        assert data[offset] == 0xFF
        marker_start = offset
        while offset < len(data) and data[offset] == 0xFF:
            offset += 1
        marker = data[offset]
        offset += 1
        if marker == 0xDA:
            output.extend(data[marker_start:])
            break
        if marker == 0xD9 or marker == 0x01 or 0xD0 <= marker <= 0xD7:
            output.extend(data[marker_start:offset])
            if marker == 0xD9:
                break
            continue
        segment_size = struct.unpack_from(">H", data, offset)[0]
        segment_end = offset + segment_size
        payload = data[offset + 2 : segment_end]
        if not (marker == 0xE2 and payload.startswith(b"ICC_PROFILE\0")):
            output.extend(data[marker_start:segment_end])
        offset = segment_end
    return bytes(output)


def test_checked_in_editor_startup_bundle_passes() -> None:
    assert CHECKER.validate_bundle(REPO_ROOT, MANIFEST_PATH) == 8


def test_bundle_contract_is_exact_srgb_1x_2x_4x_with_explicit_provenance() -> None:
    manifest = _manifest(REPO_ROOT)
    assert manifest["packaging"] == {
        "runtimeMode": "bootstrap-loose-bundle",
        "availability": "repo-run",
        "installStaging": "not-implemented",
    }
    assert [entry["scalePercent"] for entry in manifest["backgrounds"]] == [100, 200, 400]
    assert [(entry["width"], entry["height"]) for entry in manifest["backgrounds"]] == [
        (800, 450),
        (1600, 900),
        (3200, 1800),
    ]
    assert all(entry["colorSpace"] == "sRGB" for entry in manifest["backgrounds"])
    assert manifest["provenance"]["status"] == "provisional-contract-valid"
    assert "project owner" in manifest["provenance"]["rightsBasis"]
    assert "Replace only" in manifest["provenance"]["replacementPolicy"]


def test_hash_mismatch_is_rejected(tmp_path: Path) -> None:
    repo_root = _copy_bundle(tmp_path)
    manifest = _manifest(repo_root)
    background = repo_root / manifest["backgrounds"][0]["path"]
    background.write_bytes(background.read_bytes() + b"corrupt")

    with pytest.raises(CHECKER.StartupAssetValidationError, match="SHA-256 mismatch"):
        CHECKER.validate_bundle(repo_root, MANIFEST_PATH)


def test_jpeg_without_embedded_icc_profile_is_rejected(tmp_path: Path) -> None:
    repo_root = _copy_bundle(tmp_path)
    manifest = _manifest(repo_root)
    entry = manifest["backgrounds"][0]
    background = repo_root / entry["path"]
    stripped = _strip_jpeg_icc(background.read_bytes())
    background.write_bytes(stripped)
    entry["sha256"] = CHECKER._sha256_bytes(stripped)
    _write_manifest(repo_root, manifest)

    with pytest.raises(CHECKER.StartupAssetValidationError, match="ICC profile"):
        CHECKER.validate_bundle(repo_root, MANIFEST_PATH)


def test_wrong_density_dimensions_are_rejected(tmp_path: Path) -> None:
    repo_root = _copy_bundle(tmp_path)
    manifest = _manifest(repo_root)
    manifest["backgrounds"][1]["width"] = 1599
    _write_manifest(repo_root, manifest)

    with pytest.raises(CHECKER.StartupAssetValidationError, match="declared width"):
        CHECKER.validate_bundle(repo_root, MANIFEST_PATH)


def test_font_or_license_drift_is_rejected(tmp_path: Path) -> None:
    repo_root = _copy_bundle(tmp_path)
    manifest = _manifest(repo_root)
    license_path = repo_root / manifest["fonts"][0]["licensePath"]
    license_path.write_text("not the source license", encoding="utf-8")

    with pytest.raises(CHECKER.StartupAssetValidationError, match="license"):
        CHECKER.validate_bundle(repo_root, MANIFEST_PATH)


def test_license_line_endings_are_canonicalized(tmp_path: Path) -> None:
    repo_root = _copy_bundle(tmp_path)
    manifest = _manifest(repo_root)
    source_license = repo_root / manifest["fonts"][0]["sourceLicensePath"]
    startup_license = repo_root / manifest["fonts"][0]["licensePath"]
    canonical = source_license.read_bytes().replace(b"\r\n", b"\n")
    source_license.write_bytes(canonical)
    startup_license.write_bytes(canonical.replace(b"\n", b"\r\n"))

    assert CHECKER.validate_bundle(repo_root, MANIFEST_PATH) == 8


def test_manifest_path_escape_is_rejected(tmp_path: Path) -> None:
    with pytest.raises(CHECKER.StartupAssetValidationError, match="escape"):
        CHECKER._resolve_repo_path(tmp_path, "../outside.jpg", "test.path")


@pytest.fixture
def builder(monkeypatch: pytest.MonkeyPatch):
    pytest.importorskip("PIL")
    monkeypatch.setitem(sys.modules, "check_editor_startup_assets", CHECKER)
    spec = importlib.util.spec_from_file_location(
        "editor_startup_asset_builder",
        REPO_ROOT / "tools/startup_assets/build_editor_startup_assets.py",
    )
    assert spec is not None and spec.loader is not None
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


@pytest.mark.parametrize(
    "field",
    [
        ("master", "path"),
        ("backgrounds", 0, "path"),
        ("fonts", 0, "sourcePath"),
        ("fonts", 0, "path"),
        ("fonts", 0, "sourceLicensePath"),
        ("fonts", 0, "licensePath"),
        ("readme",),
    ],
)
def test_builder_rejects_escaping_paths_before_any_write(tmp_path: Path, builder, field) -> None:
    repo_root = _copy_bundle(tmp_path / "repo")
    outside = tmp_path / "escaped.bin"
    outside.write_bytes(b"preserve outside")
    manifest = _manifest(repo_root)
    entry = manifest
    for key in field[:-1]:
        entry = entry[key]
    entry[field[-1]] = "../escaped.bin"
    _write_manifest(repo_root, manifest)
    before = {path: path.read_bytes() for path in repo_root.rglob("*") if path.is_file()}

    with pytest.raises(CHECKER.StartupAssetValidationError, match=rf"{field[-1]}.*escape"):
        builder.build(repo_root, MANIFEST_PATH)

    after = {path: path.read_bytes() for path in repo_root.rglob("*") if path.is_file()}
    assert after == before
    assert outside.read_bytes() == b"preserve outside"


def test_builder_preserves_generated_asset_bytes(tmp_path: Path, builder) -> None:
    repo_root = _copy_bundle(tmp_path)
    manifest = _manifest(repo_root)
    assets = [repo_root / item["path"] for item in manifest["backgrounds"] + manifest["fonts"]]
    before = {path: path.read_bytes() for path in assets}
    for item in manifest["fonts"]:
        path = repo_root / item["licensePath"]
        before[path] = path.read_bytes().replace(b"\r\n", b"\n")

    assert builder.build(repo_root, MANIFEST_PATH) == 8

    assert {path: path.read_bytes() for path in before} == before

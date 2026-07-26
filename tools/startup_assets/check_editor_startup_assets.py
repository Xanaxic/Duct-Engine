#!/usr/bin/env python3
"""Validate the Editor startup bootstrap loose bundle without third-party packages."""

from __future__ import annotations

import argparse
import binascii
import hashlib
import json
import struct
import sys
import zlib
from dataclasses import dataclass
from pathlib import Path, PurePosixPath, PureWindowsPath
from typing import Any


DEFAULT_MANIFEST = Path(
    "resources/engine/startup/editor/editor_startup_assets.json"
)
EXPECTED_MASTER_PATH = "resources/source/design/startup/editor_startup_background_master.png"
EXPECTED_GENERATOR_PATH = "tools/startup_assets/build_editor_startup_assets.py"
EXPECTED_README_PATH = "resources/engine/startup/editor/README.md"
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
JPEG_SOF_MARKERS = {
    0xC0,
    0xC1,
    0xC2,
    0xC3,
    0xC5,
    0xC6,
    0xC7,
    0xC9,
    0xCA,
    0xCB,
    0xCD,
    0xCE,
    0xCF,
}
EXPECTED_BACKGROUND_FILES = {
    100: "editor_startup_background_1x.jpg",
    200: "editor_startup_background_2x.jpg",
    400: "editor_startup_background_4x.jpg",
}
EXPECTED_FONTS = {
    "mono": {
        "path": "resources/engine/startup/editor/fonts/JetBrainsMono-Regular.ttf",
        "sourcePath": "resources/source/ui/fonts/JetBrainsMono-Regular.ttf",
        "licensePath": "resources/engine/startup/editor/fonts/JetBrainsMono-OFL.txt",
        "sourceLicensePath": "resources/source/ui/fonts/JetBrainsMono-OFL.txt",
    },
    "subject": {
        "path": "resources/engine/startup/editor/fonts/Inter-Regular.ttf",
        "sourcePath": "resources/source/ui/fonts/Inter-Regular.ttf",
        "licensePath": "resources/engine/startup/editor/fonts/Inter-LICENSE.txt",
        "sourceLicensePath": "resources/source/ui/fonts/Inter-LICENSE.txt",
    },
}


class StartupAssetValidationError(ValueError):
    """Raised when the checked-in bootstrap bundle violates its contract."""


@dataclass(frozen=True)
class ImageFacts:
    media_type: str
    width: int
    height: int
    icc_profile: bytes
    opaque: bool


def _require_object(value: object, label: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise StartupAssetValidationError(f"{label} must be an object")
    return value


def _require_list(value: object, label: str) -> list[Any]:
    if not isinstance(value, list):
        raise StartupAssetValidationError(f"{label} must be an array")
    return value


def _require_string(value: object, label: str) -> str:
    if not isinstance(value, str) or not value.strip():
        raise StartupAssetValidationError(f"{label} must be a non-empty string")
    return value


def _require_int(value: object, label: str) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise StartupAssetValidationError(f"{label} must be an integer")
    return value


def _require_sha256(value: object, label: str) -> str:
    text = _require_string(value, label)
    if len(text) != 64 or any(character not in "0123456789abcdef" for character in text):
        raise StartupAssetValidationError(f"{label} must be a lowercase SHA-256")
    return text


def _resolve_repo_path(repo_root: Path, value: object, label: str) -> Path:
    text = _require_string(value, label)
    if "\\" in text:
        raise StartupAssetValidationError(f"{label} must use POSIX separators")
    posix_path = PurePosixPath(text)
    if posix_path.is_absolute() or PureWindowsPath(text).is_absolute():
        raise StartupAssetValidationError(f"{label} must be repo-relative")
    if ".." in posix_path.parts:
        raise StartupAssetValidationError(f"{label} must not escape the repository")
    resolved_root = repo_root.resolve()
    resolved = resolved_root.joinpath(*posix_path.parts).resolve()
    if resolved != resolved_root and resolved_root not in resolved.parents:
        raise StartupAssetValidationError(f"{label} must stay inside the repository")
    return resolved


def _sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _canonical_license_text(data: bytes, label: str) -> bytes:
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as error:
        raise StartupAssetValidationError(f"{label} must be UTF-8 text") from error
    normalized = text.replace("\r\n", "\n")
    if "\r" in normalized:
        raise StartupAssetValidationError(f"{label} contains unsupported bare CR line endings")
    return normalized.encode("utf-8")


def _read_required_file(path: Path, label: str) -> bytes:
    if not path.is_file():
        raise StartupAssetValidationError(f"missing {label}: {path}")
    return path.read_bytes()


def _parse_png(data: bytes, label: str) -> ImageFacts:
    if not data.startswith(PNG_SIGNATURE):
        raise StartupAssetValidationError(f"{label} is not a PNG")

    offset = len(PNG_SIGNATURE)
    width = 0
    height = 0
    color_type: int | None = None
    has_transparency_chunk = False
    icc_profile: bytes | None = None
    saw_end = False
    while offset + 12 <= len(data):
        chunk_size = struct.unpack_from(">I", data, offset)[0]
        chunk_type = data[offset + 4 : offset + 8]
        chunk_start = offset + 8
        chunk_end = chunk_start + chunk_size
        crc_end = chunk_end + 4
        if crc_end > len(data):
            raise StartupAssetValidationError(f"{label} has a truncated PNG chunk")
        chunk_data = data[chunk_start:chunk_end]
        expected_crc = struct.unpack_from(">I", data, chunk_end)[0]
        actual_crc = binascii.crc32(chunk_type)
        actual_crc = binascii.crc32(chunk_data, actual_crc) & 0xFFFFFFFF
        if actual_crc != expected_crc:
            raise StartupAssetValidationError(f"{label} has an invalid PNG chunk CRC")

        if chunk_type == b"IHDR":
            if chunk_size != 13 or width != 0:
                raise StartupAssetValidationError(f"{label} has an invalid PNG IHDR")
            width, height = struct.unpack_from(">II", chunk_data, 0)
            color_type = chunk_data[9]
        elif chunk_type == b"iCCP":
            separator = chunk_data.find(b"\0")
            if separator <= 0 or separator + 2 > len(chunk_data):
                raise StartupAssetValidationError(f"{label} has an invalid PNG iCCP chunk")
            if chunk_data[separator + 1] != 0:
                raise StartupAssetValidationError(
                    f"{label} uses an unsupported PNG ICC compression method"
                )
            try:
                icc_profile = zlib.decompress(chunk_data[separator + 2 :])
            except zlib.error as error:
                raise StartupAssetValidationError(
                    f"{label} has an invalid compressed ICC profile"
                ) from error
        elif chunk_type == b"tRNS":
            has_transparency_chunk = True
        elif chunk_type == b"IEND":
            saw_end = True
            break
        offset = crc_end

    if not saw_end or width <= 0 or height <= 0 or color_type is None:
        raise StartupAssetValidationError(f"{label} is an incomplete PNG")
    if icc_profile is None:
        raise StartupAssetValidationError(f"{label} has no embedded ICC profile")
    opaque = color_type == 2 and not has_transparency_chunk
    return ImageFacts("image/png", width, height, icc_profile, opaque)


def _parse_jpeg(data: bytes, label: str) -> ImageFacts:
    if len(data) < 4 or data[:2] != b"\xFF\xD8":
        raise StartupAssetValidationError(f"{label} is not a JPEG")

    offset = 2
    width = 0
    height = 0
    components = 0
    icc_parts: dict[int, bytes] = {}
    icc_total: int | None = None
    while offset < len(data):
        if data[offset] != 0xFF:
            raise StartupAssetValidationError(f"{label} has an invalid JPEG marker stream")
        while offset < len(data) and data[offset] == 0xFF:
            offset += 1
        if offset >= len(data):
            break
        marker = data[offset]
        offset += 1
        if marker == 0xD9:
            break
        if marker == 0xDA:
            break
        if marker == 0x01 or 0xD0 <= marker <= 0xD7:
            continue
        if offset + 2 > len(data):
            raise StartupAssetValidationError(f"{label} has a truncated JPEG segment")
        segment_size = struct.unpack_from(">H", data, offset)[0]
        if segment_size < 2 or offset + segment_size > len(data):
            raise StartupAssetValidationError(f"{label} has an invalid JPEG segment size")
        payload = data[offset + 2 : offset + segment_size]
        offset += segment_size

        if marker in JPEG_SOF_MARKERS:
            if len(payload) < 6:
                raise StartupAssetValidationError(f"{label} has a truncated JPEG SOF")
            height, width = struct.unpack_from(">HH", payload, 1)
            components = payload[5]
        elif marker == 0xE2 and payload.startswith(b"ICC_PROFILE\0"):
            if len(payload) < 14:
                raise StartupAssetValidationError(f"{label} has a truncated JPEG ICC segment")
            sequence = payload[12]
            total = payload[13]
            if sequence == 0 or total == 0:
                raise StartupAssetValidationError(f"{label} has invalid JPEG ICC sequencing")
            if icc_total is not None and icc_total != total:
                raise StartupAssetValidationError(f"{label} has inconsistent JPEG ICC segments")
            if sequence in icc_parts:
                raise StartupAssetValidationError(f"{label} has duplicate JPEG ICC segments")
            icc_total = total
            icc_parts[sequence] = payload[14:]

    if width <= 0 or height <= 0 or components != 3:
        raise StartupAssetValidationError(f"{label} must be an RGB JPEG with valid dimensions")
    if icc_total is None or set(icc_parts) != set(range(1, icc_total + 1)):
        raise StartupAssetValidationError(f"{label} has no complete embedded ICC profile")
    icc_profile = b"".join(icc_parts[index] for index in range(1, icc_total + 1))
    return ImageFacts("image/jpeg", width, height, icc_profile, True)


def _icc_descriptions(profile: bytes) -> list[str]:
    if len(profile) < 132:
        return []
    tag_count = struct.unpack_from(">I", profile, 128)[0]
    if tag_count > 4096 or 132 + tag_count * 12 > len(profile):
        return []
    descriptions: list[str] = []
    for index in range(tag_count):
        entry = 132 + index * 12
        signature = profile[entry : entry + 4]
        tag_offset, tag_size = struct.unpack_from(">II", profile, entry + 4)
        if signature != b"desc" or tag_size < 12 or tag_offset + tag_size > len(profile):
            continue
        tag = profile[tag_offset : tag_offset + tag_size]
        if tag[:4] == b"desc" and len(tag) >= 12:
            length = struct.unpack_from(">I", tag, 8)[0]
            if 0 < length <= len(tag) - 12:
                descriptions.append(tag[12 : 12 + length - 1].decode("latin-1", "replace"))
        elif tag[:4] == b"mluc" and len(tag) >= 16:
            count, record_size = struct.unpack_from(">II", tag, 8)
            if record_size < 12 or 16 + count * record_size > len(tag):
                continue
            for record_index in range(count):
                record = 16 + record_index * record_size
                text_size, text_offset = struct.unpack_from(">II", tag, record + 4)
                if text_offset + text_size <= len(tag) and text_size % 2 == 0:
                    descriptions.append(
                        tag[text_offset : text_offset + text_size].decode("utf-16-be", "replace")
                    )
    return descriptions


def _validate_srgb_profile(profile: bytes, expected_hash: str, label: str) -> None:
    if _sha256_bytes(profile) != expected_hash:
        raise StartupAssetValidationError(f"{label} ICC profile SHA-256 mismatch")
    if len(profile) < 128 or profile[36:40] != b"acsp":
        raise StartupAssetValidationError(f"{label} has an invalid ICC profile signature")
    if profile[12:16] != b"mntr" or profile[16:20] != b"RGB " or profile[20:24] != b"XYZ ":
        raise StartupAssetValidationError(f"{label} ICC profile is not an RGB display profile")
    descriptions = _icc_descriptions(profile)
    if not any("srgb" in description.casefold() for description in descriptions):
        raise StartupAssetValidationError(f"{label} ICC profile is not identified as sRGB")


def _validate_image_entry(
    repo_root: Path,
    entry: dict[str, Any],
    label: str,
    expected_media_type: str,
    expected_width: int,
    expected_height: int,
) -> Path:
    path = _resolve_repo_path(repo_root, entry.get("path"), f"{label}.path")
    data = _read_required_file(path, label)
    if _sha256_bytes(data) != _require_sha256(entry.get("sha256"), f"{label}.sha256"):
        raise StartupAssetValidationError(f"{label} SHA-256 mismatch")
    facts = _parse_png(data, label) if expected_media_type == "image/png" else _parse_jpeg(data, label)
    if entry.get("mediaType") != expected_media_type or facts.media_type != expected_media_type:
        raise StartupAssetValidationError(f"{label} media type mismatch")
    if _require_int(entry.get("width"), f"{label}.width") != expected_width:
        raise StartupAssetValidationError(f"{label} declared width is invalid")
    if _require_int(entry.get("height"), f"{label}.height") != expected_height:
        raise StartupAssetValidationError(f"{label} declared height is invalid")
    if facts.width != expected_width or facts.height != expected_height:
        raise StartupAssetValidationError(
            f"{label} pixel size mismatch: expected={expected_width}x{expected_height}, "
            f"actual={facts.width}x{facts.height}"
        )
    if facts.width * 9 != facts.height * 16:
        raise StartupAssetValidationError(f"{label} must have an exact 16:9 aspect ratio")
    if not facts.opaque:
        raise StartupAssetValidationError(f"{label} must be fully opaque")
    if entry.get("colorSpace") != "sRGB":
        raise StartupAssetValidationError(f"{label}.colorSpace must be sRGB")
    profile_hash = _require_sha256(
        entry.get("iccProfileSha256"), f"{label}.iccProfileSha256"
    )
    _validate_srgb_profile(facts.icc_profile, profile_hash, label)
    return path


def _validate_fonts(repo_root: Path, entries: object) -> list[tuple[Path, str]]:
    fonts = _require_list(entries, "manifest.fonts")
    if len(fonts) != 2:
        raise StartupAssetValidationError("manifest.fonts must contain mono and subject fonts")
    seen_roles: set[str] = set()
    checked: list[tuple[Path, str]] = []
    for index, raw_entry in enumerate(fonts):
        entry = _require_object(raw_entry, f"manifest.fonts[{index}]")
        role = _require_string(entry.get("role"), f"manifest.fonts[{index}].role")
        if role not in {"mono", "subject"} or role in seen_roles:
            raise StartupAssetValidationError("font roles must be unique mono and subject")
        seen_roles.add(role)
        expected_paths = EXPECTED_FONTS[role]
        for key, expected_value in expected_paths.items():
            if entry.get(key) != expected_value:
                raise StartupAssetValidationError(
                    f"font {role}.{key} must be {expected_value}"
                )
        path = _resolve_repo_path(repo_root, entry.get("path"), f"font {role}.path")
        source_path = _resolve_repo_path(
            repo_root, entry.get("sourcePath"), f"font {role}.sourcePath"
        )
        license_path = _resolve_repo_path(
            repo_root, entry.get("licensePath"), f"font {role}.licensePath"
        )
        source_license_path = _resolve_repo_path(
            repo_root, entry.get("sourceLicensePath"), f"font {role}.sourceLicensePath"
        )
        font_data = _read_required_file(path, f"{role} startup font")
        source_data = _read_required_file(source_path, f"{role} source font")
        font_hash = _require_sha256(entry.get("sha256"), f"font {role}.sha256")
        if font_data != source_data or _sha256_bytes(font_data) != font_hash:
            raise StartupAssetValidationError(f"{role} startup font is not byte-identical to source")
        license_data = _canonical_license_text(
            _read_required_file(license_path, f"{role} startup font license"),
            f"{role} startup font license",
        )
        source_license_data = _canonical_license_text(
            _read_required_file(source_license_path, f"{role} source font license"),
            f"{role} source font license",
        )
        license_hash = _require_sha256(
            entry.get("licenseSha256"), f"font {role}.licenseSha256"
        )
        if license_data != source_license_data or _sha256_bytes(license_data) != license_hash:
            raise StartupAssetValidationError(
                f"{role} startup font license is not canonical-text-identical to source"
            )
        checked.extend(((path, font_hash), (license_path, license_hash)))
    if seen_roles != {"mono", "subject"}:
        raise StartupAssetValidationError("font roles must be mono and subject")
    return checked


def validate_bundle(repo_root: Path, manifest_path: Path = DEFAULT_MANIFEST) -> int:
    repo_root = repo_root.resolve()
    resolved_manifest = (
        manifest_path.resolve()
        if manifest_path.is_absolute()
        else (repo_root / manifest_path).resolve()
    )
    manifest_data = _read_required_file(resolved_manifest, "startup asset manifest")
    try:
        manifest = _require_object(json.loads(manifest_data), "manifest")
    except json.JSONDecodeError as error:
        raise StartupAssetValidationError("startup asset manifest is invalid JSON") from error

    if manifest.get("schemaVersion") != 1:
        raise StartupAssetValidationError("startup asset manifest schemaVersion 1 is required")
    if manifest.get("bundleId") != "duct.editor.startup":
        raise StartupAssetValidationError("startup asset bundleId must be duct.editor.startup")

    packaging = _require_object(manifest.get("packaging"), "manifest.packaging")
    if packaging.get("runtimeMode") != "bootstrap-loose-bundle":
        raise StartupAssetValidationError("startup assets must be a bootstrap loose bundle")
    if packaging.get("availability") != "repo-run":
        raise StartupAssetValidationError("startup asset availability must be repo-run")
    if packaging.get("installStaging") != "not-implemented":
        raise StartupAssetValidationError(
            "install/package staging must remain explicitly not-implemented"
        )

    provenance = _require_object(manifest.get("provenance"), "manifest.provenance")
    if provenance.get("status") != "provisional-contract-valid":
        raise StartupAssetValidationError(
            "startup asset provenance status must be provisional-contract-valid"
        )
    original = _require_object(provenance.get("originalSource"), "provenance.originalSource")
    _require_string(original.get("fileName"), "provenance.originalSource.fileName")
    if _require_int(original.get("width"), "provenance.originalSource.width") <= 0:
        raise StartupAssetValidationError("original source width must be positive")
    if _require_int(original.get("height"), "provenance.originalSource.height") <= 0:
        raise StartupAssetValidationError("original source height must be positive")
    _require_sha256(original.get("sha256"), "provenance.originalSource.sha256")
    if original.get("embeddedColorProfile") != "none":
        raise StartupAssetValidationError(
            "provenance must record that the provisional original had no color profile"
        )
    _require_string(provenance.get("rightsBasis"), "provenance.rightsBasis")
    _require_string(provenance.get("replacementPolicy"), "provenance.replacementPolicy")
    master_import = _require_object(provenance.get("masterImport"), "provenance.masterImport")
    _require_string(master_import.get("operation"), "provenance.masterImport.operation")
    _require_string(master_import.get("colorManagement"), "provenance.masterImport.colorManagement")

    master = _require_object(manifest.get("master"), "manifest.master")
    if master.get("path") != EXPECTED_MASTER_PATH:
        raise StartupAssetValidationError(
            f"startup master path must be {EXPECTED_MASTER_PATH}"
        )
    checked_files: list[tuple[Path, str]] = []
    master_path = _validate_image_entry(repo_root, master, "startup master", "image/png", 3200, 1800)
    checked_files.append((master_path, _require_sha256(master.get("sha256"), "master.sha256")))
    master_profile_hash = _require_sha256(
        master.get("iccProfileSha256"), "master.iccProfileSha256"
    )

    generation = _require_object(manifest.get("generation"), "manifest.generation")
    _require_string(generation.get("pillowVersion"), "generation.pillowVersion")
    if generation.get("resampling") != "LANCZOS" or generation.get("reducingGap") != 3.0:
        raise StartupAssetValidationError(
            "startup image generation must use LANCZOS with reducingGap 3.0"
        )
    jpeg = _require_object(generation.get("jpeg"), "generation.jpeg")
    if jpeg != {
        "quality": 95,
        "subsampling": 0,
        "optimize": False,
        "progressive": False,
    }:
        raise StartupAssetValidationError(
            "startup JPEG generation parameters must remain quality 95, 4:4:4, "
            "non-optimized, and non-progressive"
        )

    backgrounds = _require_list(manifest.get("backgrounds"), "manifest.backgrounds")
    if len(backgrounds) != 3:
        raise StartupAssetValidationError("startup background catalog must contain 1x/2x/4x")
    scales: list[int] = []
    for index, raw_entry in enumerate(backgrounds):
        entry = _require_object(raw_entry, f"manifest.backgrounds[{index}]")
        scale = _require_int(entry.get("scalePercent"), f"background[{index}].scalePercent")
        scales.append(scale)
        expected_name = EXPECTED_BACKGROUND_FILES.get(scale)
        if expected_name is None:
            raise StartupAssetValidationError("startup background scale must be 100, 200, or 400")
        path_text = _require_string(entry.get("path"), f"background[{index}].path")
        expected_path = f"resources/engine/startup/editor/{expected_name}"
        if path_text != expected_path:
            raise StartupAssetValidationError(
                f"startup background {scale}% must use path {expected_path}"
            )
        if entry.get("iccProfileSha256") != master_profile_hash:
            raise StartupAssetValidationError(
                f"startup background {scale}% must preserve the master sRGB profile"
            )
        width = 800 * scale // 100
        height = 450 * scale // 100
        path = _validate_image_entry(
            repo_root, entry, f"startup background {scale}%", "image/jpeg", width, height
        )
        checked_files.append(
            (path, _require_sha256(entry.get("sha256"), f"background[{index}].sha256"))
        )
    if scales != [100, 200, 400]:
        raise StartupAssetValidationError("startup backgrounds must be ordered 100, 200, 400")

    checked_files.extend(_validate_fonts(repo_root, manifest.get("fonts")))

    if manifest.get("generator") != EXPECTED_GENERATOR_PATH:
        raise StartupAssetValidationError(
            f"startup asset generator must be {EXPECTED_GENERATOR_PATH}"
        )
    generator_path = _resolve_repo_path(repo_root, EXPECTED_GENERATOR_PATH, "manifest.generator")
    _read_required_file(generator_path, "startup asset generator")
    if manifest.get("readme") != EXPECTED_README_PATH:
        raise StartupAssetValidationError(f"startup asset README must be {EXPECTED_README_PATH}")
    readme_path = _resolve_repo_path(repo_root, EXPECTED_README_PATH, "manifest.readme")
    readme = _read_required_file(readme_path, "startup asset README").decode("utf-8")
    required_readme_phrases = (
        "bootstrap loose bundle",
        "repo-run",
        "install/package staging is not implemented",
        "provisional",
    )
    folded_readme = readme.casefold()
    for phrase in required_readme_phrases:
        if phrase not in folded_readme:
            raise StartupAssetValidationError(
                f"startup asset README must state '{phrase}'"
            )
    original_hash = _require_sha256(original.get("sha256"), "provenance.originalSource.sha256")
    for expected_hash in [original_hash, *(digest for _, digest in checked_files)]:
        if expected_hash not in folded_readme:
            raise StartupAssetValidationError(
                "startup asset README does not contain every provenance SHA-256"
            )
    return len(checked_files)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path.cwd())
    parser.add_argument("--manifest", type=Path, default=DEFAULT_MANIFEST)
    args = parser.parse_args()
    try:
        count = validate_bundle(args.repo_root, args.manifest)
    except StartupAssetValidationError as error:
        print(f"Editor startup asset validation failed: {error}", file=sys.stderr)
        return 1
    print(f"Editor startup bootstrap loose bundle verified ({count} files).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

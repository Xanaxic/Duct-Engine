#!/usr/bin/env python3
"""Build deterministic Editor startup JPEG tiers from the checked-in 3200x1800 master."""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import sys
import tempfile
import time
from pathlib import Path
from typing import Any

from check_editor_startup_assets import (
    DEFAULT_MANIFEST,
    StartupAssetValidationError,
    _canonical_license_text,
    _resolve_repo_path,
    validate_bundle,
)


def _sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def _atomic_write(path: Path, data: bytes) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary_name = tempfile.mkstemp(prefix=f".{path.name}.", dir=path.parent)
    temporary_path = Path(temporary_name)
    try:
        with os.fdopen(handle, "wb") as output:
            output.write(data)
            output.flush()
            os.fsync(output.fileno())
        last_error: PermissionError | None = None
        for attempt in range(20):
            try:
                os.replace(temporary_path, path)
                last_error = None
                break
            except PermissionError as error:
                last_error = error
                time.sleep(0.05 * (attempt + 1))
        if last_error is not None:
            raise last_error
    finally:
        temporary_path.unlink(missing_ok=True)


def _render_readme(manifest: dict[str, Any]) -> str:
    provenance = manifest["provenance"]
    original = provenance["originalSource"]
    master = manifest["master"]
    lines = [
        "# Editor Startup Bootstrap Loose Bundle",
        "",
        "This directory is the physical bootstrap loose bundle used before VFS/cook mounting. "
        "It is contract-valid provisional artwork supplied for the S1 product-loading batch; "
        "the canonical master can be replaced later without changing startup code or layout.",
        "",
        "Only repo-run availability is closed. Install/package staging is not implemented in "
        "this repository and must not be claimed by downstream packaging work.",
        "",
        "## Background provenance",
        "",
        f"- Original logical file: `{original['fileName']}` "
        f"({original['width']} x {original['height']}, SHA-256 "
        f"`{original['sha256']}`).",
        f"- Rights basis: {provenance['rightsBasis']}",
        f"- Master import: {provenance['masterImport']['operation']}",
        f"- Color management: {provenance['masterImport']['colorManagement']}",
        f"- Replacement policy: {provenance['replacementPolicy']}",
        "",
        "## Checked-in image contract",
        "",
        "| Role | File | Pixels | Color | SHA-256 |",
        "|---|---|---:|---|---|",
        f"| Canonical master | `{Path(master['path']).name}` | "
        f"{master['width']} x {master['height']} | sRGB ICC | `{master['sha256']}` |",
    ]
    for background in manifest["backgrounds"]:
        lines.append(
            f"| {background['scalePercent']}% runtime tier | "
            f"`{Path(background['path']).name}` | {background['width']} x "
            f"{background['height']} | sRGB ICC | `{background['sha256']}` |"
        )
    lines.extend(
        [
            "",
            "All background files are opaque exact 16:9 images. The JPEG tiers are generated "
            "from the master with Pillow "
            f"{manifest['generation']['pillowVersion']}, LANCZOS resampling, quality "
            f"{manifest['generation']['jpeg']['quality']}, 4:4:4 chroma "
            "(`subsampling=0`), non-progressive output, and the master's embedded sRGB profile.",
            "",
            "## Private startup fonts",
            "",
            "These copies are deliberately independent from `resources/engine/ui/` so future "
            "Editor UI replacement cannot remove startup presentation dependencies.",
            "",
            "| Role | Font | Font SHA-256 | License | License SHA-256 |",
            "|---|---|---|---|---|",
        ]
    )
    for font in manifest["fonts"]:
        lines.append(
            f"| {font['role']} | `{Path(font['path']).name}` | `{font['sha256']}` | "
            f"`{Path(font['licensePath']).name}` | `{font['licenseSha256']}` |"
        )
    lines.extend(
        [
            "",
            "Both font binaries are byte-identical copies of the source files under "
            "`resources/source/ui/fonts/`. Their checked-in SIL Open Font License 1.1 texts "
            "use canonical UTF-8 LF bytes so manifest hashes are checkout-platform independent.",
            "",
            "## Regeneration and validation",
            "",
            "```powershell",
            "python tools/startup_assets/build_editor_startup_assets.py --repo-root .",
            "python tools/startup_assets/check_editor_startup_assets.py --repo-root .",
            "python -m pytest tools/tests/test_editor_startup_assets.py -q",
            "```",
            "",
            "The builder requires the exact Pillow version recorded in "
            "`editor_startup_assets.json`. The checker intentionally uses only the Python "
            "standard library so the asset gate runs in the default CI tools environment.",
            "",
        ]
    )
    return "\n".join(lines)


def build(repo_root: Path, manifest_path: Path) -> int:
    try:
        from PIL import Image, __version__ as pillow_version
    except ImportError as error:
        raise StartupAssetValidationError(
            "Pillow is required to build startup image tiers"
        ) from error

    repo_root = repo_root.resolve()
    resolved_manifest = (
        manifest_path.resolve()
        if manifest_path.is_absolute()
        else (repo_root / manifest_path).resolve()
    )
    manifest = json.loads(resolved_manifest.read_text(encoding="utf-8"))
    expected_version = manifest["generation"]["pillowVersion"]
    if pillow_version != expected_version:
        raise StartupAssetValidationError(
            f"startup asset generation requires Pillow {expected_version}, found {pillow_version}"
        )

    master_entry = manifest["master"]
    master_path = _resolve_repo_path(repo_root, master_entry["path"], "master.path")
    with Image.open(master_path) as source:
        source.load()
        if source.format != "PNG" or source.size != (3200, 1800) or source.mode != "RGB":
            raise StartupAssetValidationError(
                "startup master must be an RGB 3200x1800 PNG"
            )
        icc_profile = source.info.get("icc_profile")
        if not isinstance(icc_profile, bytes) or not icc_profile:
            raise StartupAssetValidationError("startup master must embed an ICC profile")
        master_image = source.copy()

    master_data = master_path.read_bytes()
    master_entry["sha256"] = _sha256(master_data)
    master_entry["iccProfileSha256"] = _sha256(icc_profile)

    jpeg = manifest["generation"]["jpeg"]
    generated: list[tuple[Path, bytes]] = []
    for background in manifest["backgrounds"]:
        size = (background["width"], background["height"])
        image = (
            master_image.copy()
            if master_image.size == size
            else master_image.resize(size, Image.Resampling.LANCZOS, reducing_gap=3.0)
        )
        buffer = io.BytesIO()
        image.save(
            buffer,
            format="JPEG",
            quality=jpeg["quality"],
            subsampling=jpeg["subsampling"],
            optimize=jpeg["optimize"],
            progressive=jpeg["progressive"],
            icc_profile=icc_profile,
            dpi=(96, 96),
        )
        data = buffer.getvalue()
        background["sha256"] = _sha256(data)
        background["iccProfileSha256"] = _sha256(icc_profile)
        output_path = _resolve_repo_path(
            repo_root, background["path"], f"background {background['scalePercent']}%.path"
        )
        generated.append((output_path, data))

    copied_paths: set[Path] = set()
    for font in manifest["fonts"]:
        for source_key, output_key, hash_key in (
            ("sourcePath", "path", "sha256"),
            ("sourceLicensePath", "licensePath", "licenseSha256"),
        ):
            source_path = _resolve_repo_path(
                repo_root, font[source_key], f"font {font['role']}.{source_key}"
            )
            output_path = _resolve_repo_path(
                repo_root, font[output_key], f"font {font['role']}.{output_key}"
            )
            data = source_path.read_bytes()
            if source_key == "sourceLicensePath":
                data = _canonical_license_text(data, f"font {font['role']} source license")
            font[hash_key] = _sha256(data)
            if output_path not in copied_paths:
                generated.append((output_path, data))
                copied_paths.add(output_path)

    manifest_bytes = (json.dumps(manifest, indent=2, ensure_ascii=False) + "\n").encode("utf-8")
    readme_path = _resolve_repo_path(repo_root, manifest["readme"], "readme")
    readme_bytes = _render_readme(manifest).encode("utf-8")
    for path, data in generated:
        _atomic_write(path, data)
    _atomic_write(resolved_manifest, manifest_bytes)
    _atomic_write(readme_path, readme_bytes)
    return validate_bundle(repo_root, resolved_manifest)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, default=Path.cwd())
    parser.add_argument("--manifest", type=Path, default=DEFAULT_MANIFEST)
    args = parser.parse_args()
    try:
        count = build(args.repo_root, args.manifest)
    except (OSError, KeyError, ValueError, json.JSONDecodeError) as error:
        print(f"Editor startup asset generation failed: {error}", file=sys.stderr)
        return 1
    print(f"Editor startup assets generated and verified ({count} files).")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

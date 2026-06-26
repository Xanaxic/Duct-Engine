from __future__ import annotations

import importlib.util
import json
import sys
from pathlib import Path


MODULE_PATH = Path(__file__).resolve().parents[1] / "ui_icon_atlas" / "build_editor_icon_atlas.py"
SPEC = importlib.util.spec_from_file_location("build_editor_icon_atlas", MODULE_PATH)
assert SPEC is not None
atlas = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
sys.modules[SPEC.name] = atlas
SPEC.loader.exec_module(atlas)


def test_editor_icon_atlas_generator_packs_headers_and_check(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        toolbar_dir / "save_32.png",
        atlas.RgbaImage(width=32, height=32, pixels=bytes([255, 128, 0, 0] * 1024)),
    )
    atlas.write_png_rgba(
        toolbar_dir / "open_32.png",
        atlas.RgbaImage(width=32, height=32, pixels=bytes([16, 16, 16, 0] * 1024)),
    )

    manifest_path = source_dir / "icons.json"
    manifest_path.write_text(
        json.dumps(
            {
                "version": 1,
                "atlas": {
                    "name": "test_icons",
                    "width": 64,
                    "padding": 0,
                    "virtualPath": "/engine/ui/icons/test_icons.png",
                },
                "icons": [
                    {
                        "role": "Save",
                        "displayName": "Save",
                        "class": "toolbar",
                        "source": "toolbar/save_32.png",
                    },
                    {
                        "role": "Open",
                        "displayName": "Open",
                        "class": "toolbar",
                        "source": "toolbar/open_32.png",
                    },
                ],
            }
        ),
        encoding="utf-8",
    )

    output_atlas = tmp_path / "out" / "icons.png"
    role_header = tmp_path / "out" / "roles.h"
    manifest_header = tmp_path / "out" / "manifest.h"
    provenance = tmp_path / "out" / "icons.provenance.md"
    args = [
        "--manifest",
        str(manifest_path),
        "--output-atlas",
        str(output_atlas),
        "--output-role-header",
        str(role_header),
        "--output-manifest-header",
        str(manifest_header),
        "--output-provenance",
        str(provenance),
    ]

    assert atlas.main(args) == 0
    assert atlas.main([*args, "--check"]) == 0
    assert "EditorIconRole::Save" in role_header.read_text(encoding="utf-8")
    generated_manifest = manifest_header.read_text(encoding="utf-8")
    assert "UiIconPixelRect{0, 0, 32, 32}" in generated_manifest
    assert "UiIconPixelRect{32, 0, 32, 32}" in generated_manifest
    provenance_text = provenance.read_text(encoding="utf-8")
    assert "Source Hash" in provenance_text
    assert "Generated Atlas SHA-256" in provenance_text


def _write_manifest(path: Path, icons: list[dict[str, object]]) -> None:
    path.write_text(
        json.dumps(
            {
                "version": 1,
                "atlas": {
                    "name": "test_icons",
                    "width": 64,
                    "padding": 0,
                    "virtualPath": "/engine/ui/icons/test_icons.png",
                },
                "icons": icons,
            }
        ),
        encoding="utf-8",
    )


def test_generator_rejects_production_source_rect(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        toolbar_dir / "save_32.png",
        atlas.RgbaImage(width=32, height=32, pixels=bytes([255, 128, 0, 0] * 1024)),
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.png",
                "sourceRect": {"x": 0, "y": 0, "width": 32, "height": 32},
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "sourceRect" in str(exc)
    else:
        raise AssertionError("production sourceRect should fail manifest validation")


def test_generator_rejects_toolbar_without_transparency(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        toolbar_dir / "save_32.png",
        atlas.RgbaImage(width=32, height=32, pixels=bytes([255, 128, 0, 255] * 1024)),
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.png",
            }
        ],
    )
    manifest = atlas.load_manifest(manifest_path)

    try:
        atlas.pack_icons(manifest)
    except ValueError as exc:
        assert "transparent" in str(exc)
    else:
        raise AssertionError("opaque toolbar icon should fail validation")


def test_generator_rejects_class_source_directory_mismatch(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    asset_dir = source_dir / "asset"
    asset_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        asset_dir / "save_128.png",
        atlas.RgbaImage(width=128, height=128, pixels=bytes([255, 128, 0, 0] * 16384)),
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "asset/save_128.png",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "class" in str(exc)
    else:
        raise AssertionError("class/source directory mismatch should fail")


def test_generator_rejects_invalid_class_size(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    asset_dir = source_dir / "asset"
    asset_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        asset_dir / "save_64.png",
        atlas.RgbaImage(width=64, height=64, pixels=bytes([255, 128, 0, 0] * 4096)),
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "asset",
                "source": "asset/save_64.png",
            }
        ],
    )

    try:
        atlas.pack_icons(atlas.load_manifest(manifest_path))
    except ValueError as exc:
        assert "size" in str(exc)
    else:
        raise AssertionError("asset icon with non-asset size should fail")


def test_generator_rejects_source_path_escape(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        brand_dir / "duct_logo_128.png",
        atlas.RgbaImage(width=128, height=128, pixels=bytes([255, 128, 0, 255] * 16384)),
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Logo",
                "displayName": "Logo",
                "class": "asset",
                "source": "asset/../brand/duct_logo_128.png",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "inside its class directory" in str(exc)
    else:
        raise AssertionError("source path escape should fail")


def test_generator_rejects_non_snake_source_filename(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        toolbar_dir / "SaveIcon_32.png",
        atlas.RgbaImage(width=32, height=32, pixels=bytes([255, 128, 0, 0] * 1024)),
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "SaveIcon",
                "displayName": "Save Icon",
                "class": "toolbar",
                "source": "toolbar/SaveIcon_32.png",
            }
        ],
    )

    try:
        atlas.pack_icons(atlas.load_manifest(manifest_path))
    except ValueError as exc:
        assert "lower snake case" in str(exc)
    else:
        raise AssertionError("non-snake source filename should fail")


def test_generator_requires_explicit_atlas_padding(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    atlas.write_png_rgba(
        toolbar_dir / "save_32.png",
        atlas.RgbaImage(width=32, height=32, pixels=bytes([255, 128, 0, 0] * 1024)),
    )
    manifest_path = source_dir / "icons.json"
    manifest_path.write_text(
        json.dumps(
            {
                "version": 1,
                "atlas": {
                    "name": "test_icons",
                    "width": 64,
                    "virtualPath": "/engine/ui/icons/test_icons.png",
                },
                "icons": [
                    {
                        "role": "Save",
                        "displayName": "Save",
                        "class": "toolbar",
                        "source": "toolbar/save_32.png",
                    }
                ],
            }
        ),
        encoding="utf-8",
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "padding" in str(exc)
    else:
        raise AssertionError("atlas.padding must be explicit")

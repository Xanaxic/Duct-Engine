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
    source_dir.mkdir()
    atlas.write_png_rgba(
        source_dir / "save.png",
        atlas.RgbaImage(width=2, height=2, pixels=bytes([255, 128, 0, 255] * 4)),
    )
    atlas.write_png_rgba(
        source_dir / "open.png",
        atlas.RgbaImage(width=2, height=2, pixels=bytes([16, 16, 16, 255] * 4)),
    )

    manifest_path = source_dir / "icons.json"
    manifest_path.write_text(
        json.dumps(
            {
                "version": 1,
                "atlas": {
                    "name": "test_icons",
                    "width": 4,
                    "padding": 0,
                    "virtualPath": "/engine/ui/icons/test_icons.png",
                },
                "icons": [
                    {"role": "Save", "displayName": "Save", "source": "save.png"},
                    {"role": "Open", "displayName": "Open", "source": "open.png"},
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
    assert "UiIconPixelRect{0, 0, 2, 2}" in generated_manifest
    assert "UiIconPixelRect{2, 0, 2, 2}" in generated_manifest

from __future__ import annotations

import hashlib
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


def _write_vector_svg(path: Path, size: int, *, opaque: bool = False) -> None:
    if opaque:
        shape = f'<rect width="{size}" height="{size}" fill="#ff8000"/>'
    else:
        shape = f'<circle cx="{size // 2}" cy="{size // 2}" r="{size // 4}" fill="#ff8000"/>'
    path.write_text(
        f'<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<svg xmlns="http://www.w3.org/2000/svg" '
        f'width="{size}" height="{size}" viewBox="0 0 {size} {size}">\n'
        f"  {shape}\n"
        f"</svg>\n",
        encoding="utf-8",
    )


def _write_manifest(path: Path, icons: list[dict[str, object]], atlas_width: int = 64) -> None:
    path.write_text(
        json.dumps(
            {
                "version": 1,
                "atlas": {
                    "name": "test_icons",
                    "width": atlas_width,
                    "padding": 0,
                    "virtualPath": "/engine/ui/icons/test_icons.png",
                },
                "icons": icons,
            }
        ),
        encoding="utf-8",
    )


def _svg_with_href(href: str) -> str:
    return (
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" '
        'xmlns:xlink="http://www.w3.org/1999/xlink" '
        'width="32" height="32" viewBox="0 0 32 32">\n'
        f'  <image width="32" height="32" xlink:href="{href}"/>\n'
        "</svg>\n"
    )


def test_editor_icon_atlas_generator_packs_headers_and_check(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    _write_vector_svg(toolbar_dir / "save_32.svg", 32, opaque=False)
    _write_vector_svg(toolbar_dir / "open_32.svg", 32, opaque=False)

    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.svg",
            },
            {
                "role": "Open",
                "displayName": "Open",
                "class": "toolbar",
                "source": "toolbar/open_32.svg",
            },
        ],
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
    assert "Source format: SVG" in provenance_text


def test_provenance_source_hash_is_stable_across_svg_line_endings(tmp_path: Path) -> None:
    source_dir = tmp_path / "source" / "brand"
    source_dir.mkdir(parents=True)
    svg_path = source_dir / "duct_logo_128.svg"
    svg_bytes = b'<svg xmlns="http://www.w3.org/2000/svg">\r\n  <path d="M0 0h1v1z"/>\r\n</svg>\r\n'
    svg_path.write_bytes(svg_bytes)

    icon = atlas.IconSource(
        role="DuctLogo",
        display_name="Duct Logo",
        icon_class="brand",
        source=svg_path,
        source_text="brand/duct_logo_128.svg",
    )
    packed = [atlas.PackedIcon(icon, atlas.PixelRect(x=0, y=0, width=128, height=128))]
    manifest = atlas.Manifest(
        name="test_icons",
        atlas_width=128,
        padding=0,
        virtual_path="/engine/ui/icons/test_icons.png",
        icons=[icon],
    )
    image = atlas.RgbaImage(width=128, height=128, pixels=bytes(128 * 128 * 4))

    provenance = atlas.render_provenance(manifest, image, packed)

    normalized_hash = hashlib.sha256(svg_bytes.replace(b"\r\n", b"\n")).hexdigest()
    raw_hash = hashlib.sha256(svg_bytes).hexdigest()
    assert normalized_hash in provenance
    assert raw_hash not in provenance


def test_generator_rejects_embedded_png_image_svg(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    (toolbar_dir / "save_32.svg").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" '
        'xmlns:xlink="http://www.w3.org/1999/xlink" '
        'width="32" height="32" viewBox="0 0 32 32">\n'
        '  <image width="32" height="32" xlink:href="data:image/png;base64,AAAA"/>\n'
        "</svg>\n",
        encoding="utf-8",
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.svg",
            }
        ],
    )
    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "forbidden href reference" in str(exc)
    else:
        raise AssertionError("embedded PNG image href should fail manifest validation")


def test_generator_rejects_svg_href_external_or_local_references() -> None:
    forbidden_hrefs = [
        "https://example.test/icon.png",
        "file:///C:/icons/icon.png",
        "../icons/icon.png",
        "/var/tmp/icon.png",
        "C:\\icons\\icon.png",
        "data:image/svg+xml;base64,PHN2Zy8+",
    ]
    for href in forbidden_hrefs:
        try:
            atlas.validate_svg_content(_svg_with_href(href), "test.svg")
        except ValueError as exc:
            assert "forbidden href reference" in str(exc)
        else:
            raise AssertionError(f"href should be rejected: {href}")


def test_generator_allows_fragment_hrefs_and_rejects_embedded_png_hrefs() -> None:
    atlas.validate_svg_content(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32">\n'
        '  <defs><path id="shape" d="M0 0h8v8z"/></defs>\n'
        '  <use href="#shape"/>\n'
        "</svg>\n",
        "fragment.svg",
    )
    try:
        atlas.validate_svg_content(_svg_with_href("data:image/png;base64,AAAA"), "embedded.svg")
    except ValueError as exc:
        assert "forbidden href reference" in str(exc)
    else:
        raise AssertionError("embedded PNG href should fail SVG validation")


def test_generator_rejects_resvg_binary_hash_mismatch(tmp_path: Path, monkeypatch) -> None:
    binary = tmp_path / "resvg.exe"
    binary.write_bytes(b"not the pinned binary")
    monkeypatch.setattr(atlas.platform, "system", lambda: "Windows")

    try:
        atlas.validate_resvg_binary(binary)
    except RuntimeError as exc:
        assert "hash mismatch" in str(exc)
    else:
        raise AssertionError("resvg hash mismatch should fail")


def test_generator_rejects_source_rect(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    _write_vector_svg(toolbar_dir / "save_32.svg", 32, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.svg",
                "sourceRect": {"x": 0, "y": 0, "width": 32, "height": 32},
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "sourceRect is not supported" in str(exc)
    else:
        raise AssertionError("sourceRect should fail manifest validation")


def test_generator_rejects_toolbar_without_transparency(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    _write_vector_svg(toolbar_dir / "save_32.svg", 32, opaque=True)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.svg",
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


def test_generator_rejects_asset_without_transparency(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    asset_dir = source_dir / "asset"
    asset_dir.mkdir(parents=True)
    _write_vector_svg(asset_dir / "folder_128.svg", 128, opaque=True)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "AssetFolder",
                "displayName": "Asset Folder",
                "class": "asset",
                "source": "asset/folder_128.svg",
            }
        ],
        atlas_width=128,
    )
    manifest = atlas.load_manifest(manifest_path)

    try:
        atlas.pack_icons(manifest)
    except ValueError as exc:
        assert "transparent" in str(exc)
    else:
        raise AssertionError("opaque asset icon should fail validation")


def test_generator_rejects_filetype_without_transparency(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    filetypes_dir = source_dir / "filetypes"
    filetypes_dir.mkdir(parents=True)
    _write_vector_svg(filetypes_dir / "material_128.svg", 128, opaque=True)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "FiletypeMaterial",
                "displayName": "Material",
                "class": "filetypes",
                "source": "filetypes/material_128.svg",
            }
        ],
        atlas_width=128,
    )
    manifest = atlas.load_manifest(manifest_path)

    try:
        atlas.pack_icons(manifest)
    except ValueError as exc:
        assert "transparent" in str(exc)
    else:
        raise AssertionError("opaque filetype icon should fail validation")


def test_generator_rejects_class_source_directory_mismatch(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    asset_dir = source_dir / "asset"
    asset_dir.mkdir(parents=True)
    _write_vector_svg(asset_dir / "save_128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "asset/save_128.svg",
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
    _write_vector_svg(asset_dir / "save_64.svg", 64, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "asset",
                "source": "asset/save_64.svg",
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
    _write_vector_svg(brand_dir / "duct_logo_128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Logo",
                "displayName": "Logo",
                "class": "asset",
                "source": "asset/../brand/duct_logo_128.svg",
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
    _write_vector_svg(toolbar_dir / "SaveIcon_32.svg", 32, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "SaveIcon",
                "displayName": "Save Icon",
                "class": "toolbar",
                "source": "toolbar/SaveIcon_32.svg",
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
    _write_vector_svg(toolbar_dir / "save_32.svg", 32, opaque=False)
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
                        "source": "toolbar/save_32.svg",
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


def test_generator_rejects_png_source_extension(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    (toolbar_dir / "save_32.png").write_bytes(b"")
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

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "SVG" in str(exc)
    else:
        raise AssertionError("PNG source extension should fail")


def test_generator_rejects_script_in_svg(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    (toolbar_dir / "save_32.svg").write_text(
        '<?xml version="1.0"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" '
        'viewBox="0 0 32 32">\n'
        "  <script>alert(1)</script>\n"
        '  <circle cx="16" cy="16" r="8" fill="#ff8000"/>\n'
        "</svg>\n",
        encoding="utf-8",
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.svg",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "<script>" in str(exc)
    else:
        raise AssertionError("SVG with <script> should fail")


def test_generator_rejects_remote_href_in_svg(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    toolbar_dir = source_dir / "toolbar"
    toolbar_dir.mkdir(parents=True)
    (toolbar_dir / "save_32.svg").write_text(
        '<?xml version="1.0"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" '
        'viewBox="0 0 32 32">\n'
        '  <image width="32" height="32" '
        'href="https://example.com/icon.png"/>\n'
        "</svg>\n",
        encoding="utf-8",
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "toolbar",
                "source": "toolbar/save_32.svg",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "non-local href" in str(exc)
    else:
        raise AssertionError("SVG with remote href should fail")


def test_generator_accepts_new_icon_class_sizes(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    pm_dir = source_dir / "project_manager"
    panels_dir = source_dir / "panels"
    filetypes_dir = source_dir / "filetypes"
    pm_dir.mkdir(parents=True)
    panels_dir.mkdir(parents=True)
    filetypes_dir.mkdir(parents=True)
    _write_vector_svg(pm_dir / "new_project_32.svg", 32, opaque=False)
    _write_vector_svg(panels_dir / "inspector_64.svg", 64, opaque=False)
    _write_vector_svg(filetypes_dir / "material_128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    manifest_path.write_text(
        json.dumps(
            {
                "version": 1,
                "atlas": {
                    "name": "test_icons",
                    "width": 256,
                    "padding": 0,
                    "virtualPath": "/engine/ui/icons/test_icons.png",
                },
                "icons": [
                    {
                        "role": "ProjectManagerNewProject",
                        "displayName": "New Project",
                        "class": "project_manager",
                        "source": "project_manager/new_project_32.svg",
                    },
                    {
                        "role": "PanelInspector",
                        "displayName": "Inspector",
                        "class": "panels",
                        "source": "panels/inspector_64.svg",
                    },
                    {
                        "role": "FiletypeMaterial",
                        "displayName": "Material",
                        "class": "filetypes",
                        "source": "filetypes/material_128.svg",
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
    roles_text = role_header.read_text(encoding="utf-8")
    assert "EditorIconRole::ProjectManagerNewProject" in roles_text
    assert "EditorIconRole::PanelInspector" in roles_text
    assert "EditorIconRole::FiletypeMaterial" in roles_text

from __future__ import annotations

import hashlib
import importlib.util
import json
import subprocess
import sys
from pathlib import Path


MODULE_PATH = Path(__file__).resolve().parents[1] / "ui_icon_atlas" / "build_editor_icon_atlas.py"
REPO_ROOT = Path(__file__).resolve().parents[2]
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


def _write_wordmark_svg(path: Path, width: int, height: int) -> None:
    path.write_text(
        f'<?xml version="1.0" encoding="UTF-8"?>\n'
        f'<svg xmlns="http://www.w3.org/2000/svg" '
        f'width="{width}" height="{height}" viewBox="0 0 {width} {height}">\n'
        f'  <rect x="0" y="0" width="{width}" height="{height}" fill="#ffffff"/>\n'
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
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-24-regular.svg", 24, opaque=False)
    _write_vector_svg(icon_dir / "icon-open-24-regular.svg", 24, opaque=False)

    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.svg",
            },
            {
                "role": "Open",
                "displayName": "Open",
                "class": "icon",
                "source": "icons/24/icon-open-24-regular.svg",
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
    assert "UiIconPixelRect{0, 0, 24, 24}" in generated_manifest
    assert "UiIconPixelRect{24, 0, 24, 24}" in generated_manifest
    provenance_text = provenance.read_text(encoding="utf-8")
    assert "Source Hash" in provenance_text
    assert "Generated Atlas SHA-256" in provenance_text
    assert "Source format: SVG" in provenance_text


def test_provenance_is_stable_across_svg_line_endings_and_process_cwd(
    tmp_path: Path,
    monkeypatch,
) -> None:
    source_dir = tmp_path / "source" / "brand"
    source_dir.mkdir(parents=True)
    svg_path = source_dir / "brand-duct-mark-128.svg"
    svg_bytes = b'<svg xmlns="http://www.w3.org/2000/svg">\r\n  <path d="M0 0h1v1z"/>\r\n</svg>\r\n'
    svg_path.write_bytes(svg_bytes)

    icon = atlas.IconSource(
        role="DuctLogo",
        display_name="Duct Logo",
        icon_class="brand",
        source=svg_path,
        source_text="brand/brand-duct-mark-128.svg",
    )
    packed = [atlas.PackedIcon(icon, atlas.PixelRect(x=0, y=0, width=128, height=128))]
    manifest = atlas.Manifest(
        atlases=[
            atlas.AtlasSource(
                name="test_icons",
                width=128,
                padding=0,
                virtual_path="/engine/ui/icons/test_icons.png",
            )
        ],
        icons=[icon],
    )
    image = atlas.RgbaImage(width=128, height=128, pixels=bytes(128 * 128 * 4))

    provenance = atlas.render_provenance(manifest, [image], packed)
    monkeypatch.chdir(tmp_path)
    provenance_from_other_cwd = atlas.render_provenance(manifest, [image], packed)

    normalized_hash = hashlib.sha256(svg_bytes.replace(b"\r\n", b"\n")).hexdigest()
    raw_hash = hashlib.sha256(svg_bytes).hexdigest()
    assert provenance_from_other_cwd == provenance
    assert normalized_hash in provenance
    assert raw_hash not in provenance


def test_generator_rejects_embedded_png_image_svg(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    (icon_dir / "icon-save-24-regular.svg").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" '
        'xmlns:xlink="http://www.w3.org/1999/xlink" '
        'width="24" height="24" viewBox="0 0 24 24">\n'
        '  <image width="24" height="24" xlink:href="data:image/png;base64,AAAA"/>\n'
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
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.svg",
            }
        ],
    )
    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "forbidden href reference" in str(exc)
    else:
        raise AssertionError("embedded PNG image href should fail manifest validation")


def test_generator_allows_embedded_png_for_explicit_duct_logo_brand_exception(
    tmp_path: Path,
) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    (brand_dir / "brand-duct-mark-metal-512.svg").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" '
        'width="512" height="512" viewBox="0 0 512 512">\n'
        '  <image width="512" height="512" href="data:image/png;base64,AAAA"/>\n'
        "</svg>\n",
        encoding="utf-8",
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "DuctLogo",
                "displayName": "Duct Logo",
                "class": "brand",
                "source": "brand/brand-duct-mark-metal-512.svg",
            },
        ],
        atlas_width=512,
    )

    manifest = atlas.load_manifest(manifest_path)

    assert manifest.icons[0].allow_embedded_image_href is True


def test_generator_crops_explicit_brand_transparent_bounds() -> None:
    image = atlas.RgbaImage(
        width=3,
        height=3,
        pixels=bytes(
            (
                0, 0, 0, 0,
                0, 0, 0, 0,
                0, 0, 0, 0,
                0, 0, 0, 0,
                255, 255, 255, 255,
                128, 128, 128, 128,
                0, 0, 0, 0,
                64, 64, 64, 255,
                0, 0, 0, 0,
            )
        ),
    )

    cropped = atlas.crop_transparent_bounds(image, "DuctWordmark")

    assert cropped.width == 2
    assert cropped.height == 2
    assert cropped.pixels == bytes(
        (
            255, 255, 255, 255,
            128, 128, 128, 128,
            64, 64, 64, 255,
            0, 0, 0, 0,
        )
    )


def test_generator_preserves_brand_wordmark_aspect_ratio(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    _write_wordmark_svg(brand_dir / "brand-duct-wordmark-metal-512.svg", 700, 180)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "DuctWordmark",
                "displayName": "Duct Wordmark",
                "class": "brand",
                "source": "brand/brand-duct-wordmark-metal-512.svg",
            },
        ],
        atlas_width=512,
    )

    manifest = atlas.load_manifest(manifest_path)
    render_size = atlas._render_source_size(manifest.icons[0])

    assert render_size == atlas.SvgDimensions(width=512, height=132)
    assert manifest.icons[0].crop_transparent_bounds is True


def test_generator_packs_dpi_brand_variants_into_named_atlases(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    icon_dir = source_dir / "icons" / "20"
    brand_dir.mkdir(parents=True)
    icon_dir.mkdir(parents=True)
    _write_vector_svg(brand_dir / "brand-duct-mark-metal-512.svg", 512, opaque=False)
    _write_wordmark_svg(brand_dir / "brand-duct-wordmark-metal-512.svg", 700, 180)
    _write_vector_svg(icon_dir / "icon-close-20-regular.svg", 20, opaque=False)

    brand_1x = tmp_path / "out" / "duct_editor_brand_1x.png"
    brand_2x = tmp_path / "out" / "duct_editor_brand_2x.png"
    icons = tmp_path / "out" / "duct_editor_icons.png"
    icons_2x = tmp_path / "out" / "duct_editor_icons_2x.png"
    manifest_path = source_dir / "icons.json"
    manifest_path.write_text(
        json.dumps(
            {
                "version": 2,
                "atlases": [
                    {
                        "name": "duct_editor_brand_1x",
                        "width": 256,
                        "padding": 4,
                        "virtualPath": "/engine/ui/brand/duct_editor_brand_1x.png",
                        "output": str(brand_1x),
                    },
                    {
                        "name": "duct_editor_brand_2x",
                        "width": 512,
                        "padding": 8,
                        "virtualPath": "/engine/ui/brand/duct_editor_brand_2x.png",
                        "output": str(brand_2x),
                    },
                    {
                        "name": "duct_editor_icons",
                        "width": 64,
                        "padding": 2,
                        "virtualPath": "/engine/ui/icons/duct_editor_icons.png",
                        "output": str(icons),
                    },
                    {
                        "name": "duct_editor_icons_2x",
                        "width": 128,
                        "padding": 4,
                        "virtualPath": "/engine/ui/icons/duct_editor_icons_2x.png",
                        "output": str(icons_2x),
                    },
                ],
                "icons": [
                    {
                        "role": "DuctLogo",
                        "displayName": "Duct Logo",
                        "class": "brand",
                        "source": "brand/brand-duct-mark-metal-512.svg",
                        "variants": [
                            {
                                "atlas": "duct_editor_brand_1x",
                                "scale": 1,
                                "rasterLongestEdge": 48,
                            },
                            {
                                "atlas": "duct_editor_brand_2x",
                                "scale": 2,
                                "rasterLongestEdge": 96,
                            },
                        ],
                    },
                    {
                        "role": "DuctWordmark",
                        "displayName": "Duct Wordmark",
                        "class": "brand",
                        "source": "brand/brand-duct-wordmark-metal-512.svg",
                        "variants": [
                            {
                                "atlas": "duct_editor_brand_1x",
                                "scale": 1,
                                "rasterLongestEdge": 138,
                            },
                            {
                                "atlas": "duct_editor_brand_2x",
                                "scale": 2,
                                "rasterLongestEdge": 275,
                            },
                        ],
                    },
                    {
                        "role": "ChromeClose",
                        "displayName": "Chrome Close",
                        "class": "icon",
                        "source": "icons/20/icon-close-20-regular.svg",
                        "variants": [
                            {"atlas": "duct_editor_icons", "scale": 1},
                            {"atlas": "duct_editor_icons_2x", "scale": 2},
                        ],
                    },
                ],
            }
        ),
        encoding="utf-8",
    )

    role_header = tmp_path / "out" / "roles.h"
    generated_manifest = tmp_path / "out" / "manifest.h"
    provenance = tmp_path / "out" / "icons.provenance.md"
    args = [
        "--manifest",
        str(manifest_path),
        "--output-role-header",
        str(role_header),
        "--output-manifest-header",
        str(generated_manifest),
        "--output-provenance",
        str(provenance),
    ]

    assert atlas.main(args) == 0
    assert atlas.main([*args, "--check"]) == 0
    assert brand_1x.exists()
    assert brand_2x.exists()
    assert icons.exists()
    assert icons_2x.exists()
    assert atlas.read_png_rgba(icons).width == 64
    assert atlas.read_png_rgba(icons).height == 20
    assert atlas.read_png_rgba(icons_2x).width == 128
    assert atlas.read_png_rgba(icons_2x).height == 40
    header = generated_manifest.read_text(encoding="utf-8")
    assert "kGeneratedEditorIconAtlasLayouts" in header
    assert "1.0F" in header
    assert "2.0F" in header
    assert header.count("EditorIconRole::DuctLogo") == 2
    assert header.count("EditorIconRole::DuctWordmark") == 2
    assert header.count("EditorIconRole::ChromeClose") == 2


def test_generator_rejects_duplicate_role_scale_variant(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    _write_vector_svg(brand_dir / "brand-duct-mark-128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    manifest_path.write_text(
        json.dumps(
            {
                "version": 2,
                "atlases": [
                    {
                        "name": "brand",
                        "width": 128,
                        "padding": 2,
                        "virtualPath": "/engine/ui/brand.png",
                        "output": str(tmp_path / "out" / "brand.png"),
                    }
                ],
                "icons": [
                    {
                        "role": "DuctLogo",
                        "displayName": "Duct Logo",
                        "class": "brand",
                        "source": "brand/brand-duct-mark-128.svg",
                        "variants": [
                            {"atlas": "brand", "scale": 1, "rasterLongestEdge": 48},
                            {"atlas": "brand", "scale": 1, "rasterLongestEdge": 96},
                        ],
                    }
                ],
            }
        ),
        encoding="utf-8",
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "duplicate role+scale" in str(exc)
    else:
        raise AssertionError("duplicate role+scale variant should fail")


def test_generator_rejects_embedded_png_for_non_exception_brand(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    (brand_dir / "brand-other-mark-512.svg").write_text(
        '<?xml version="1.0" encoding="UTF-8"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" '
        'width="512" height="512" viewBox="0 0 512 512">\n'
        '  <image width="512" height="512" href="data:image/png;base64,AAAA"/>\n'
        "</svg>\n",
        encoding="utf-8",
    )
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "OtherLogo",
                "displayName": "Other Logo",
                "class": "brand",
                "source": "brand/brand-other-mark-512.svg",
            },
        ],
        atlas_width=512,
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "forbidden href reference" in str(exc)
    else:
        raise AssertionError("non-exception brand embedded PNG href should fail")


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
    atlas.validate_svg_content(
        _svg_with_href("data:image/png;base64,AAAA"),
        "duct-logo.svg",
        allow_embedded_image_href=True,
    )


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


def test_generator_rejects_non_executable_linux_resvg(tmp_path: Path, monkeypatch) -> None:
    binary = tmp_path / "resvg"
    binary.write_bytes(b"not executable")
    monkeypatch.setattr(atlas.platform, "system", lambda: "Linux")
    monkeypatch.setattr(atlas.os, "access", lambda path, mode: False)

    try:
        atlas.validate_resvg_binary(binary)
    except RuntimeError as exc:
        assert "must be tracked with Git mode 100755" in str(exc)
    else:
        raise AssertionError("non-executable Linux resvg should fail")


def test_vendored_linux_resvg_is_tracked_executable() -> None:
    result = subprocess.run(
        [
            "git",
            "ls-files",
            "--stage",
            "--",
            "tools/ui_icon_atlas/vendor/resvg/linux-x86_64/resvg",
        ],
        cwd=REPO_ROOT,
        check=True,
        capture_output=True,
        text=True,
    )

    assert result.stdout.startswith("100755 ")


def test_generator_rejects_source_rect(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-24-regular.svg", 24, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.svg",
                "sourceRect": {"x": 0, "y": 0, "width": 24, "height": 24},
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "sourceRect is not supported" in str(exc)
    else:
        raise AssertionError("sourceRect should fail manifest validation")


def test_generator_rejects_icon_without_transparency(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-24-regular.svg", 24, opaque=True)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.svg",
            }
        ],
    )
    manifest = atlas.load_manifest(manifest_path)

    try:
        atlas.pack_icons(manifest)
    except ValueError as exc:
        assert "transparent" in str(exc)
    else:
        raise AssertionError("opaque icon should fail validation")


def test_generator_rejects_class_source_directory_mismatch(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-24-regular.svg", 24, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "brand",
                "source": "icons/24/icon-save-24-regular.svg",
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
    icon_dir = source_dir / "icons" / "64"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-64-regular.svg", 64, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "icon",
                "source": "icons/64/icon-save-64-regular.svg",
            }
        ],
        atlas_width=128,
    )

    try:
        atlas.pack_icons(atlas.load_manifest(manifest_path))
    except ValueError as exc:
        assert "size" in str(exc)
    else:
        raise AssertionError("icon with disallowed size should fail")


def test_generator_rejects_source_path_escape(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    (source_dir / "icons" / "24").mkdir(parents=True)
    _write_vector_svg(brand_dir / "brand-duct-mark-128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Logo",
                "displayName": "Logo",
                "class": "icon",
                "source": "icons/../brand/brand-duct-mark-128.svg",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "inside its class directory" in str(exc)
    else:
        raise AssertionError("source path escape should fail")


def test_generator_rejects_non_kebab_brand_filename(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand"
    brand_dir.mkdir(parents=True)
    _write_vector_svg(brand_dir / "DuctLogo_128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "DuctLogo",
                "displayName": "Duct Logo",
                "class": "brand",
                "source": "brand/DuctLogo_128.svg",
            }
        ],
        atlas_width=128,
    )

    try:
        atlas.pack_icons(atlas.load_manifest(manifest_path))
    except ValueError as exc:
        assert "lower kebab case" in str(exc)
    else:
        raise AssertionError("non-kebab brand filename should fail")


def test_generator_rejects_nested_brand_source_path(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    brand_dir = source_dir / "brand" / "nested"
    brand_dir.mkdir(parents=True)
    _write_vector_svg(brand_dir / "brand-duct-mark-128.svg", 128, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "DuctLogo",
                "displayName": "Duct Logo",
                "class": "brand",
                "source": "brand/nested/brand-duct-mark-128.svg",
            }
        ],
        atlas_width=128,
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "brand/<file>.svg" in str(exc)
    else:
        raise AssertionError("nested brand source path should fail")


def test_generator_rejects_non_kebab_icon_filename(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "SaveIcon_24.svg", 24, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "SaveIcon",
                "displayName": "Save Icon",
                "class": "icon",
                "source": "icons/24/SaveIcon_24.svg",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "lower kebab case" in str(exc)
    else:
        raise AssertionError("non-kebab icon filename should fail")


def test_generator_rejects_icon_size_folder_filename_mismatch(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-20-regular.svg", 20, opaque=False)
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "icon",
                "source": "icons/24/icon-save-20-regular.svg",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "size folder" in str(exc)
    else:
        raise AssertionError("size folder / filename mismatch should fail")


def test_generator_requires_explicit_atlas_padding(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    _write_vector_svg(icon_dir / "icon-save-24-regular.svg", 24, opaque=False)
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
                        "class": "icon",
                        "source": "icons/24/icon-save-24-regular.svg",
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
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    (icon_dir / "icon-save-24-regular.png").write_bytes(b"")
    manifest_path = source_dir / "icons.json"
    _write_manifest(
        manifest_path,
        [
            {
                "role": "Save",
                "displayName": "Save",
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.png",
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
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    (icon_dir / "icon-save-24-regular.svg").write_text(
        '<?xml version="1.0"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" '
        'viewBox="0 0 24 24">\n'
        "  <script>alert(1)</script>\n"
        '  <circle cx="12" cy="12" r="6" fill="#ff8000"/>\n'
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
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.svg",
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
    icon_dir = source_dir / "icons" / "24"
    icon_dir.mkdir(parents=True)
    (icon_dir / "icon-save-24-regular.svg").write_text(
        '<?xml version="1.0"?>\n'
        '<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" '
        'viewBox="0 0 24 24">\n'
        '  <image width="24" height="24" '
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
                "class": "icon",
                "source": "icons/24/icon-save-24-regular.svg",
            }
        ],
    )

    try:
        atlas.load_manifest(manifest_path)
    except ValueError as exc:
        assert "non-local href" in str(exc)
    else:
        raise AssertionError("SVG with remote href should fail")


def test_generator_accepts_all_icon_sizes_and_styles(tmp_path: Path) -> None:
    source_dir = tmp_path / "source"
    sizes = (16, 20, 24, 32, 48)
    icons: list[dict[str, object]] = []
    for size in sizes:
        size_dir = source_dir / "icons" / str(size)
        size_dir.mkdir(parents=True)
        for style in ("regular", "filled"):
            filename = f"icon-star-{size}-{style}.svg"
            _write_vector_svg(size_dir / filename, size, opaque=False)
            icons.append(
                {
                    "role": f"Star{size}{style.capitalize()}",
                    "displayName": f"Star {size} {style}",
                    "class": "icon",
                    "source": f"icons/{size}/{filename}",
                }
            )

    manifest_path = source_dir / "icons.json"
    _write_manifest(manifest_path, icons, atlas_width=512)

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
    for size in sizes:
        assert f"EditorIconRole::Star{size}Regular" in roles_text
        assert f"EditorIconRole::Star{size}Filled" in roles_text

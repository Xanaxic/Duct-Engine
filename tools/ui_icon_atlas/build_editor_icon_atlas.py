#!/usr/bin/env python3
"""Build the editor icon atlas and generated C++ icon manifest headers."""

from __future__ import annotations

import argparse
import binascii
import hashlib
import json
import platform
import re
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
import zlib
from dataclasses import dataclass
from pathlib import Path
from typing import Any


PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
ROLE_RE = re.compile(r"^[A-Z][A-Za-z0-9]*$")
BRAND_FILENAME_RE = re.compile(r"^brand-[a-z0-9]+(?:-[a-z0-9]+)*-(\d+)\.svg$")
ICON_FILENAME_RE = re.compile(r"^icon-[a-z0-9]+(?:-[a-z0-9]+)*-(\d+)-(regular|filled)\.svg$")
ALLOWED_ICON_CLASSES = {
    "brand",
    "icon",
}
CLASS_SOURCE_ROOT = {
    "brand": "brand",
    "icon": "icons",
}
ALLOWED_SIZES_BY_CLASS = {
    "brand": {24, 32, 48, 128, 256, 512},
    "icon": {16, 20, 24, 32, 48},
}
ALPHA_REQUIRED_CLASSES = {
    "icon",
}
EMBEDDED_IMAGE_BRAND_EXCEPTIONS = {
    ("DuctLogo", "brand/brand-duct-mark-metal-512.svg"),
}
CROP_TRANSPARENT_BRAND_EXCEPTIONS = {
    ("DuctWordmark", "brand/brand-duct-wordmark-metal-512.svg"),
}

RESVG_VENDOR_DIR = Path(__file__).resolve().parent / "vendor" / "resvg"
EXPECTED_RESVG_SHA256 = {
    "Windows": "433a7c744cff561ed64fcf73c7c04e239d7a07ae5f0aadbf1ba8471d63707402",
    "Linux": "a53a45eafcaf3c04ceefc0c150c3d10fdf582d143d1ca5e4a7a64e661c55f02e",
}


@dataclass(frozen=True)
class PixelRect:
    x: int
    y: int
    width: int
    height: int


@dataclass(frozen=True)
class IconSource:
    role: str
    display_name: str
    icon_class: str
    source: Path
    source_text: str
    allow_embedded_image_href: bool = False
    crop_transparent_bounds: bool = False


@dataclass(frozen=True)
class PackedIcon:
    source: IconSource
    rect: PixelRect


@dataclass(frozen=True)
class Manifest:
    name: str
    atlas_width: int
    padding: int
    virtual_path: str
    icons: list[IconSource]


@dataclass(frozen=True)
class RgbaImage:
    width: int
    height: int
    pixels: bytes
    has_alpha_channel: bool = True


@dataclass(frozen=True)
class SvgDimensions:
    width: int
    height: int


def _read_u32(data: bytes, offset: int) -> int:
    return struct.unpack(">I", data[offset : offset + 4])[0]


def read_png_rgba(path: Path) -> RgbaImage:
    data = path.read_bytes()
    if not data.startswith(PNG_SIGNATURE):
        raise ValueError(f"{path.as_posix()} is not a PNG file")

    offset = len(PNG_SIGNATURE)
    width = 0
    height = 0
    bit_depth = 0
    color_type = 0
    interlace = 0
    idat = bytearray()

    while offset < len(data):
        length = _read_u32(data, offset)
        offset += 4
        chunk_type = data[offset : offset + 4]
        offset += 4
        chunk_data = data[offset : offset + length]
        offset += length
        offset += 4  # crc

        if chunk_type == b"IHDR":
            width, height, bit_depth, color_type, _compression, _filter, interlace = struct.unpack(
                ">IIBBBBB", chunk_data
            )
        elif chunk_type == b"IDAT":
            idat.extend(chunk_data)
        elif chunk_type == b"IEND":
            break

    if width <= 0 or height <= 0:
        raise ValueError(f"{path.as_posix()} has invalid PNG dimensions")
    if bit_depth != 8:
        raise ValueError(f"{path.as_posix()} must use 8-bit PNG channels")
    if interlace != 0:
        raise ValueError(f"{path.as_posix()} must be non-interlaced")

    channels_by_type = {0: 1, 2: 3, 4: 2, 6: 4}
    if color_type not in channels_by_type:
        raise ValueError(f"{path.as_posix()} uses unsupported PNG color type {color_type}")

    channels = channels_by_type[color_type]
    stride = width * channels
    raw = zlib.decompress(bytes(idat))
    expected = (stride + 1) * height
    if len(raw) != expected:
        raise ValueError(f"{path.as_posix()} has unexpected decompressed PNG size")

    rows = bytearray(width * height * channels)
    prev = bytearray(stride)
    src = 0
    for y in range(height):
        filter_type = raw[src]
        src += 1
        row = bytearray(raw[src : src + stride])
        src += stride
        for i in range(stride):
            left = row[i - channels] if i >= channels else 0
            up = prev[i]
            up_left = prev[i - channels] if i >= channels else 0
            if filter_type == 0:
                value = row[i]
            elif filter_type == 1:
                value = row[i] + left
            elif filter_type == 2:
                value = row[i] + up
            elif filter_type == 3:
                value = row[i] + ((left + up) // 2)
            elif filter_type == 4:
                value = row[i] + _paeth(left, up, up_left)
            else:
                raise ValueError(f"{path.as_posix()} uses unsupported PNG filter {filter_type}")
            row[i] = value & 0xFF
        rows[y * stride : (y + 1) * stride] = row
        prev = row

    rgba = bytearray(width * height * 4)
    for i in range(width * height):
        if color_type == 0:
            g = rows[i]
            rgba[i * 4 : i * 4 + 4] = bytes((g, g, g, 255))
        elif color_type == 2:
            base = i * 3
            rgba[i * 4 : i * 4 + 4] = bytes((rows[base], rows[base + 1], rows[base + 2], 255))
        elif color_type == 4:
            base = i * 2
            g = rows[base]
            rgba[i * 4 : i * 4 + 4] = bytes((g, g, g, rows[base + 1]))
        elif color_type == 6:
            rgba[i * 4 : i * 4 + 4] = rows[i * 4 : i * 4 + 4]

    return RgbaImage(
        width=width,
        height=height,
        pixels=bytes(rgba),
        has_alpha_channel=color_type in (4, 6),
    )


def _paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def resvg_binary_path() -> Path:
    system = platform.system()
    if system == "Windows":
        return RESVG_VENDOR_DIR / "win64" / "resvg.exe"
    if system == "Linux":
        return RESVG_VENDOR_DIR / "linux-x86_64" / "resvg"
    raise RuntimeError(f"unsupported platform for resvg: {system}")


def validate_resvg_binary(binary: Path) -> None:
    system = platform.system()
    expected = EXPECTED_RESVG_SHA256.get(system)
    if expected is None:
        raise RuntimeError(f"unsupported platform for resvg: {system}")
    if not binary.exists():
        raise RuntimeError(f"resvg binary not found at {binary}")
    actual = hashlib.sha256(binary.read_bytes()).hexdigest()
    if actual != expected:
        raise RuntimeError(
            f"resvg binary hash mismatch for {binary}: expected {expected}, got {actual}"
        )


def validate_svg_href(href: str, source_name: str, allow_embedded_image_href: bool = False) -> None:
    value = href.strip()
    if value == "" or value.startswith("#"):
        return
    if allow_embedded_image_href and value.startswith("data:image/png;base64,"):
        return
    raise ValueError(f"{source_name} contains forbidden href reference (non-local href): {href}")


def validate_svg_content(
    svg_text: str, source_name: str, allow_embedded_image_href: bool = False
) -> None:
    if "<script" in svg_text.lower():
        raise ValueError(f"{source_name} contains a <script> element, which is forbidden")
    try:
        root = ET.fromstring(svg_text)
    except ET.ParseError as exc:
        raise ValueError(f"{source_name} is not well-formed XML: {exc}") from exc
    for elem in root.iter():
        href = elem.get("href") or elem.get("{http://www.w3.org/1999/xlink}href")
        if href is not None:
            validate_svg_href(href, source_name, allow_embedded_image_href)


def read_svg_rgba(
    path: Path, nominal_width: int, nominal_height: int, allow_embedded_image_href: bool = False
) -> RgbaImage:
    svg_text = path.read_text(encoding="utf-8")
    validate_svg_content(svg_text, path.as_posix(), allow_embedded_image_href)
    binary = resvg_binary_path()
    validate_resvg_binary(binary)
    with tempfile.NamedTemporaryFile(suffix=".png", delete=False) as tmp:
        tmp_png = Path(tmp.name)
    try:
        subprocess.run(
            [
                str(binary),
                "-w",
                str(nominal_width),
                "-h",
                str(nominal_height),
                str(path),
                str(tmp_png),
            ],
            check=True,
            capture_output=True,
        )
        return read_png_rgba(tmp_png)
    finally:
        tmp_png.unlink(missing_ok=True)


def write_png_rgba(path: Path, image: RgbaImage) -> None:
    def chunk(kind: bytes, payload: bytes) -> bytes:
        crc = binascii.crc32(kind)
        crc = binascii.crc32(payload, crc) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", crc)

    rows = bytearray()
    stride = image.width * 4
    for y in range(image.height):
        rows.append(0)
        rows.extend(image.pixels[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", image.width, image.height, 8, 6, 0, 0, 0)
    payload = PNG_SIGNATURE + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
    payload += chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(payload)


def load_manifest(path: Path) -> Manifest:
    data = json.loads(path.read_text(encoding="utf-8"))
    if data.get("version") != 1:
        raise ValueError("icon manifest version must be 1")

    atlas = data.get("atlas")
    if not isinstance(atlas, dict):
        raise ValueError("icon manifest requires atlas object")
    name = _required_string(atlas, "name")
    width = _required_int(atlas, "width")
    padding = _required_int(atlas, "padding")
    virtual_path = _required_string(atlas, "virtualPath")
    if width <= 0:
        raise ValueError("atlas.width must be positive")
    if padding < 0:
        raise ValueError("atlas.padding must be non-negative")
    if not virtual_path.startswith("/"):
        raise ValueError("atlas.virtualPath must be absolute within VFS")

    raw_icons = data.get("icons")
    if not isinstance(raw_icons, list) or not raw_icons:
        raise ValueError("icon manifest requires non-empty icons array")

    seen: set[str] = set()
    icons: list[IconSource] = []
    for raw in raw_icons:
        if not isinstance(raw, dict):
            raise ValueError("icon entries must be objects")
        role = _required_string(raw, "role")
        if not ROLE_RE.match(role):
            raise ValueError(f"invalid icon role name: {role}")
        if role in seen:
            raise ValueError(f"duplicate icon role: {role}")
        seen.add(role)

        display_name = _required_string(raw, "displayName")
        icon_class = _required_string(raw, "class")
        if icon_class not in ALLOWED_ICON_CLASSES:
            raise ValueError(f"{role}.class must be one of {sorted(ALLOWED_ICON_CLASSES)}")

        source_text = _required_string(raw, "source")
        source_path = Path(source_text)
        if source_path.is_absolute():
            raise ValueError(f"{role}.source must be relative to the manifest")
        if source_path.suffix.lower() != ".svg":
            raise ValueError(f"{role}.source must reference an SVG file")
        expected_root = CLASS_SOURCE_ROOT[icon_class]
        if source_path.parts[0] != expected_root:
            raise ValueError(f"{role}.class must match source directory")
        source = (path.parent / source_path).resolve()
        class_root = (path.parent / expected_root).resolve()
        try:
            source.relative_to(class_root)
        except ValueError as exc:
            raise ValueError(f"{role}.source must remain inside its class directory") from exc
        if not source.exists():
            raise ValueError(f"{role}.source does not exist: {source_text}")
        if icon_class == "brand":
            if len(source_path.parts) != 2:
                raise ValueError(f"{role}.source must be nested as brand/<file>.svg")
        if icon_class == "icon":
            if len(source_path.parts) != 3:
                raise ValueError(f"{role}.source must be nested as icons/<size>/<file>.svg")
            match = ICON_FILENAME_RE.fullmatch(source_path.name)
            if match is None:
                raise ValueError(
                    f"{role}.source filename must match icon-<name>-<size>-(regular|filled).svg "
                    "(lower kebab case)"
                )
            if source_path.parts[1] != match.group(1):
                raise ValueError(
                    f"{role}.source size folder must match the size in its filename"
                )
        allow_embedded_image_href = (role, source_text) in EMBEDDED_IMAGE_BRAND_EXCEPTIONS
        if allow_embedded_image_href and icon_class != "brand":
            raise ValueError(f"{role}.source embedded image exception must be a brand asset")
        crop_transparent_bounds = (role, source_text) in CROP_TRANSPARENT_BRAND_EXCEPTIONS
        if crop_transparent_bounds and icon_class != "brand":
            raise ValueError(f"{role}.source crop exception must be a brand asset")
        svg_text = source.read_text(encoding="utf-8")
        validate_svg_content(svg_text, f"{role}.source", allow_embedded_image_href)

        if "sourceRect" in raw:
            raise ValueError(f"{role}.sourceRect is not supported for SVG icon sources")
        if "bootstrapSourceRect" in raw:
            raise ValueError(f"{role}.bootstrapSourceRect is not supported for SVG icon sources")
        icons.append(
            IconSource(
                role=role,
                display_name=display_name,
                icon_class=icon_class,
                source=source,
                source_text=source_text,
                allow_embedded_image_href=allow_embedded_image_href,
                crop_transparent_bounds=crop_transparent_bounds,
            )
        )

    return Manifest(
        name=name,
        atlas_width=width,
        padding=padding,
        virtual_path=virtual_path,
        icons=icons,
    )


def _required_string(data: dict[str, Any], key: str) -> str:
    value = data.get(key)
    if not isinstance(value, str) or value == "":
        raise ValueError(f"missing string field: {key}")
    return value


def _required_int(data: dict[str, Any], key: str) -> int:
    value = data.get(key)
    if not isinstance(value, int):
        raise ValueError(f"missing integer field: {key}")
    return value


def pack_icons(manifest: Manifest) -> tuple[RgbaImage, list[PackedIcon]]:
    loaded: list[tuple[IconSource, RgbaImage]] = []
    for icon in manifest.icons:
        render_size = _render_source_size(icon)
        image = read_svg_rgba(
            icon.source,
            render_size.width,
            render_size.height,
            icon.allow_embedded_image_href,
        )
        if icon.crop_transparent_bounds:
            image = crop_transparent_bounds(image, icon.role)
        validate_icon_image(icon, image)
        if image.width > manifest.atlas_width:
            raise ValueError(f"{icon.role} is wider than atlas.width")
        loaded.append((icon, image))

    x = 0
    y = 0
    row_height = 0
    packed: list[PackedIcon] = []
    for icon, image in loaded:
        if x != 0 and x + image.width > manifest.atlas_width:
            x = 0
            y += row_height + manifest.padding
            row_height = 0
        if x + image.width > manifest.atlas_width:
            raise ValueError(f"{icon.role} cannot fit within atlas.width")
        packed.append(PackedIcon(icon, PixelRect(x=x, y=y, width=image.width, height=image.height)))
        x += image.width + manifest.padding
        row_height = max(row_height, image.height)

    atlas_height = y + row_height
    if atlas_height <= 0:
        raise ValueError("packed atlas is empty")

    pixels = bytearray(manifest.atlas_width * atlas_height * 4)
    for packed_icon, (_icon, image) in zip(packed, loaded, strict=True):
        rect = packed_icon.rect
        for row in range(image.height):
            dst = ((rect.y + row) * manifest.atlas_width + rect.x) * 4
            src = row * image.width * 4
            pixels[dst : dst + image.width * 4] = image.pixels[src : src + image.width * 4]

    return RgbaImage(width=manifest.atlas_width, height=atlas_height, pixels=bytes(pixels)), packed


def validate_icon_image(icon: IconSource, image: RgbaImage) -> None:
    declared_size = _declared_source_size(icon)
    expected_size = _render_source_size(icon)
    if icon.crop_transparent_bounds:
        if image.width <= 0 or image.height <= 0:
            raise ValueError(f"{icon.role} cropped source size must be positive")
        if image.width > expected_size.width or image.height > expected_size.height:
            raise ValueError(f"{icon.role} cropped source size exceeds rendered source size")
    elif image.width != expected_size.width or image.height != expected_size.height:
        raise ValueError(f"{icon.role} source size must match rendered source size")
    allowed_sizes = ALLOWED_SIZES_BY_CLASS[icon.icon_class]
    if declared_size not in allowed_sizes:
        sizes = ", ".join(str(size) for size in sorted(allowed_sizes))
        raise ValueError(
            f"{icon.role} class {icon.icon_class} does not allow size {declared_size}; "
            f"allowed sizes: {sizes}"
        )
    if icon.icon_class in ALPHA_REQUIRED_CLASSES:
        if not image.has_alpha_channel:
            raise ValueError(f"{icon.role} {icon.icon_class} icon must include alpha")
        alpha_values = image.pixels[3::4]
        if all(alpha == 255 for alpha in alpha_values):
            raise ValueError(f"{icon.role} {icon.icon_class} icon must include transparent pixels")


def crop_transparent_bounds(image: RgbaImage, role: str) -> RgbaImage:
    min_x = image.width
    min_y = image.height
    max_x = -1
    max_y = -1
    for y in range(image.height):
        for x in range(image.width):
            alpha = image.pixels[(y * image.width + x) * 4 + 3]
            if alpha == 0:
                continue
            min_x = min(min_x, x)
            min_y = min(min_y, y)
            max_x = max(max_x, x)
            max_y = max(max_y, y)
    if max_x < min_x or max_y < min_y:
        raise ValueError(f"{role} has no visible pixels after rasterization")

    width = max_x - min_x + 1
    height = max_y - min_y + 1
    pixels = bytearray(width * height * 4)
    for row in range(height):
        src = ((min_y + row) * image.width + min_x) * 4
        dst = row * width * 4
        pixels[dst : dst + width * 4] = image.pixels[src : src + width * 4]
    return RgbaImage(
        width=width,
        height=height,
        pixels=bytes(pixels),
        has_alpha_channel=image.has_alpha_channel,
    )


def _render_source_size(icon: IconSource) -> SvgDimensions:
    declared_size = _declared_source_size(icon)
    if icon.icon_class != "brand":
        return SvgDimensions(width=declared_size, height=declared_size)

    source_size = _svg_source_dimensions(icon.source)
    longest_edge = max(source_size.width, source_size.height)
    if longest_edge <= 0:
        raise ValueError(f"{icon.role}.source has invalid SVG dimensions")
    width = max(1, round(source_size.width * declared_size / longest_edge))
    height = max(1, round(source_size.height * declared_size / longest_edge))
    return SvgDimensions(width=width, height=height)


def _svg_source_dimensions(path: Path) -> SvgDimensions:
    try:
        root = ET.fromstring(path.read_text(encoding="utf-8"))
    except ET.ParseError as exc:
        raise ValueError(f"{path.as_posix()} is not well-formed XML: {exc}") from exc

    width = _parse_svg_length(root.get("width"))
    height = _parse_svg_length(root.get("height"))
    if width is not None and height is not None:
        return SvgDimensions(width=width, height=height)

    view_box = root.get("viewBox")
    if view_box is None:
        raise ValueError(f"{path.as_posix()} must provide width/height or viewBox")
    parts = view_box.replace(",", " ").split()
    if len(parts) != 4:
        raise ValueError(f"{path.as_posix()} has invalid viewBox")
    try:
        return SvgDimensions(width=round(float(parts[2])), height=round(float(parts[3])))
    except ValueError as exc:
        raise ValueError(f"{path.as_posix()} has non-numeric viewBox dimensions") from exc


def _parse_svg_length(value: str | None) -> int | None:
    if value is None:
        return None
    match = re.fullmatch(r"\s*([0-9]+(?:\.[0-9]+)?)\s*(?:px)?\s*", value)
    if match is None:
        return None
    return round(float(match.group(1)))


def _declared_source_size(icon: IconSource) -> int:
    name = Path(icon.source_text).name
    if icon.icon_class == "brand":
        match = BRAND_FILENAME_RE.fullmatch(name)
        if match is None:
            raise ValueError(
                f"{icon.role}.source filename must match brand-<name>-<size>.svg "
                "(lower kebab case)"
            )
        return int(match.group(1))
    match = ICON_FILENAME_RE.fullmatch(name)
    if match is None:
        raise ValueError(
            f"{icon.role}.source filename must match icon-<name>-<size>-(regular|filled).svg "
            "(lower kebab case)"
        )
    return int(match.group(1))


def render_role_header(manifest: Manifest) -> str:
    lines = [
        "#pragma once",
        "",
        "// Generated by tools/ui_icon_atlas/build_editor_icon_atlas.py.",
        "// Do not hand-edit; update resources/source/design/editor_icons.manifest.json instead.",
        "",
        "#include <array>",
        "#include <cstddef>",
        "#include <string_view>",
        "",
        "namespace duct::imgui_theme {",
        "",
        "enum class EditorIconRole {",
    ]
    lines.extend(f"    {icon.role}," for icon in manifest.icons)
    last = manifest.icons[-1].role
    lines.extend(
        [
            "};",
            "",
            "constexpr std::size_t kEditorIconRoleCount =",
            f"    static_cast<std::size_t>(EditorIconRole::{last}) + 1;",
            "",
            "struct EditorIconRoleInfo {",
            f"    EditorIconRole role = EditorIconRole::{manifest.icons[0].role};",
            "    std::string_view stableName;",
            "    std::string_view displayName;",
            "    std::string_view className;",
            "};",
            "",
            "inline constexpr std::array<EditorIconRoleInfo, kEditorIconRoleCount> "
            "kEditorIconRoles{{",
        ]
    )
    for icon in manifest.icons:
        lines.append(
            f'    {{EditorIconRole::{icon.role}, "{icon.role}", '
            f'"{_cpp_string(icon.display_name)}", "{icon.icon_class}"}},'
        )
    lines.extend(["}};", "", "} // namespace duct::imgui_theme", ""])
    return "\n".join(lines)


def render_manifest_header(manifest: Manifest, packed: list[PackedIcon]) -> str:
    lines = [
        "#pragma once",
        "",
        "// Generated by tools/ui_icon_atlas/build_editor_icon_atlas.py.",
        "// Do not hand-edit; update resources/source/design/editor_icons.manifest.json instead.",
        "",
        '#include "engine/ui/imgui_theme/generated/editor_icon_roles.generated.h"',
        '#include "engine/ui/ui_runtime/ui_icon_registry.h"',
        "",
        "#include <array>",
        "#include <string_view>",
        "",
        "namespace duct::ui_runtime {",
        "",
        "inline constexpr std::string_view kGeneratedEditorIconAtlasVirtualPath{",
        f'    "{_cpp_string(manifest.virtual_path)}"}};',
        "",
        "inline constexpr std::array<UiIconManifestEntry, imgui_theme::kEditorIconRoleCount>",
        "    kGeneratedEditorIconManifestEntries{{",
    ]
    for icon in packed:
        rect = icon.rect
        lines.append(
            "        "
            f"{{imgui_theme::EditorIconRole::{icon.source.role}, 0, "
            f"UiIconPixelRect{{{rect.x}, {rect.y}, {rect.width}, {rect.height}}}}},"
        )
    lines.extend(
        [
            "    }};",
            "",
            "[[nodiscard]] constexpr auto GeneratedEditorIconManifest() noexcept "
            "-> UiIconManifestDesc {",
            "    return UiIconManifestDesc{",
            "        .entries = kGeneratedEditorIconManifestEntries.data(),",
            "        .entryCount = kGeneratedEditorIconManifestEntries.size(),",
            "        .atlasCount = 1,",
            "    };",
            "}",
            "",
            "} // namespace duct::ui_runtime",
            "",
        ]
    )
    return "\n".join(lines)


def render_provenance(manifest: Manifest, atlas: RgbaImage, packed: list[PackedIcon]) -> str:
    atlas_hash = hashlib.sha256(_png_bytes(atlas)).hexdigest()
    lines = [
        "# Duct Editor Icons Provenance",
        "",
        "> Generated by `tools/ui_icon_atlas/build_editor_icon_atlas.py`.",
        "> Source of truth: `resources/source/design/editor_icons.manifest.json`.",
        "",
        f"- Atlas: `{manifest.name}`",
        f"- Size: `{atlas.width}x{atlas.height}`",
        f"- Icons: `{len(packed)}`",
        f"- Generated Atlas SHA-256: `{atlas_hash}`",
        "- Source format: SVG (rasterized by vendored resvg, see "
        "`tools/ui_icon_atlas/vendor/resvg/README.md`)",
        "",
        "## Role Mapping",
        "",
        "| Role | Display Name | Class | Source | Source Hash | Atlas Rect |",
        "| --- | --- | --- | --- | --- | --- |",
    ]
    root = Path.cwd()
    for icon in packed:
        try:
            source = icon.source.source.relative_to(root).as_posix()
        except ValueError:
            source = icon.source.source.as_posix()
        rect = icon.rect
        source_hash = hash_svg_source_for_provenance(icon.source.source)
        lines.append(
            f"| `{icon.source.role}` | {icon.source.display_name} | `{icon.source.icon_class}` | "
            f"`{source}` | `{source_hash}` | "
            f"`{rect.x},{rect.y},{rect.width},{rect.height}` |"
        )
    lines.append("")
    return "\n".join(lines)


def hash_svg_source_for_provenance(path: Path) -> str:
    data = path.read_bytes().replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    return hashlib.sha256(data).hexdigest()


def _png_bytes(image: RgbaImage) -> bytes:
    def chunk(kind: bytes, payload: bytes) -> bytes:
        crc = binascii.crc32(kind)
        crc = binascii.crc32(payload, crc) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + kind + payload + struct.pack(">I", crc)

    rows = bytearray()
    stride = image.width * 4
    for y in range(image.height):
        rows.append(0)
        rows.extend(image.pixels[y * stride : (y + 1) * stride])

    ihdr = struct.pack(">IIBBBBB", image.width, image.height, 8, 6, 0, 0, 0)
    payload = PNG_SIGNATURE + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
    return payload + chunk(b"IEND", b"")


def _cpp_string(value: str) -> str:
    return value.replace("\\", "\\\\").replace('"', '\\"')


def write_text(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(content, encoding="utf-8", newline="\n")


def assert_current(path: Path, expected: bytes) -> bool:
    return path.exists() and path.read_bytes() == expected


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--manifest",
        type=Path,
        default=Path("resources/source/design/editor_icons.manifest.json"),
    )
    parser.add_argument(
        "--output-atlas",
        type=Path,
        default=Path("resources/engine/ui/icons/duct_editor_icons.png"),
    )
    parser.add_argument(
        "--output-role-header",
        type=Path,
        default=Path("engine/ui/imgui_theme/generated/editor_icon_roles.generated.h"),
    )
    parser.add_argument(
        "--output-manifest-header",
        type=Path,
        default=Path("engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h"),
    )
    parser.add_argument(
        "--output-provenance",
        type=Path,
        default=Path("resources/engine/ui/icons/duct_editor_icons.provenance.md"),
    )
    parser.add_argument("--check", action="store_true", help="fail if generated outputs are stale")
    args = parser.parse_args(argv)

    manifest = load_manifest(args.manifest)
    atlas, packed = pack_icons(manifest)

    role_header = render_role_header(manifest)
    manifest_header = render_manifest_header(manifest, packed)
    provenance = render_provenance(manifest, atlas, packed)

    if args.check:
        stale: list[str] = []
        if not assert_current(args.output_role_header, role_header.encode("utf-8")):
            stale.append(args.output_role_header.as_posix())
        if not assert_current(args.output_manifest_header, manifest_header.encode("utf-8")):
            stale.append(args.output_manifest_header.as_posix())
        if not assert_current(args.output_provenance, provenance.encode("utf-8")):
            stale.append(args.output_provenance.as_posix())

        tmp_png = args.output_atlas.with_suffix(args.output_atlas.suffix + ".tmp-check")
        write_png_rgba(tmp_png, atlas)
        atlas_current = assert_current(args.output_atlas, tmp_png.read_bytes())
        tmp_png.unlink(missing_ok=True)
        if not atlas_current:
            stale.append(args.output_atlas.as_posix())

        if stale:
            print("stale generated icon atlas outputs:", file=sys.stderr)
            for path in stale:
                print(f"  {path}", file=sys.stderr)
            return 1
        return 0

    write_png_rgba(args.output_atlas, atlas)
    write_text(args.output_role_header, role_header)
    write_text(args.output_manifest_header, manifest_header)
    write_text(args.output_provenance, provenance)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))

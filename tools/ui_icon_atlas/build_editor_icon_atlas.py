#!/usr/bin/env python3
"""Build the editor icon atlas and generated C++ icon manifest headers."""

from __future__ import annotations

import argparse
import binascii
import hashlib
import json
import math
import os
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
REPOSITORY_ROOT = Path(os.path.realpath(Path(__file__).resolve().parents[2]))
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
class AtlasSource:
    name: str
    width: int
    padding: int
    virtual_path: str
    output_path: Path | None = None


@dataclass(frozen=True)
class IconVariant:
    atlas_index: int
    scale: float = 1.0
    raster_longest_edge: int | None = None


@dataclass(frozen=True)
class IconSource:
    role: str
    display_name: str
    icon_class: str
    source: Path
    source_text: str
    variants: tuple[IconVariant, ...] = (IconVariant(atlas_index=0),)
    allow_embedded_image_href: bool = False
    crop_transparent_bounds: bool = False


@dataclass(frozen=True)
class PackedIcon:
    source: IconSource
    rect: PixelRect
    variant: IconVariant = IconVariant(atlas_index=0)


@dataclass(frozen=True)
class Manifest:
    atlases: list[AtlasSource]
    icons: list[IconSource]

    @property
    def name(self) -> str:
        return self.atlases[0].name

    @property
    def atlas_width(self) -> int:
        return self.atlases[0].width

    @property
    def padding(self) -> int:
        return self.atlases[0].padding

    @property
    def virtual_path(self) -> str:
        return self.atlases[0].virtual_path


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
    if system == "Linux" and not os.access(binary, os.X_OK):
        raise RuntimeError(
            f"resvg binary is not executable at {binary}; "
            "the vendored Linux binary must be tracked with Git mode 100755"
        )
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
    version = data.get("version")
    if version not in (1, 2):
        raise ValueError("icon manifest version must be 1 or 2")

    raw_atlases: list[dict[str, Any]]
    if version == 1:
        atlas = data.get("atlas")
        if not isinstance(atlas, dict):
            raise ValueError("icon manifest requires atlas object")
        raw_atlases = [atlas]
    else:
        value = data.get("atlases")
        if not isinstance(value, list) or not value:
            raise ValueError("icon manifest v2 requires non-empty atlases array")
        if not all(isinstance(item, dict) for item in value):
            raise ValueError("atlas entries must be objects")
        raw_atlases = value

    atlases: list[AtlasSource] = []
    atlas_indices: dict[str, int] = {}
    for raw_atlas in raw_atlases:
        name = _required_string(raw_atlas, "name")
        if name in atlas_indices:
            raise ValueError(f"duplicate atlas name: {name}")
        width = _required_int(raw_atlas, "width")
        padding = _required_int(raw_atlas, "padding")
        virtual_path = _required_string(raw_atlas, "virtualPath")
        if width <= 0:
            raise ValueError(f"{name}.width must be positive")
        if padding < 0:
            raise ValueError(f"{name}.padding must be non-negative")
        if not virtual_path.startswith("/"):
            raise ValueError(f"{name}.virtualPath must be absolute within VFS")
        output_path: Path | None = None
        if version == 2:
            output_path = Path(_required_string(raw_atlas, "output"))
        atlas_indices[name] = len(atlases)
        atlases.append(
            AtlasSource(
                name=name,
                width=width,
                padding=padding,
                virtual_path=virtual_path,
                output_path=output_path,
            )
        )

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

        variants: list[IconVariant] = []
        if version == 1:
            variants.append(IconVariant(atlas_index=0))
        else:
            raw_variants = raw.get("variants")
            if raw_variants is None and "atlas" in raw:
                raw_variants = [{"atlas": raw.get("atlas"), "scale": 1}]
            if not isinstance(raw_variants, list) or not raw_variants:
                raise ValueError(f"{role} requires atlas or non-empty variants")
            seen_scales: set[float] = set()
            for raw_variant in raw_variants:
                if not isinstance(raw_variant, dict):
                    raise ValueError(f"{role}.variants entries must be objects")
                atlas_name = _required_string(raw_variant, "atlas")
                if atlas_name not in atlas_indices:
                    raise ValueError(f"{role}.variant references unknown atlas: {atlas_name}")
                scale_value = raw_variant.get("scale")
                if isinstance(scale_value, bool) or not isinstance(scale_value, (int, float)):
                    raise ValueError(f"{role}.variant scale must be numeric")
                scale = float(scale_value)
                if not math.isfinite(scale) or scale <= 0.0 or scale > 8.0:
                    raise ValueError(f"{role}.variant scale must be finite and in (0,8]")
                if scale in seen_scales:
                    raise ValueError(f"duplicate role+scale variant: {role}@{scale:g}x")
                seen_scales.add(scale)

                raster_longest_edge: int | None = None
                if "rasterLongestEdge" in raw_variant:
                    raster_longest_edge = _required_int(raw_variant, "rasterLongestEdge")
                    if raster_longest_edge <= 0:
                        raise ValueError(f"{role}.variant rasterLongestEdge must be positive")
                    if icon_class != "brand":
                        raise ValueError(
                            f"{role}.variant rasterLongestEdge is only valid for brand assets"
                        )
                variants.append(
                    IconVariant(
                        atlas_index=atlas_indices[atlas_name],
                        scale=scale,
                        raster_longest_edge=raster_longest_edge,
                    )
                )
            variants.sort(key=lambda item: item.scale)

        icons.append(
            IconSource(
                role=role,
                display_name=display_name,
                icon_class=icon_class,
                source=source,
                source_text=source_text,
                variants=tuple(variants),
                allow_embedded_image_href=allow_embedded_image_href,
                crop_transparent_bounds=crop_transparent_bounds,
            )
        )

    return Manifest(atlases=atlases, icons=icons)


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


def pack_atlases(manifest: Manifest) -> tuple[list[RgbaImage], list[PackedIcon]]:
    atlas_images: list[RgbaImage] = []
    all_packed: list[PackedIcon] = []
    for atlas_index, atlas in enumerate(manifest.atlases):
        loaded: list[tuple[IconSource, IconVariant, RgbaImage]] = []
        for icon in manifest.icons:
            for variant in icon.variants:
                if variant.atlas_index != atlas_index:
                    continue
                render_size = _render_source_size(icon, variant)
                image = read_svg_rgba(
                    icon.source,
                    render_size.width,
                    render_size.height,
                    icon.allow_embedded_image_href,
                )
                if icon.crop_transparent_bounds:
                    image = crop_transparent_bounds(image, icon.role)
                validate_icon_image(icon, image, variant)
                if image.width > atlas.width:
                    raise ValueError(f"{icon.role} is wider than {atlas.name}.width")
                loaded.append((icon, variant, image))

        if not loaded:
            raise ValueError(f"atlas has no assigned variants: {atlas.name}")

        x = 0
        y = 0
        row_height = 0
        packed_for_atlas: list[PackedIcon] = []
        for icon, variant, image in loaded:
            if x != 0 and x + image.width > atlas.width:
                x = 0
                y += row_height + atlas.padding
                row_height = 0
            if x + image.width > atlas.width:
                raise ValueError(f"{icon.role} cannot fit within {atlas.name}.width")
            packed_for_atlas.append(
                PackedIcon(
                    source=icon,
                    variant=variant,
                    rect=PixelRect(x=x, y=y, width=image.width, height=image.height),
                )
            )
            x += image.width + atlas.padding
            row_height = max(row_height, image.height)

        atlas_height = y + row_height
        if atlas_height <= 0:
            raise ValueError(f"packed atlas is empty: {atlas.name}")

        pixels = bytearray(atlas.width * atlas_height * 4)
        for packed_icon, (_icon, _variant, image) in zip(
            packed_for_atlas, loaded, strict=True
        ):
            rect = packed_icon.rect
            for row in range(image.height):
                dst = ((rect.y + row) * atlas.width + rect.x) * 4
                src = row * image.width * 4
                pixels[dst : dst + image.width * 4] = image.pixels[
                    src : src + image.width * 4
                ]

        atlas_images.append(
            RgbaImage(width=atlas.width, height=atlas_height, pixels=bytes(pixels))
        )
        all_packed.extend(packed_for_atlas)

    return atlas_images, all_packed


def pack_icons(manifest: Manifest) -> tuple[RgbaImage, list[PackedIcon]]:
    atlases, packed = pack_atlases(manifest)
    if len(atlases) != 1:
        raise ValueError("pack_icons requires a single-atlas manifest")
    return atlases[0], packed


def validate_icon_image(
    icon: IconSource, image: RgbaImage, variant: IconVariant | None = None
) -> None:
    declared_size = _declared_source_size(icon)
    expected_size = _render_source_size(icon, variant)
    if icon.crop_transparent_bounds:
        if image.width <= 0 or image.height <= 0:
            raise ValueError(f"{icon.role} cropped source size must be positive")
        if image.width > expected_size.width + 1 or image.height > expected_size.height + 1:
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


def _render_source_size(
    icon: IconSource, variant: IconVariant | None = None
) -> SvgDimensions:
    declared_size = _declared_source_size(icon)
    variant_scale = variant.scale if variant is not None else 1.0
    render_longest_edge = (
        variant.raster_longest_edge
        if variant is not None and variant.raster_longest_edge is not None
        else declared_size
    )
    if icon.icon_class != "brand":
        raster_size = max(1, round(declared_size * variant_scale))
        return SvgDimensions(width=raster_size, height=raster_size)

    source_size = _svg_source_dimensions(icon.source)
    longest_edge = max(source_size.width, source_size.height)
    if longest_edge <= 0:
        raise ValueError(f"{icon.role}.source has invalid SVG dimensions")
    width = max(1, round(source_size.width * render_longest_edge / longest_edge))
    height = max(1, round(source_size.height * render_longest_edge / longest_edge))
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


def render_role_header(manifest: Manifest, role_namespace: str = "duct::ui_theme") -> str:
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
        f"namespace {role_namespace} {{",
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
    lines.extend(["}};", "", f"}} // namespace {role_namespace}", ""])
    return "\n".join(lines)


def render_manifest_header(
    manifest: Manifest,
    atlases: list[RgbaImage],
    packed: list[PackedIcon],
    role_include: str = "engine/ui/ui_theme/generated/editor_icon_roles.generated.h",
    role_namespace: str = "duct::ui_theme",
) -> str:
    lines = [
        "#pragma once",
        "",
        "// Generated by tools/ui_icon_atlas/build_editor_icon_atlas.py.",
        "// Do not hand-edit; update resources/source/design/editor_icons.manifest.json instead.",
        "",
        f'#include "{role_include}"',
        '#include "engine/ui/ui_runtime/ui_icon_registry.h"',
        "",
        "#include <array>",
        "#include <cstdint>",
        "#include <string_view>",
        "",
        "namespace duct::ui_runtime {",
        "",
        "struct GeneratedEditorIconAtlasLayout {",
        "    std::string_view name;",
        "    std::string_view virtualPath;",
        "    std::uint32_t width = 0;",
        "    std::uint32_t height = 0;",
        "};",
        "",
        f"inline constexpr std::array<GeneratedEditorIconAtlasLayout, {len(atlases)}>",
        "    kGeneratedEditorIconAtlasLayouts{{",
    ]
    for source, image in zip(manifest.atlases, atlases, strict=True):
        lines.append(
            "        GeneratedEditorIconAtlasLayout{"
            f'"{_cpp_string(source.name)}", "{_cpp_string(source.virtual_path)}", '
            f"{image.width}, {image.height}}},"
        )
    lines.extend(
        [
        "    }};",
        "",
        f"inline constexpr std::array<IconManifestEntry, {len(packed)}>",
        "    kGeneratedEditorIconManifestEntries{{",
        ]
    )
    for icon in packed:
        rect = icon.rect
        lines.append(
            "        "
            f"{{::{role_namespace}::EditorIconRole::{icon.source.role}, "
            f"{icon.variant.atlas_index}, "
            f"IconPixelRect{{{rect.x}, {rect.y}, {rect.width}, {rect.height}}}, "
            f"{icon.variant.scale:.1f}F}},"
        )
    lines.extend(
        [
            "    }};",
            "",
            "[[nodiscard]] constexpr auto GeneratedEditorIconManifest() noexcept "
            "-> IconManifestDesc {",
            "    return IconManifestDesc{",
            "        .entries = kGeneratedEditorIconManifestEntries.data(),",
            "        .entryCount = kGeneratedEditorIconManifestEntries.size(),",
            "        .atlasCount = kGeneratedEditorIconAtlasLayouts.size(),",
            "    };",
            "}",
            "",
            "} // namespace duct::ui_runtime",
            "",
        ]
    )
    return "\n".join(lines)


def render_provenance(
    manifest: Manifest, atlases: list[RgbaImage], packed: list[PackedIcon]
) -> str:
    lines = [
        "# Duct Editor Icons Provenance",
        "",
        "> Generated by `tools/ui_icon_atlas/build_editor_icon_atlas.py`.",
        "> Source of truth: `resources/source/design/editor_icons.manifest.json`.",
        "",
        f"- Atlases: `{len(atlases)}`",
        f"- Semantic roles: `{len(manifest.icons)}`",
        f"- Packed variants: `{len(packed)}`",
        "- Source format: SVG (rasterized by vendored resvg, see "
        "`tools/ui_icon_atlas/vendor/resvg/README.md`)",
        "",
        "## Atlas Outputs",
        "",
        "| Atlas | Scale-independent Size | Generated Atlas SHA-256 |",
        "| --- | --- | --- |",
    ]
    for source, image in zip(manifest.atlases, atlases, strict=True):
        atlas_hash = hashlib.sha256(_png_bytes(image)).hexdigest()
        lines.append(
            f"| `{source.name}` | `{image.width}x{image.height}` | `{atlas_hash}` |"
        )
    lines.extend(
        [
        "",
        "## Role Mapping",
        "",
        "| Role | Scale | Atlas | Display Name | Class | Source | Source Hash | Atlas Rect |",
        "| --- | --- | --- | --- | --- | --- | --- | --- |",
        ]
    )
    for icon in packed:
        try:
            source = icon.source.source.relative_to(REPOSITORY_ROOT).as_posix()
        except ValueError:
            source = icon.source.source.as_posix()
        rect = icon.rect
        source_hash = hash_svg_source_for_provenance(icon.source.source)
        atlas_name = manifest.atlases[icon.variant.atlas_index].name
        lines.append(
            f"| `{icon.source.role}` | `{icon.variant.scale:g}x` | `{atlas_name}` | "
            f"{icon.source.display_name} | `{icon.source.icon_class}` | "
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


def matches_expected(path: Path, expected: bytes) -> bool:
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
        default=Path("engine/ui/ui_theme/generated/editor_icon_roles.generated.h"),
    )
    parser.add_argument(
        "--role-namespace",
        default="duct::ui_theme",
        help="C++ namespace for the generated role header",
    )
    parser.add_argument(
        "--role-include",
        default="engine/ui/ui_theme/generated/editor_icon_roles.generated.h",
        help="include path for the generated role header in the manifest header",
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
    atlases, packed = pack_atlases(manifest)
    output_paths = [source.output_path or args.output_atlas for source in manifest.atlases]

    role_header = render_role_header(manifest, args.role_namespace)
    manifest_header = render_manifest_header(
        manifest, atlases, packed, args.role_include, args.role_namespace
    )
    provenance = render_provenance(manifest, atlases, packed)

    if args.check:
        stale: list[str] = []
        if not matches_expected(args.output_role_header, role_header.encode("utf-8")):
            stale.append(args.output_role_header.as_posix())
        if not matches_expected(args.output_manifest_header, manifest_header.encode("utf-8")):
            stale.append(args.output_manifest_header.as_posix())
        if not matches_expected(args.output_provenance, provenance.encode("utf-8")):
            stale.append(args.output_provenance.as_posix())

        for output_path, atlas in zip(output_paths, atlases, strict=True):
            if not matches_expected(output_path, _png_bytes(atlas)):
                stale.append(output_path.as_posix())

        if stale:
            print("stale generated icon atlas outputs:", file=sys.stderr)
            for path in stale:
                print(f"  {path}", file=sys.stderr)
            return 1
        return 0

    for output_path, atlas in zip(output_paths, atlases, strict=True):
        write_png_rgba(output_path, atlas)
    write_text(args.output_role_header, role_header)
    write_text(args.output_manifest_header, manifest_header)
    write_text(args.output_provenance, provenance)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))

# Editor UI Icon Sources

This directory is the source side of the editor raster icon pipeline. Runtime files under
`resources/engine/ui/icons/` are generated outputs and must not be hand-edited.

## Layout

- `toolbar/`: transparent glyphs for toolbars, buttons, and compact commands.
- `status/`: transparent warning, error, success, and info symbols.
- `asset/`: Asset Browser and project/file/resource tile icons.
- `brand/`: Duct logo and app/brand icons.
- `illustration/`: empty-state or document illustrations; these do not enter the runtime editor
  icon atlas unless a future manifest explicitly allows that use.

## Naming

Source PNGs use `<role>_<size>.png`, where `role` is lower snake case and `size` is the square pixel
dimension. The generator rejects source paths that escape the declared class directory and rejects
filenames that do not use lower snake case. Examples:

```text
toolbar/select_32.png
status/warning_32.png
asset/folder_128.png
brand/duct_logo_256.png
```

Manifest roles remain stable PascalCase semantic names such as `OpenFolder` or `DuctLogo`. Do not
name roles after atlas coordinates, colors, or temporary UI placement.

## Size And Alpha Rules

- `toolbar`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `status`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `asset`: `128x128`, transparent outside the artwork.
- `brand`: `128x128`, `256x256`, or `512x512`; a brand icon may include a designed background.
- `illustration`: `256x256` or `512x512`; not part of the runtime icon atlas by default.

All PNGs are sRGB, straight alpha. Do not bake hover, selected, disabled, black, white, or
checkerboard backgrounds into toolbar/status icons; those states are owned by theme and widgets.

## Manifest And Generation

Register runtime icons in `editor_icons.manifest.json` with:

- `role`: stable PascalCase semantic role.
- `displayName`: non-empty human-readable label.
- `class`: one of `toolbar`, `status`, `asset`, `brand`, or `illustration`.
- `source`: relative path under the matching class directory.

Generate runtime outputs with:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

The generator writes:

- `resources/engine/ui/icons/duct_editor_icons.png`
- `engine/ui/imgui_theme/generated/editor_icon_roles.generated.h`
- `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
- `resources/engine/ui/icons/duct_editor_icons.provenance.md`

## Provenance

`duct_editor_icons.provenance.md` records every source PNG SHA-256 hash and the generated atlas
SHA-256 hash. The current initial `brand/` and `asset/` PNGs were intentionally extracted once from
the previously checked-in bootstrap atlas `resources/engine/ui/icons/duct_editor_icons.png` so that
production manifest entries no longer depend on whole-atlas `sourceRect` coordinates.

`sourceRect` is reserved only for explicitly marked bootstrap/legacy migration entries and is not
allowed for production icon roles.

## Review Rules

- Review source PNGs and manifest changes together.
- Reject production manifest entries that point at `resources/engine/ui/icons/*.png`.
- Reject source files whose class directory, declared class, filename size, or image dimensions do
  not agree.
- Reject source paths that escape the declared class directory through `..` or an absolute path.
- Reject toolbar/status icons without real transparency.
- Accept generated runtime atlas/header/provenance changes only when produced by
  `tools/ui_icon_atlas/build_editor_icon_atlas.py`.

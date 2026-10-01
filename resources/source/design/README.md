# Duct Editor Icon & Brand Asset Sources

> Full standard (sizing grid, stroke, color, naming rationale): see
> [`docs/engineering/ui-icon-asset-standards.md`](../../../docs/engineering/ui-icon-asset-standards.md).
> This file only documents the mechanics of this directory.

This directory primarily owns the editor icon pipeline. Icon/brand source format is **SVG only**.
The separate `startup/` subtree owns the Editor startup clean-plate raster master and is governed by
`resources/engine/startup/editor/editor_startup_assets.json`, not the icon manifest. Runtime files
under `resources/engine/ui/icons/` and `resources/engine/startup/editor/` are generated outputs and
must not be hand-edited.

## Layout

```text
resources/source/design/
  editor_icons.manifest.json
  brand/
    brand-duct-mark-256.svg
  icons/
    16/
    20/
    24/
    32/
    48/
  startup/
    download1.jpg
    editor_startup_background_master.png
```

- `brand/`: Duct logo / mark / wordmark / lockup source assets. May use hardcoded
  brand color and a designed background.
- `icons/<size>/`: functional UI icon sources, one folder per nominal pixel
  size. Transparent background, `regular`/`filled` style only.
- `startup/`: opaque 3200 x 1800 sRGB clean-plate master for the independent native startup
  presentation. It is not packed into the icon atlas. `download1.jpg` (2752 x 1536,
  SHA-256 `ecc6826aa1eb213d0a91320edfef6e936aba008faab2ebe1872bfcec0b2a988e`) is the original
  logical source of that master, recovered from the deleted startup handoff probe lab.

Only two `class` values exist in the manifest: `brand` and `icon`. There is no
more per-consumer taxonomy (toolbar/status/asset/panels/etc.); that
categorization is now carried purely by `role` and `displayName`, not by
directory.

## Naming

- Brand: `brand-<name>-<size>.svg`, e.g. `brand-duct-mark-256.svg`.
- Icon: `icon-<name>-<size>-<style>.svg`, where `<style>` is `regular` or
  `filled`, e.g. `icon-open-project-24-filled.svg`. The file must live directly
  under `icons/<size>/` matching the size in its filename.

Manifest `role` stays stable PascalCase (e.g. `DuctLogo`, `OpenProject`) and is
never derived from the filename.

## Size And Alpha Rules

| Class | Allowed sizes | Alpha |
|-------|---------------|-------|
| `brand` | 24, 32, 48, 128, 256, 512 | optional; may have an opaque designed background |
| `icon` | 16, 20, 24, 32, 48 | required; must contain transparent pixels |

`icon` sources use neutral white `#FFFFFF` stroke/fill. The runtime tints the
rasterized glyph per-draw (see `DrawIcon` / `TextColor` in
`engine/ui/dgui/dgui_draw.cpp`). Workspace identity illustrations (`Scene`,
`Materials`, `Animation`, `Profiler`) keep authored color. The Debug Run mark
keeps signal green `#57D879`.

## Source Format — SVG

The generator rasterizes each SVG to an in-memory RGBA buffer at the declared
nominal size using a vendored `resvg` CLI binary, then packs the rasters into a
single flat atlas PNG. Pinned version, SHA-256 checksums, and rationale are in
`tools/ui_icon_atlas/vendor/resvg/README.md`.

## SVG Content Rules

1. SVG sources must use only static shapes, paths, and gradients — no
   `<script>`, animation, or embedded raster images.
2. The generator rejects SVGs containing `<script>` elements.
3. The generator rejects SVGs with external, local-file, relative-file, or
   embedded `data:` image references.

## Manifest And Generation

Register runtime icons in `editor_icons.manifest.json` with:

- `role`: stable PascalCase semantic role.
- `displayName`: non-empty human-readable label.
- `class`: `brand` or `icon`.
- `source`: relative path under `brand/` or `icons/<size>/`, ending in `.svg`.

Generate runtime outputs with:

```powershell
python tools\ui_icon_atlas\build_editor_icon_atlas.py
python tools\ui_icon_atlas\build_editor_icon_atlas.py --check
```

The generator writes:

- `resources/engine/ui/icons/duct_editor_icons.png`
- `engine/ui/ui_theme/generated/editor_icon_roles.generated.h`
- `engine/ui/ui_runtime/generated/editor_icon_manifest.generated.h`
- `resources/engine/ui/icons/duct_editor_icons.provenance.md`

## Provenance

`duct_editor_icons.provenance.md` records every source SVG SHA-256 hash and the
generated atlas SHA-256 hash. Determinism depends on the pinned resvg version
producing identical raster output across runs.

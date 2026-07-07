# Editor UI Icon Sources

This directory is the source side of the editor icon pipeline. Source format is
**SVG only**. Runtime files under `resources/engine/ui/icons/` are generated
outputs and must not be hand-edited.

## Layout

- `toolbar/`: transparent glyphs for toolbars, buttons, and compact commands.
- `status/`: transparent warning, error, success, and info symbols.
- `asset/`: Asset Browser and project/file/resource tile icons.
- `brand/`: Duct logo and app/brand icons.
- `illustration/`: empty-state or document illustrations; these do not enter the
  runtime editor icon atlas unless a future manifest explicitly allows that use.
- `project_manager/`: Project Manager actions (new/open/import/scan/recent/pin).
- `editor/`: editor tools and commands (select/translate/rotate/scale/play/pause/save/undo/redo).
- `panels/`: panel identity icons (hierarchy/inspector/viewport/console/etc.).
- `filetypes/`: asset type identity icons (scene/material/texture/mesh/script/prefab/shader).

## Source Format — SVG

All source icons are SVG files. The generator rasterizes each SVG to an
in-memory RGBA buffer at the declared nominal size, then packs the rasters into
a single flat atlas PNG. The output contract (atlas PNG + generated headers) is
unchanged from the previous PNG-source pipeline; only the source format and the
generator's source-reading step changed.

### Rasterizer

The generator uses a vendored `resvg` CLI binary to rasterize SVGs. The pinned
version, SHA-256 checksums, and selection rationale are recorded in
`tools/ui_icon_atlas/vendor/resvg/README.md`. The binary is invoked as a local
subprocess; no network fetch happens at build time.

- **resvg version**: v0.47.0
- **License**: Apache License 2.0
- **Selection rationale**: deterministic output (no system Cairo/Pango
  dependency), self-contained binary, embedded raster `<image>` support for the
  passthrough bridge, no build-time network fetch.

Do not add a second SVG rasterizer (e.g., `cairosvg` pip dependency). Exactly
one rasterizer is vendored; if it must be replaced, remove resvg and record the
new choice here and in `tools/ui_icon_atlas/vendor/resvg/README.md`.

## Naming

Source SVGs use `<role>_<size>.svg`, where `role` is lower snake case and `size`
is the nominal rasterization size (the square pixel dimension the SVG is
rasterized at). The generator rejects source paths that escape the declared
class directory and rejects filenames that do not use lower snake case. The
declared size is validated against the rasterized output dimensions. Examples:

```text
toolbar/select_32.svg
status/warning_32.svg
asset/folder_128.svg
brand/duct_logo_256.svg
project_manager/new_project_32.svg
editor/translate_32.svg
panels/inspector_32.svg
filetypes/material_128.svg
```

Manifest roles remain stable PascalCase semantic names such as `OpenFolder` or
`DuctLogo`. Do not name roles after atlas coordinates, colors, or temporary UI
placement.

## Size And Alpha Rules

- `toolbar`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `status`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `project_manager`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `editor`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `panels`: `32x32` or `64x64`, must include an alpha channel and transparent pixels.
- `asset`: `128x128`, transparent outside the artwork.
- `filetypes`: `128x128`, transparent outside the artwork.
- `brand`: `128x128`, `256x256`, or `512x512`; a brand icon may include a designed background.
- `illustration`: `256x256` or `512x512`; not part of the runtime icon atlas by default.

All rasters are sRGB, straight alpha. Do not bake hover, selected, disabled,
black, white, or checkerboard backgrounds into toolbar/status/project_manager/
editor/panels icons; those states are owned by theme and widgets.

## SVG Content Rules

1. SVG sources must use only static shapes/paths/gradients/embedded raster
   `<image>` elements — no `<script>`, no animation.
2. The generator rejects SVGs containing `<script>` elements.
3. The generator rejects SVGs with non-local `href` references (`http://`,
   `https://`, `ftp://`). Local relative references and embedded `data:` URIs
   are allowed.
4. A Step-1 passthrough SVG that wraps a raster `<image>` (embedded as a base64
   `data:` URI) is an acceptable interim source for the original 12 roles. A
   bare `.png` file is not a valid source.

## Passthrough Bridge (Step-1)

The 12 pre-migration roles (`DuctLogo`, `NewFile`, `OpenFolder`, `History`,
`SearchFolder`, `ImportFolder`, `Tiles`, `AssetCubes`, `DocumentList`,
`Settings`, `Pin`, `DuplicateFile`) were migrated from PNG to SVG by wrapping
each original PNG in a self-contained passthrough SVG with the PNG embedded as a
base64 `data:` URI inside an `<image>` element. This makes the source format
uniformly SVG without requiring new vector art before the pipeline cutover.

These passthrough SVGs are interim. Replacing one with a true hand-authored
vector SVG requires no pipeline or generator change — a passthrough SVG and a
hand-drawn SVG are both just "an .svg source file" to the generator. When a
role is redrawn, replace its passthrough SVG in place; do not keep both.

## Manifest And Generation

Register runtime icons in `editor_icons.manifest.json` with:

- `role`: stable PascalCase semantic role.
- `displayName`: non-empty human-readable label.
- `class`: one of `toolbar`, `status`, `asset`, `brand`, `illustration`,
  `project_manager`, `editor`, `panels`, or `filetypes`.
- `source`: relative path under the matching class directory, ending in `.svg`.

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

`duct_editor_icons.provenance.md` records every source SVG SHA-256 hash and the
generated atlas SHA-256 hash, plus the source format and rasterizer provenance.
Determinism depends on the pinned resvg version producing identical raster
output for identical SVG input; pin that version for the same reason atlas bytes
were hashed before.

`sourceRect` is reserved only for explicitly marked bootstrap/legacy migration
entries and is not allowed for production icon roles.

## Review Rules

- Review source SVGs and manifest changes together.
- Reject production manifest entries that point at `resources/engine/ui/icons/*.png`.
- Reject manifest entries whose `source` ends in `.png` — only `.svg` is valid.
- Reject source files whose class directory, declared class, filename size, or
  rasterized dimensions do not agree.
- Reject source paths that escape the declared class directory through `..` or
  an absolute path.
- Reject SVGs containing `<script>` or non-local `href` references.
- Reject toolbar/status/project_manager/editor/panels icons without real
  transparency.
- Accept generated runtime atlas/header/provenance changes only when produced by
  `tools/ui_icon_atlas/build_editor_icon_atlas.py`.

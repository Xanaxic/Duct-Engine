# Vendored resvg SVG Rasterizer

This directory contains the pinned resvg CLI binary used by
`tools/ui_icon_atlas/build_editor_icon_atlas.py` to rasterize SVG icon sources
into RGBA pixels for the editor icon atlas.

## Pinned Version

- **resvg**: v0.47.0
- **Released**: 2026-02-10
- **Upstream**: <https://github.com/linebender/resvg>
- **License**: Apache License 2.0 (see `LICENSE` below)

## Binaries

| Platform | Path | SHA-256 |
| --- | --- | --- |
| Windows x86_64 | `win64/resvg.exe` | `433a7c744cff561ed64fcf73c7c04e239d7a07ae5f0aadbf1ba8471d63707402` |
| Linux x86_64 | `linux-x86_64/resvg` | `a53a45eafcaf3c04ceefc0c150c3d10fdf582d143d1ca5e4a7a64e661c55f02e` |

## Selection Rationale

resvg was chosen over `cairosvg` (pip) for the following reasons:

1. **Deterministic output** — resvg does not depend on system Cairo/Pango, so
   identical SVG input produces identical raster output across machines and
   platforms. This preserves the generator's existing determinism contract
   (atlas SHA-256 stability).
2. **No system dependency** — the vendored binary is self-contained; no system
   libraries need to be installed on the build machine.
3. **Embedded raster `<image>` support** — needed for the Step-1 passthrough
   SVG bridge that wraps existing PNG sources during the migration period.
4. **No network fetch at build time** — the binary is committed to the repo;
   the generator invokes it as a local subprocess.

## Invocation

The generator resolves the platform-specific binary path via `platform.system()`
and invokes it as a subprocess:

```text
resvg -w <size> -h <size> <input.svg> <output.png>
```

The output PNG is then read by the existing `read_png_rgba` decoder to obtain
the RGBA pixel buffer fed into the packer.

## Upgrade Procedure

To upgrade resvg to a newer version:

1. Download the new `resvg-win64.zip` and `resvg-linux-x86_64.tar.gz` from the
   [releases page](https://github.com/linebender/resvg/releases).
2. Extract and replace `win64/resvg.exe` and `linux-x86_64/resvg`.
3. Recompute SHA-256 checksums and update the table above.
4. Re-run `python tools/ui_icon_atlas/build_editor_icon_atlas.py` to regenerate
   the atlas. The new atlas SHA-256 should be recorded in the provenance file
   and reviewed.

## LICENSE

resvg is licensed under the Apache License 2.0. See the upstream license file
at <https://github.com/linebender/resvg/blob/v0.47.0/LICENSE>.

```
Copyright 2017 The resvg Contributors

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
```

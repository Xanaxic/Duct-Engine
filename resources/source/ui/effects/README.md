# UI Effect Source Assets

These files are source UI effect atlases for the editor DGUI runtime. Runtime copies live
under `resources/engine/ui/effects/` so the `/engine` VFS mount can resolve them.

## Provenance

| File | Source / generation | Dimensions | Format | License | SHA256 |
|---|---|---:|---|---|---|
| `duct_noise_atlas.png` | Duct-owned procedural DGUI noise atlas, generated for DGUI Foundation Batch 9. No standalone generator script is currently checked in. | 8x8 | PNG, decoded as RGBA8 by `duct_imgui_backend` | Duct Engine project-owned; no third-party source | `58DFF29CE6ADA47ABB19209359F721036C69975A4AC3F88877FF670CB511D64E` |
| `duct_shadow_atlas.png` | Duct-owned procedural DGUI shadow atlas, generated for DGUI Foundation Batch 9. No standalone generator script is currently checked in. | 32x32 | PNG, decoded as RGBA8 by `duct_imgui_backend` | Duct Engine project-owned; no third-party source | `A43C5B87CCBD38B24F3247B97BD1681EE83E7C3683EF7C2958CC2B174DAB8550` |

## Runtime Sync Rule

The matching files in `resources/engine/ui/effects/` must remain byte-identical to these source
copies. When replacing an atlas, update the source copy first, copy the exact bytes to the runtime
directory, recompute SHA256 for both READMEs, and verify the source/runtime hashes match.

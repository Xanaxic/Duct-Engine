# UI Effect Runtime Assets

These are the runtime `/engine` VFS copies of the editor UI effect atlases. Keep them
byte-identical to `resources/source/ui/effects/`.

## Provenance

| File | Source / generation | Dimensions | Format | License | SHA256 |
|---|---|---:|---|---|---|
| `duct_noise_atlas.png` | Duct-owned procedural DGUI noise atlas, generated for DGUI Foundation Batch 9. No standalone generator script is currently checked in. | 8x8 | PNG, decoded as RGBA8 by `duct_imgui_backend` | Duct Engine project-owned; no third-party source | `58DFF29CE6ADA47ABB19209359F721036C69975A4AC3F88877FF670CB511D64E` |
| `duct_shadow_atlas.png` | Duct-owned procedural DGUI shadow atlas, generated for DGUI Foundation Batch 9. No standalone generator script is currently checked in. | 32x32 | PNG, decoded as RGBA8 by `duct_imgui_backend` | Duct Engine project-owned; no third-party source | `A43C5B87CCBD38B24F3247B97BD1681EE83E7C3683EF7C2958CC2B174DAB8550` |

## Source Sync Rule

The matching files in `resources/source/ui/effects/` are the source ledger copies. Runtime files
must be copied byte-for-byte from source, not edited independently. When replacing an atlas,
update both READMEs with the new SHA256 and verify each source/runtime pair has the same hash.

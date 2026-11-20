# Lightmap receiver import fixture

Both files are DMSH v3 outputs from `duct_asset_importer` for the same authored receiver.
The visible 2 m square and its UV0/UV1 are unchanged. Reimport changes only UV1 on a
subpixel triangle outside the camera. The GPU test writes both outputs in succession to
the same VFS locator and mounts the corresponding manifest identity without releasing the
old CPU mesh or the lightmap atlas. This exercises a content-generation change, not a path-change heuristic.

| Mesh | ArtifactId |
|---|---|
| `receiver-bound.ductmesh` | `8c5d5ab9-0d61-8010-9b01-387d17c2e7f6` |
| `receiver-reimport.ductmesh` | `6e602518-1954-825a-8fc0-0927a90be1db` |

AssetId: `d4946167-c377-488d-9ef3-291fb47e092d`.

# Engine Built-In Resources

These resources are mounted at `/engine` by `duct_application`.

## Startup bootstrap loose bundle

`startup/editor/` is deliberately resolved as a physical bootstrap loose bundle before
Application mounts `/engine`. It contains the Editor startup presentation's 1x/2x/4x backgrounds,
private font copies, licenses, provenance, and the versioned asset manifest. The bundle is validated
by `tools/startup_assets/check_editor_startup_assets.py`; it is repo-run complete but this repository
does not yet implement install/package staging. It must not be hidden inside a VFS archive that is
unavailable during bootstrap.

## `brdf_lut.ducttex`

- Generated with:

```powershell
python tools\generate_brdf_lut.py `
  --output resources\engine\brdf_lut.ducttex `
  --size 256 `
  --samples 256 `
  --metadata-output resources\engine\brdf_lut.ducttex.meta.json
```

The generated `.ducttex` is a 256x256 `R16G16_SFloat` split-sum GGX BRDF LUT.
`brdf_lut.ducttex.meta.json` records the tool version, parameters, and output SHA-256.

## `kiara_1_dawn.ductenv`

- Source: Poly Haven `Kiara 1 Dawn`, downloaded as `kiara_1_dawn_4k.hdr` (4096×2048).
- Source URL: `https://polyhaven.com/a/kiara_1_dawn`
- Download URL: `https://dl.polyhaven.org/file/ph-assets/HDRIs/hdr/4k/kiara_1_dawn_4k.hdr`
- License: CC0, per Poly Haven asset page.
- Generated with:

```powershell
python tools\generate_ductenv_from_hdr.py `
  --input build\verification\HDR\source\kiara_1_dawn_4k.hdr `
  --output resources\engine\kiara_1_dawn.ductenv `
  --env-size 1024 `
  --irradiance-size 32 `
  --prefilter-size 256 `
  --irradiance-samples 128 `
  --prefilter-samples 64 `
  --metadata-output resources\engine\kiara_1_dawn.ductenv.meta.json `
  --source-url https://polyhaven.com/a/kiara_1_dawn `
  --source-license CC0
```

The generated `.ductenv` contains RGBA16F cubemap payloads for skybox, diffuse irradiance, and
GGX-prefiltered specular lookup. Cube blobs are face-major (`+X, -X, +Y, -Y, +Z, -Z`), with each face
storing its complete mip chain. `kiara_1_dawn.ductenv.meta.json` records the baker version, input,
input SHA-256, source URL/license, parameters, and output SHA-256.

The 1024px sky cubemap preserves background detail from the 4K source. Diffuse irradiance (32px)
and GGX prefilter (256px) sizes and sample counts stay fixed. The environment identity and format
are unchanged; the baked resource is about 68 MiB. The sample comparison uses a 60° vertical
camera FOV to avoid the previous 30° telephoto magnification; sky projection still follows the
same camera as the model.

## Preview sample resources

`scene_preview.ductmesh`, `scene_preview_0.ducttex`, and `scene_preview_0.ductmat` are
checked-in engine built-ins used by the built-in `scene` mode. Application registers them under
`/engine`; `tests/shared/rendering/preview_sample_scene.h` loads them through `ResourceRegistry`.
The product scene path must not write or mount temporary sample assets at runtime.

Each file has a minimal provenance sidecar (`*.meta.json`) recording the output SHA-256, the format
version read from the file header, the mesh baker recipe (or historical texture/material provenance),
and its current consumers.

The existing `duct_generate_editor_box` baker also regenerates the preview triangle, preserving its original geometry.
The checked-in preview mesh uses the current `ductmesh.v3` geometry schema. The preview material
uses the current `ductmat.v5` writer output and stores its base-color texture reference as
`scene_renderer::kPreviewTextureAssetId`.

The preview sample does not create a default `EnvironmentComponent` and is not the IBL validation
path. `ScenePreviewRenderPath` still supports environment lighting when the ECS world explicitly
provides an active environment; in that case it resolves the environment and BRDF LUT through the
registered `/engine` assets.

## Editor Box resources

`editor_box.ductmesh` and `editor_box.ductmat` are checked-in engine built-ins used by Editor
Create/Box placement. Application registers them under `/engine` with
`scene_renderer::kEditorBoxMeshAssetId` / `kEditorBoxMaterialAssetId`. The mesh is a unit cube
`[-0.5, 0.5]^3` in the current `ductmesh.v3` schema. The material is untextured StandardPBR.

These files are the outputs of the checked-in procedural built-in baker. Their sidecars record the
baker contract, format version, procedural inputs, and output hash. Regenerate with:

```powershell
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target duct_generate_editor_box
.\build\debug-msvc-ninja\duct_generate_editor_box.exe resources\engine
```

The same baker generates `preview_sphere.ductmesh`: a radius-0.5 UV sphere with 32×16 segments,
normals, tangents, UVs and one submesh, registered as `scene_renderer::kPreviewSphereMeshAssetId`
at `/engine/preview_sphere.ductmesh` for material thumbnails.

Source gap: no commit-time check regenerates the baker output and compares it with the checked-in
binaries, so the sidecar hashes are the only reference for the current bytes. Reproduction depends
on the canonical local build tree above; the gap is recorded here instead of hand-editing the
outputs.

Missing or corrupt built-in data must fail resource loading explicitly; preview and test code must
not synthesize replacement assets or environments. Real-content IBL validation lives in the
DamagedHelmet GPU E2E path.

Texture resources use DTEX v2 (28-byte header with mip count); material resources use DMAT v5 / schema 3. The historical preview texture retains its source mip 0; imported textures contain a full mip chain.

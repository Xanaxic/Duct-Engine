# Engine Built-In Resources

These resources are mounted at `/engine` by `duct_application`.

## Startup bootstrap loose bundle

`startup/editor/` is deliberately resolved as a physical bootstrap loose bundle before
Application mounts `/engine`. It contains the Editor startup presentation's 1x/2x/4x backgrounds,
private font copies, licenses, provenance, and the versioned asset manifest. The bundle is validated
by `tools/startup_assets/check_editor_startup_assets.py`; it is repo-run complete but this repository
does not yet implement install/package staging. It must not be hidden inside a VFS archive that is
unavailable during bootstrap.

## `brdf_lut.ducttexture`

- Generated with:

```powershell
python tools\generate_brdf_lut.py `
  --output resources\engine\brdf_lut.ducttexture `
  --size 256 `
  --samples 256 `
  --metadata-output resources\engine\brdf_lut.ducttexture.meta.json
```

The generated `.ducttexture` is a 256x256 `R16G16_SFloat` split-sum GGX BRDF LUT.
`brdf_lut.ducttexture.meta.json` records the tool version, parameters, and output SHA-256.

## `kiara_1_dawn.ductenv`

- Source: Poly Haven `Kiara 1 Dawn`, downloaded as `kiara_1_dawn_1k.hdr`.
- Source URL: `https://polyhaven.com/a/kiara_1_dawn`
- Download URL: `https://dl.polyhaven.org/file/ph-assets/HDRIs/hdr/1k/kiara_1_dawn_1k.hdr`
- License: CC0, per Poly Haven asset page.
- Generated with:

```powershell
python tools\generate_ductenv_from_hdr.py `
  --input build\tmp-demo\polyhaven\kiara_1_dawn_1k.hdr `
  --output resources\engine\kiara_1_dawn.ductenv `
  --env-size 512 `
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

## Preview sample resources

`scene_preview.ductmesh`, `scene_preview_0.ducttexture`, and `scene_preview_0.ductmaterial` are
checked-in engine built-ins used by runtime `scene` mode. Application registers them under `/engine`;
`ScenePreviewRenderPath` loads them through `ResourceRegistry` and must not write or mount temporary
sample assets at runtime.

The checked-in preview mesh uses the current `ductmesh.v2` geometry schema. The preview material
uses the current `ductmaterial.v3` writer output and stores its base-color texture reference as
`scene_renderer::kPreviewTextureAssetId`.

The preview sample does not create a default `EnvironmentComponent` and is not the IBL validation
path. `ScenePreviewRenderPath` still supports environment lighting when the ECS world explicitly
provides an active environment; in that case it resolves the environment and BRDF LUT through the
registered `/engine` assets.

Missing or corrupt built-in data must fail resource loading explicitly; preview and test code must
not synthesize replacement assets or environments. Real-content IBL validation lives in the
DamagedHelmet GPU E2E path.

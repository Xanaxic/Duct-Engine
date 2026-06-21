# Engine Built-In Resources

These resources are mounted at `/engine` by `duct_application`.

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
  --prefilter-size 256
```

The generated `.ductenv` contains RGBA16F cubemap payloads for skybox, diffuse irradiance, and
prefiltered specular lookup. Cube blobs are face-major (`+X, -X, +Y, -Y, +Z, -Z`), with each face
storing its complete mip chain. Missing or corrupt data must fail resource loading explicitly;
preview code must not synthesize a replacement environment.

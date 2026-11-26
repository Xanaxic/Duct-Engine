# RHI shader fixtures

`empty_compute.comp.hlsl` has no resources or push constants. The resource-contract test uses it
with an empty pipeline layout, then switches through a different root signature and back. Dispatch
must remain valid without a bind-group or push-constant call establishing the empty signature.

The checked-in DXIL and SPIR-V were built with the pinned vcpkg DXC `1.9.2602.24`, commit `d355aa836`:

```powershell
$dxc = './build/debug/vcpkg_installed/x64-windows/tools/directx-dxc/dxc.exe'
& $dxc -T cs_6_0 -E main -HV 2021 -O3 -WX tests/data/rhi/empty_compute.comp.hlsl -Fo tests/data/rhi/empty_compute.comp.dxil
& $dxc -T cs_6_0 -E main -HV 2021 -O3 -WX -spirv '-fspv-target-env=vulkan1.3' tests/data/rhi/empty_compute.comp.hlsl -Fo tests/data/rhi/empty_compute.comp.spv
```

Validate SPIR-V with `spirv-val --target-env vulkan1.3` and inspect DXIL with `dxc -dumpbin`.
Both backends run the native test with Required validation. The BC sampling fixtures in this
directory continue to exercise the existing sampled-image paths.

`csm_filter.comp.hlsl` and `csm_filter.comp.glsl` invoke the shared Forward CSM code
on an asymmetric native depth texture. The readback checks GatherRed/textureGather lane
order, subtexel weights, receiver-plane bias, and cascade blending on each backend.
Rebuild the fixtures from the repository root:

```powershell
& $dxc -T cs_6_0 -E main -Zpr tests/data/rhi/csm_filter.comp.hlsl -Fo tests/data/rhi/csm_filter.comp.dxil
glslangValidator -V -S comp tests/data/rhi/csm_filter.comp.glsl -o tests/data/rhi/csm_filter.comp.spv
spirv-val tests/data/rhi/csm_filter.comp.spv
```

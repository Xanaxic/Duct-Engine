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

`csm_filter.comp.hlsl` invokes the shared Forward CSM code on an asymmetric depth texture. The
readback checks the four gather lanes, subtexel weights, receiver-plane bias and cascade blending.
The BC flat and cube variants share `bc_sample.frag.hlsl` (cube: `-D SAMPLE_CUBE=1`). The lightmap
fixture `lightmap_multipage.comp.hlsl` samples one array across adjacent page edges. Vulkan binds
the image and sampler together; D3D12 keeps their original registers.

Rebuild the CSM fixture from the repository root with the same tool:

```powershell
& $dxc -T cs_6_0 -E main -HV 2021 -O3 -WX -Zpr tests/data/rhi/csm_filter.comp.hlsl -Fo tests/data/rhi/csm_filter.comp.dxil
& $dxc -T cs_6_0 -E main -HV 2021 -O3 -WX -Zpr -spirv '-fspv-target-env=vulkan1.3' tests/data/rhi/csm_filter.comp.hlsl -Fo tests/data/rhi/csm_filter.comp.spv
spirv-val tests/data/rhi/csm_filter.comp.spv
```

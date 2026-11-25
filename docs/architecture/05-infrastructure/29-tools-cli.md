---
id: tools-cli
layer: 12
title: Tools CLI
status: v0
group: infrastructure
cmake_targets: [duct_asset_manifest_io, duct_asset_importer_core, duct_asset_importer, duct_xatlas, duct_import_texture_kernels]
depends_on: [core, resource, render-assets, asset-identity-database, texture-codec, job-system]
depends_on_planned: [import-graph, runtime-resource-resolution, serialization, cook-pack-pipeline, gpu-runtime]
standards:
  layer-discipline: implements
  result-error-handling: implements
  stable-guid-identity: implements
  versioned-persistent-format: implements
  components-pure-data: n/a
---

# CLI Tools

## 职责

提供命令行工具链，支持离线资产处理、批量操作、自动化构建和未来发布流水线。
工具可以脱离编辑器独立运行，适合 CI/CD 和大型项目批处理，但本文必须区分当前 v0
已实现 importer/dev 支撑能力与 planned cook/pack/project/editor 工作流。

## 依赖

- `06-resource.md` - runtime resource registry/load/ref boundary。
- `06a-asset-identity-database.md` - source `AssetId` sidecar、asset DB 索引和 import artifact `ArtifactId`。
- `06b-import-graph.md` - 当前 `.ductmanifest` v3 与未来完整 import graph。
- `06c-cook-pack-pipeline.md` - planned cook cache、platform profile、bundle/pack。
- `06d-runtime-resource-resolution.md` - dev manifest mount、future pack mount、hot reload boundary。
- `15-build-system.md` - CMake 构建。
- `03a-rendering-rhi.md` - future shader 编译与 reflection 目标。

---

## 工具清单

| Tool / area | Status | Owns now | Must not be treated as |
|---|---|---|---|
| `duct_asset_importer` | Current v0 | glTF/glb mesh/material/texture import; standalone HDR convolution and DENV2/meta output; `.ductmanifest` v3, `.ductmeta` source `AssetId`, SHA-256 based `ArtifactId` | full cook pipeline, editor UI, project generator |
| `duct_asset_database` | Current v0 | JSON schema v3 rebuildable index with source locator and latest artifact fields | complete project source asset database |
| `duct_asset_manifest_io` | Current v0/dev | JSON read/write and dev `LoadAndMountManifest()` convenience | shipping pack manifest loader |
| `duct-cook` / `duct-pack` | Planned | deterministic cook, platform profiles, bundle/chunk manifests | currently available CLI targets |
| `duct-project`, editor orchestration, validation, profiler CLI | Planned | project scaffolding/build/package, editor-facing workflows, CI reports | implemented tooling |
| `tools/bootstrap_vcpkg.ps1` | Current dev | clones/pins `extern/vcpkg` and installs manifest dependencies into `build/debug/vcpkg_installed` | product build or packaging step |
| `tools/print_env_report.ps1` | Current dev | prints local MSVC/CMake/Ninja/Python/vcpkg tool paths and versions for build-test diagnostics | CI gate or product tool |
| `tools/compile_dxil_fixture.ps1` | Current dev | compiles the `tests/data/d3d12` HLSL fixtures to DXIL with `dxc` for D3D12 shader/reflection tests | runtime shader compiler or shader package build |
| `tools/ui_visual/*` | Current dev | Windows-only deterministic Project Manager visual-preview capture and baseline tooling; dev evidence oracle | product UI or shipped asset |
| `tests/data/fetch_gltf_samples.py` | Current test infra | fetches the pinned optional glTF sample assets (Box / DamagedHelmet) into the build tree, driven by the `duct_fetch_gltf_samples` target | product asset pipeline or shipped content |

The implemented tools produce dev/runtime resource files and metadata that can be mounted for tests,
preview, and early runtime work. Shipping build flows must wait for the planned cook/pack contract
in `06c-cook-pack-pipeline.md`; `.ductmanifest` is import-output metadata, not a bundle manifest.

### Agent Search Helper (`tools/mcp_bocha_search.py`)

Developer-side helper, not a product tool: a stdlib-only stdio MCP server that exposes a
`web_search` tool backed by the Bocha Web Search API for agent/development sessions. It has no
build or CI consumer and is not part of the shipped CLI toolchain.

### Mesh Importer (`duct_asset_importer`)

The repository includes a focused offline mesh importer executable, separate from the future full `duct-cook` pipeline:

```powershell
duct_asset_importer --input model.gltf --output model.ductmesh --project Game.ductproj
duct_asset_importer -i model.glb -o model.ductmesh --project Game.ductproj --force
duct_asset_importer -i foliage.gltf -o foliage.ductmesh --project Game.ductproj --no-lightmap-uv
```

Current behavior:

- Supported input: `.gltf`, `.glb` only.
- Required project input: `--project <path>` points at the owning `.ductproj` manifest. The importer
  derives `<project>/.duct/assets.json`, creates it when missing, resolves source/subasset `AssetId`
  from `<source>.ductmeta`, stores source/output paths relative to the project root, records latest artifact fields
  (`artifactId`, SHA-256 `sourceContentHash`, `importerProfile`, `platform`, `format`), and writes
  newly discovered records back atomically. `latestOutputPath` is metadata only.
- Importer profile: optional `--importer-profile <name>`, default `gltf-default-v1`. Current platform
  identity input is fixed to `"pc"` for this PC-only asset contract, so Windows/Linux importer runs
  do not fork IDs for the same PC asset.
- Output: `.ductmesh` v3 plus material sidecars next to the mesh output:
  `model_0.ductmat` and role-specific texture sidecars when present:
  `model_0_albedo.ducttex`, `model_0_normal.ducttex`,
  `model_0_metallic_roughness.ducttex`, and `model_0_emissive.ducttex`.
  Additionally produces a `.ductmanifest` v3 JSON file alongside the mesh output (e.g.,
  `model.ductmanifest`) recording every generated asset's canonical UUID `AssetId`,
  deterministic `ArtifactId`, typeName, relative path, kind, slot, and material→texture
  dependencies.
- Existing outputs are never overwritten. `--force` / `-f` publishes to a fresh project artifact
  directory and reports the resulting output and manifest paths. The previous files remain available.
- `ImportProjectAsset` is the shared Editor/CLI operation. It streams the glTF root plus declared
  external buffers/images into operation staging and hashes each input during the copy. It compares
  the staged and live inputs before committing through `WriteSession`. The 8 GiB package disk
  budget is separate from the 512 MiB per-file and 16 MiB glTF JSON limits. The
  `duct.gltf-source-package.v1` fingerprint and Source metadata format 2 are unchanged.
  Ambiguous reimport returns NeedsRemap.
- Up to eight shared-job lanes cook unique texture variants end to end. Each lane releases
  uncompressed pixels once it serializes its texture; slots share the immutable encoded bytes.
  Console timings list capture, geometry, xatlas, texture preparation and encoding activity,
  texture wall time and write time. The two activity timers can overlap.
- Mesh UVs preserve glTF's top-left texture origin, matching decoded texture rows. Authored tangent
  handedness is preserved; missing tangents are generated with bitangents converted to Duct's
  `cross(normal, tangent) * sign` convention. If any primitive lacks complete `TEXCOORD_1`
  coverage, the vendored MIT xatlas packs all primitives into one lightmap UV page and
  duplicates vertices at seams without changing the vertex layout or material slots.
  Complete authored coordinates are preserved. Mixed input that also contains tiled UV1
  is rejected rather than replacing those tiled coordinates. A first pack over 8192 texels
  or 250,000 charts is not repacked; import warns and retains the source UVs. Use
  `--no-lightmap-uv` for foliage and meshes that will not receive lightmaps; it bypasses xatlas,
  retains authored UVs (zero if absent), and selects a distinct artifact profile.
  Reimport publishes fresh artifacts
  under the same asset identities; Refresh only rescans the catalog.
- `PurgeRebuildableProjectCache` removes unreferenced directories under `.duct/artifacts/` and
  `.duct/thumbnails/` when present. It keeps last-good index locators, optional in-use artifact
  bindings, recovery journals, `.duct/transactions/**`, Trash, source files, and `.ductmeta`. It
  does not rewrite `assets.json` or recursively wipe `.duct`.
- Output paths must use the `.ductmesh` extension.
- Import reports include input/output/asset database/manifest paths, vertex/index/triangle counts, source mesh count, submesh count, material slot count, material metadata when Assimp exposes it, produced sidecar paths, canonical UUID AssetIds, scene name when available, and structured warnings.
- Write/finalize failures report Duct error categories where portable filesystem APIs expose them, including `AlreadyExists`, `InvalidPath`, `PermissionDenied`, and `DiskFull`.
- glTF files using required or primitive-level `KHR_draco_mesh_compression` are rejected before Assimp; `extensionsUsed`-only metadata is reported as a warning.
- glTF/GLB node hierarchies are checked before Assimp: depth above 256, cyclic child links and
  invalid child indices return `InvalidData`. `asset_manifest_io::MeasureGltfNodeDepth` owns JSON
  parsing and iterative graph analysis; the importer owns the 256-level Assimp limit. Duplicate
  top-level `nodes` or per-node `children` keys are rejected, including escaped spellings, because
  the JSON parsers can otherwise select different values. No sibling-count limit is imposed.
  Both `.gltf` JSON and a GLB JSON chunk have a 16 MiB read budget, checked before allocation;
  the GLB binary chunk is not subject to that JSON budget. Multiple GLB JSON chunks are rejected
  so preflight and Assimp cannot select different graphs. This protects Assimp's recursive
  import independently of Duct scene hierarchy depth. glTF JSON preflight remains private to
  `duct_asset_manifest_io`; environment provenance sidecar JSON parsing/writing also belongs there.
  The importer passes typed metadata and does not include or directly link nlohmann-json.
- External texture URIs for the albedo, normal, metallic-roughness, and emissive roles are
  resolved relative to the input glTF directory after strict percent-decoding and traversal checks.
  Embedded GLB texture references such as `*0` are supported through importer-owned payloads for
  compressed images and raw BGRA8 data. Embedded texture artifact identity uses a canonical source
  hash over version tag, encoding, width, height, format hint, and bytes so raw textures with the
  same bytes but different shape or encoding do not collide. `data:` URIs remain unsupported and
  return an explicit error.
- Multi-file writes use preflight conflict checks, per-file `.tmp` writes, and finalize/cleanup semantics so predictable failures do not leave partial sidecars.

This tool remains an offline importer. It serializes `MeshResource`, `MaterialResource`, and `TextureResource` sidecars (`.ductmesh` / `.ductmat` / `.ducttex`), maintains stable generated artifact identity through `<project>/.duct/assets.json`, and produces a `.ductmanifest` JSON file recording the imported AssetIds, types, relative paths, and limited dependencies. It does not create in-memory asset registry records, a complete source asset database, `.ductbundle`, or editor/runtime UI state.

### HDR Environment Import

```powershell
duct_asset_importer --import-environment build/verification/HDR/source/kiara_1_dawn_4k.hdr --output resources/engine/kiara_1_dawn.ductenv
```

This standalone mode requires no project. The importer captures Radiance `.hdr` once; its source
digest and stb decode consume those same bytes. HDR dimensions and overflow-safe float RGBA byte
count are checked against the 256 MiB decoded budget before pixel allocation, then checked again
after decoding. `render_assets::ConvolveEnvironment` runs CPU shared jobs for environment cube/mips,
cosine-weighted irradiance (including pi), and GGX prefilter. It reuses the probe face filter without
probe identities. The CLI fixes env=1024/11 mips, irradiance=32/128 samples, prefilter=256/9 mips/64
samples. Full-range finite radiance participates in convolution; all three outputs saturate RGB
to the signed finite FP16 range only at storage. Non-finite intermediate RGB fails the operation.
`duct_texture_codec` encodes env/prefilter as BC6H UF16 using parallel block-row stripes, assembled
in face/mip order with unchanged block bytes. Irradiance stays FP16. A complete validated
DENV2 and its metadata publish in one `WriteSession` rooted at the output directory. The CLI
explicitly admits large files instead of imposing the project writer's default 512 MiB limit.
Recovery finishes before metadata is read; a failed second replacement restores the previous pair,
and an interrupted commit is recovered by the next import. Metadata records source/output hashes,
parameters, formats and encoder profile. Source attribution is preserved from existing metadata
only for the same HDR input digest. `duct_asset_manifest_io` owns
sidecar JSON IO; `duct_render_assets/environment/` is the importer's only permitted rendering
include subtree because the module is pure CPU data preparation using core/resource/jobs. No Python environment
generator, intermediate export manifest, additional executable or editor UI is involved. Engine
code depends on neither stb HDR decoding nor the tools-side codec.

### Planned Asset Cooker (`duct-cook`)

Status: planned. The current repository has no `duct-cook` target, no cook cache, no platform
profile database, and no deterministic cook gate. The design below describes the future tool once
`06c-cook-pack-pipeline.md` is implemented.

```
duct-cook
  输入: 源资产目录 (assets/)
  输出: Cooked 资产目录或中间工件 (cooked/)

用法:
  duct-cook --input ./assets --output ./cooked
  duct-cook --input ./assets --output ./cooked --platform windows
  duct-cook --input ./assets --output ./cooked --only-changed  // 增量
  duct-cook --watch   // 监视模式，文件变化自动 cook
```

**处理步骤**：
- `.png/.jpg/.hdr` → BCn 压缩纹理 → `.ducttex`
- `.fbx/.gltf` → 引擎 Mesh 格式 → `.ductmesh`
- `.wav/.ogg` → 引擎音频格式 → `.ductaudio`
- `.ductmat` → 编译 Shader Variant → SPIR-V
- `.ductlang` → 编译字符串表

**增量模式**：planned cook 必须使用 source hash、import settings hash、tool/schema version、
external dependency hash 和上一次输出完整性；mtime 只能作为快速预检，不能作为长期缓存键。

#### 1.1 资产处理详细流程

每种资产类型有独立的处理管线，但共享通用的调度和依赖解析层。

##### 纹理处理管线 (`TexturePipeline`)

```
纹理 Cook 流程:
  1. 格式检测:
     - 读取源文件 Header 确定格式（PNG/JPEG/HDR/EXR/TGA）
     - 检测 Alpha 通道存在性（决定 BC1/BC3/BC7）
     - HDR 检测: 位深度 > 8 → BC6H 或保留 Float16
  
  2. 解码与预处理:
     - stb_image 解码为 RGBA32F 中间缓冲区
     - 色彩空间: sRGB 纹理自动 Linear→sRGB 转换标记
     - Normal Map: 检测并标记（启发式: 均值≈(0.5,0.5,1.0) 方差小）
  
  3. Mipmap 生成:
     - Lanczos3 下采样（高质量）或 Box filter（快速）
     - Mip 级别: floor(log2(max(width, height))) + 1
     - Cube Map: 每面独立生成 Mip 链
     - 纹理数组: 每层独立 Mip 链
  
  4. Block Compression:
     - BC1: 不透明 RGB（4bpp）
     - BC3: RGBA with alpha（8bpp）
     - BC5: 双通道（法线贴图: RG 存储 XZ, 重建 Y）
     - BC7: 高质量 RGBA（8bpp, 比 BC3 质量好）
     - BC6H: HDR RGB（8bpp, 浮点）
     - 使用 GPU 加速压缩（Vulkan Compute Shader）或 CPU 回退（bc7enc）
  
  5. 输出 .ducttex:
     - Header: format, width, height, mipCount, arrayLayers, flags
     - Data: 压缩后的 Mip 链顺序存储
  
  配置覆盖 (按 asset 元数据):
    texture_compression: bc7 | bc3 | bc1 | bc5 | bc6h | raw
    mip_filter: lanczos3 | box | kaiser
    max_resolution: 2048 | 4096 | 8192
    generate_normal_map: true | false
    srgb: true | false
```

##### 网格处理管线 (`MeshPipeline`)

```
网格 Cook 流程:
  1. 导入与解包:
     - assimp/cgltf 读取 FBX/glTF
     - 提取: Position, Normal, UV0-UV3, Tangent, Color, BoneIndex, BoneWeight
     - 场景层级展开为扁平 Mesh 列表
  
  2. 顶点处理:
     - 顶点去重 (vertex deduplication): 基于位置+法线+UV 哈希
     - 索引优化 (vertex cache optimization): Tipsify 算法 (Forsyth)
       → 减少 GPU 顶点着色器重复计算, 典型提升 1.5-2x
     - 顶点量化: FP32 → FP16 (Position/Normal 可接受精度损失)
       → 顶点缓冲区减半
     - 顶点布局重排: 引擎标准 VertexFormat (SoA or AoS 根据访问模式)
  
  3. Meshlet 生成 (Mesh Shading 管线):
     - 使用 meshoptimizer 库生成 Meshlet (最大 64 顶点 + 84 三角形)
     - 构建 Bounding Cone + Bounding Sphere (用于 GPU 端剔除)
     - 生成 Meshlet 索引缓冲区
     - Meshlet 模式标记: VK_EXT_mesh_shader
  
  4. 包围体计算:
     - AABB (Axis-Aligned Bounding Box): min/max
     - Bounding Sphere: center + radius (PVS/遮挡剔除用)
     - 可选 OBB (Oriented Bounding Box): 用于精确碰撞检测
  
  5. LOD 生成:
     - 基于 meshoptimizer simplify 的渐进式网格简化
     - LOD 级别: 100%, 50%, 25%, 10% (或自定义比率链)
     - 每个 LOD 独立存储顶点+索引 (或 delta-encoded 存储)
     - 屏幕空间误差度量写入元数据
  
  6. 输出 .ductmesh:
     - Header: vertexCount, indexCount, meshletCount, lodCount, bounds
     - Data: 顶点 Buffer + 索引 Buffer + Meshlet Buffer + LOD 链
     - 元数据: materialSlots[], boneRemapTable
```

##### 音频处理管线 (`AudioPipeline`)

```
音频 Cook 流程:
  1. 格式检测与解码:
     - WAV: PCM 直接读取
     - OGG Vorbis: stb_vorbis 解码
     - MP3: minimp3 或 miniaudio 解码
     - FLAC: dr_flac 解码
     解码为统一中间格式: Float32, 48kHz, 单声道/立体声
  
  2. 重采样:
     - 目标采样率: 48kHz (引擎统一)
     - 重采样算法: Kaiser-windowed sinc
     - 多声道处理: 立体声→单声道（如标记为 3D 空间音效）
  
  3. 编码:
     - 流式音频 (BGM/Ambient): OGG Vorbis (可变比特率, 质量级别 0.0-1.0)
     - 短音频 (SFX): PCM 16-bit (无需解压延迟)
     - 空间音频: 保留 Float32 (高精度 3D 定位)
     - 可选: Opus 编码（更低比特率, 需 SDK 集成）
  
  4. 元数据:
     - 时长, 采样率, 声道数
     - Loop 点 (ASCII cue 标记或 Header 检测)
     - 音量标准化 (EBU R128 响度规范化)
     - 分类标记: SFX / BGM / Voice / Ambient
  
  5. 输出 .ductaudio:
     - Header: format, sampleRate, channels, duration, loopStart, loopEnd
     - Data: 编码后的音频数据
```

##### 材质处理管线 (`MaterialPipeline`)

```
材质 Cook 流程:
  1. 解析 .ductmat 源文件:
     材质定义 (TOML 格式):
       [material]
       name = "brick_wall"
       shader = "standard_pbr"
       
       [textures]
       albedo = "brick_albedo"
       normal = "brick_normal"
       roughness = "brick_roughness"
       metallic = "brick_metallic"
       ao = "brick_ao"
       emissive = "brick_emissive"  # optional
       
       [parameters]
       roughness_scale = 1.0
       metallic_scale = 1.0
       emissive_color = [0.0, 0.0, 0.0]
       
       [variants]
       # 自动生成着色器变体组合
       use_albedo_map = true
       use_normal_map = true
       use_metallic_map = true
       use_ao_map = true
  
  2. 纹理引用解析:
     - albedo/normal/roughness → project asset database/import graph 查找 source AssetId
     - 验证纹理类型匹配 (albedo→RGBA, normal→BC5, roughness→BC4)
     - 建立 Hard 依赖: Material → 每个使用的 Texture
  
  3. Shader 变体编译 (委托给 duct-shaderc):
     - 根据参数组合确定所需的 Shader Feature Flags
     - 白名单机制: 仅编译验证过的组合
     - 互斥优化: USE_ALBEDO_MAP 与 USE_CONSTANT_COLOR 互斥 → 仅生成有效组合
  
  4. 输出 .ductmat (编译后):
     - 编译后的参数值 (C++ struct 直接映射到 GPU Constant Buffer)
     - 纹理 AssetId 引用列表
     - Shader Variant 引用 (AssetId → SPIR-V)
     - Pipeline 特征描述 (Blend Mode, Depth Write, Cull Mode 等)
```

#### 1.2 并行处理架构

Asset Cooker 使用 Job System 并行处理多个资产，最大化利用多核 CPU。

```
并行调度策略:

  任务图构建阶段:
    1. 扫描 assets/ 目录, 收集所有源文件
    2. 按资产类型分类: Textures[], Meshes[], Audio[], Materials[]
    3. 构建依赖图:
       - 纹理无依赖 (独立)
       - 网格可能依赖材质 (通过 Import 记录的材质槽)
       - 材质依赖纹理 (Material→Albedo, Normal, Roughness...)
       - 音频无依赖 (独立)
  
  执行阶段:
    拓扑层级执行:
      Level 0 (无依赖): 所有纹理 + 所有音频 → 并行
        Worker-0: Texture["brick_albedo.png", "brick_normal.png", ...]
        Worker-1: Texture["grass_albedo.png", "grass_normal.png", ...]
        Worker-2: Audio["gun_shot.wav", "footstep.wav", ...]
        Worker-3: Audio["bgm_theme.ogg", "ambient_wind.ogg", ...]
        ...
      
      Level 1 (依赖纹理): 所有材质 → 并行
        Worker-0: Material["brick_wall.ductmat", ...]
        Worker-1: Material["grass_ground.ductmat", ...]
        ...
      
      Level 2 (依赖材质): 所有网格 → 并行
        Worker-0: Mesh["building.fbx", ...]
        Worker-1: Mesh["terrain_chunk_0.fbx", ...]
        ...
  
  负载均衡:
    - 大纹理 (>2K) 分配专用 Worker（避免占用共享资源）
    - 小纹理 (<512) 批量分配到同一 Worker（减少调度开销）
    - 通过 Work Stealing 队列处理不均衡
    - 预估单文件处理时间 → 动态调整批次大小
    
  Job System 集成:
    for each workItem in topologicalOrder:
      jobSystem.Schedule(workItem.priority, [workItem]() {
        auto result = ProcessAsset(workItem);
        if (!result) {
          errorQueue.Push({workItem.path, result.GetError()});
        }
        progressTracker.Increment();
      });
    
    jobSystem.WaitAll();  // 等待全部完成
```

#### 1.3 增量 Cooking

增量模式避免重新处理未变更的资产，大幅缩短大型项目的 Cook 时间。

```
增量检测策略 (双层):

  Layer 1 — 时间戳检测 (快速):
    比较源文件的 mtime 与上次 Cook 记录:
      if (source.mtime <= cook_record.mtime) → 跳过 (快速路径)
      if (source.mtime > cook_record.mtime)  → 进入 Layer 2 确认
  
  Layer 2 — 内容哈希检测 (精确):
    计算源文件 SHA-256 哈希:
      if (hash == cook_record.hash) → 跳过 (mtime 变化但内容不变,如 git checkout)
      if (hash != cook_record.hash) → 重新 Cook

  Cook Record 存储 (.ductcookcache):
    {
      "assets/brick_albedo.png": {
        "guid": "550e8400-e29b-41d4-a716-446655440000",
        "sourceMtime": 1712345678,
        "sourceHash": "sha256:ab12cd34...",
        "cookedMtime": 1712345800,
        "dependencies": [],
        "cookedSize": 2097152
      },
      "assets/brick_wall.ductmat": {
        "guid": "550e8400-e29b-41d4-a716-446655440001",
        "sourceMtime": 1712345680,
        "sourceHash": "sha256:ef56ab78...",
        "cookedMtime": 1712345810,
        "dependencies": [
          "550e8400-e29b-41d4-a716-446655440000"  // brick_albedo
        ],
        "cookedSize": 512
      },
      ...
    }
  
  级联重 Cook (Dependency-triggered):
    当纹理 brick_albedo.png 变化时:
      1. 重新 Cook brick_albedo.png
      2. 检查反向依赖索引 → brick_wall.ductmat 依赖 brick_albedo
      3. 重新 Cook brick_wall.ductmat (材质参数可能没变, 但 texture AssetId、artifact 或哈希更新了)
      4. 检查依赖 brick_wall 的 Mesh → 重新 Cook
      5. 递归传播至所有受影响资产

  --only-changed 模式:
    仅 Cook 以下资产:
      - 源文件 mtime 或 hash 变更的
      - 任何（传递）依赖发生了变更的
      - 上次 Cook 失败的（自动重试）
    其余资产跳过 (日志: "Skipped 234/250 assets (unchanged)")
```

#### 1.4 取消和恢复支持

大型项目 Cook 耗时可能数小时，需要安全的中断和恢复机制。

```
取消机制:

  信号处理:
    SIGINT (Ctrl+C) / SIGTERM:
      1. 设置全局 Atomic Cancel Flag
      2. 每个 Worker 在资产处理完成后检查 Cancel Flag
      3. 若取消 → Worker 保存当前进度 → 优雅退出
      4. 不强制终止 (避免损坏 Cook Cache)
    
    优雅关闭保证:
      - 当前正在处理的资产: 等待完成（单项处理 < 60s）
      - 已加入队列但未开始的: 跳过
      - 写入 .ductcookcache 记录当前进度
  
  恢复机制:
    再次执行 duct-cook 时:
      1. 读取 .ductcookcache + 时间戳/哈希对比
      2. 自动跳过已完成且未变更的资产
      3. 仅处理上次未完成的部分
      4. 日志: "Resuming from previous session: 187/250 completed, 63 remaining"
    
    duct-cook --resume   // 显式请求从上次中断处继续
    duct-cook --clean    // 忽略 cache, 全量重新 Cook
```

#### 1.5 Watch 模式

开发期间实时检测文件变化并自动重新 Cook 变更的资产。

```
Watch 模式实现:

  启用: duct-cook --watch [--debounce 200ms]
  
  文件监控:
    - Windows: ReadDirectoryChangesW (Native, 事件驱动)
    - Linux: inotify (Native, 事件驱动)
    - Fallback: 轮询 (500ms 间隔)
  
  防抖 (Debounce):
    编辑器保存文件时可能触发多次写入 (临时文件→重命名):
      100ms 内同一文件的所有变更合并为一次 Cook 触发
  
  变更响应:
    1. 检测到源文件变更
    2. 等待 Debounce 窗口
    3. 增量 Cook 变更文件 + 级联依赖
    4. 热重载通知 (通知运行中的编辑器)
    5. 日志: "[12:34:56] Re-cooked 3 assets (brick_albedo.png → brick_wall.ductmat → building.fbx)"
```

---

### Planned Shader Compiler (`duct-shaderc`)

Status: planned. Shader compilation currently remains a future CLI/editor workflow; no
`duct-shaderc` target exists in the repository.

```
duct-shaderc
  输入: .glsl / .hlsl 文件
  输出: .spv (SPIR-V 字节码)

用法:
  duct-shaderc --input shaders/pbr.frag --output cooked/shaders/pbr.frag.spv
  duct-shaderc --input shaders/ --output cooked/shaders/ --all-variants
  duct-shaderc --input shaders/ --output cooked/shaders/ --define HAS_NORMAL_MAP
```

**变体生成**：根据 Shader 中 `#ifdef` 标记，自动枚举所有组合并编译。

#### 2.1 Shader 编译管线详解

```
完整编译管线 (5 阶段):

  Stage 1 — 预处理 (Preprocessing):
    1. 读取源文件 (.glsl / .hlsl)
    2. 自定义预处理器:
       - 处理 #include: 递归展开, 记录依赖图 (IncludeGraph)
       - 处理 #pragma duct: 引擎扩展指令
         #pragma duct vertex_input 0  → 注入标准顶点属性定义
         #pragma duct bindless_set 0  → 注入引擎 Bindless Bind Group 定义
         #pragma duct per_frame       → 注入 PerFrame UBO 定义
         #pragma duct variant USE_ALBEDO_MAP  → 标记为变体宏
       - 处理用户宏: --define HAS_NORMAL_MAP → #define HAS_NORMAL_MAP 1
    3. 展开结果: 完全预处理的 GLSL/HLSL 源码
    4. 记录 IncludeGraph: { "pbr.frag" → ["common/lighting.glsl", "common/pbr.glsl", ...] }
  
  Stage 2 — 前端编译 (Frontend Compilation):
    GLSL → SPIR-V:
      使用 shaderc (Google shaderc 库):
        shaderc_compile_into_spv(source, shaderc_fragment_shader, "pbr.frag", "main", options)
      
      选项:
        --target-env=vulkan1.3
        --target-spv=spv1.6
        -O (优化级别: -O0 debug / -Os size / -O performance)
        -g (GLSLLineContinuation: 保留源码行号映射)
    
    HLSL → SPIR-V:
      使用 DirectXShaderCompiler (DXC):
        dxc -spirv -T ps_6_6 -E main -fspv-target-env=vulkan1.3
        - DXC 原生支持 HLSL 2021 语法
        - 输出标准 SPIR-V 1.6
    
    自动语言检测:
      .glsl / .vert / .frag / .comp → GLSL → shaderc
      .hlsl / .hlsli                 → HLSL → DXC
  
  Stage 3 — Include 路径解析 (Include Resolution):
    搜索顺序 (按优先级):
      1. 当前 Shader 文件所在目录
      2. --include-path 指定的目录 (可多次指定)
      3. shaders/common/   (引擎共享)
      4. shaders/<domain>/ (shaders/pbr/, shaders/post_process/, ...)
      5. 项目 shaders/ 目录 (项目特定)
    
    示例:
      duct-shaderc --input pbr.frag \
        --include-path ./my_game/shaders \
        --include-path ./engine/shaders/common \
        --include-path ./engine/shaders/pbr
    
    引擎标准 Include 路径 (自动注入):
      - engine/shaders/common/        → 全局定义 (bindless, per_frame)
      - engine/shaders/common/math/   → 矩阵运算, 随机数
      - engine/shaders/common/lighting/ → BRDF, Shadow, IBL
  
  Stage 4 — 宏定义注入 (Macro Injection):
    自动注入的宏 (引擎层面):
      DUCT_ENGINE_VERSION_MAJOR 0
      DUCT_ENGINE_VERSION_MINOR 1
      DUCT_BINDLESS_SET 0         → Bind Group 0 用于 Bindless 纹理
      DUCT_PER_FRAME_SET 1        → Bind Group 1 用于 Per-Frame UBO
      DUCT_MATERIAL_SET 2         → Bind Group 2 用于 Material Parameters
    
    用户定义的宏:
      通过 --define KEY=VALUE 注入 (可多次指定):
        --define MAX_LIGHTS=16
        --define SHADOW_MAP_SIZE=2048
        --define HAS_NORMAL_MAP
        --define PI=3.14159265359
    
    变体宏 (自动枚举):
      标记为 Variant 的宏 (通过 #pragma duct variant XXX 或 --variant-macro XXX):
        USE_ALBEDO_MAP
        USE_NORMAL_MAP
        USE_ROUGHNESS_MAP
        USE_METALLIC_MAP
        ...
      
      --all-variants 时, 自动枚举所有组合:
        5 个布尔变体宏 → 2^5 = 32 种组合
        修剪 (Pruning):
          - 互斥宏: USE_ALBEDO_MAP / USE_CONSTANT_COLOR → 不会同时出现
          - 条件约束: USE_NORMAL_MAP 需要 HAS_NORMALS(vertex) → 自动检测
          实际编译数: 10-15 种 (而非 32)
  
  Stage 5 — SPIR-V 验证与优化 (Validation & Optimization):
    SPIR-V 验证 (spirv-val):
      1. 结构验证: 模块结构、基本块正确性、类型一致性
      2. Vulkan 规则验证:
         - 入口点存在性
         - Descriptor 类型与 Vulkan 限制兼容
         - Push Constant 大小限制 (maxPushConstantsSize)
      3. 逻辑验证: ID 边界检查, 支配关系
    
    SPIR-V 优化 (spirv-opt):
      -O 级别:
        -O0: 无优化 (保留调试信息完整)
        -Os: 大小优化 (消除死代码, 内联, 常量折叠)
        -O:  性能优化 (循环展开, 向量化)
      
      优化 Pass 示例:
        --eliminate-dead-code-aggressive
        --inline-entry-points-exhaustive
        --merge-return
        --loop-unroll
        --private-to-local          (Vulkan 特有)
    
    验证失败处理:
      1. 输出错误行号和上下文
      2. 标记 Shader 编译失败
      3. 如有 --keep-going → 继续编译其他 Shader
      4. 无 --keep-going → 退出码 2 (资产处理错误)
```

#### 2.2 反射数据提取

编译期间同步提取 Shader 反射信息，供引擎运行时使用。

```
反射数据提取 (编译期):

  提取方式: SPIRV-Cross (C++ 库)
    解析 SPIR-V 二进制 → 提取高层描述信息
  
  提取内容:
    ShaderReflection:
      - entryPoint: "main"
      - stage: VK_SHADER_STAGE_FRAGMENT_BIT
      
      - bindings[]:
          { set=0, binding=0, name="u_Textures", type=SAMPLED_IMAGE, count=100000, stages=FRAGMENT }
          { set=1, binding=0, name="u_PerFrame", type=UNIFORM_BUFFER, count=1, stages=VERTEX|FRAGMENT }
          { set=2, binding=0, name="u_Material", type=UNIFORM_BUFFER, count=1, stages=FRAGMENT }
          { set=2, binding=1, name="u_MaterialSampler", type=SAMPLER, count=1, stages=FRAGMENT }
      
      - pushConstants[]:
          { name="u_PushData", offset=0, size=64, stages=VERTEX }
      
      - specializations[]:
          { constantID=0, name="MAX_LIGHTS", default=16 }
          { constantID=1, name="SHADOW_MAP_SIZE", default=2048 }
      
      - inputVariables[]:
          { location=0, name="inPosition", format=R32G32B32_SFLOAT }
          { location=1, name="inNormal", format=R32G32B32_SFLOAT }
          { location=2, name="inUV", format=R32G32_SFLOAT }
      
      - outputVariables[]:
          { location=0, name="outColor", format=R16G16B16A16_SFLOAT }
  
  反射数据输出:
    与 SPIR-V 二进制一起打包:
      pbr.frag.spv        ← SPIR-V 字节码
      pbr.frag.reflect    ← 反射数据 (JSON 序列化)
  
  反射数据用途:
    - 引擎启动时自动创建 BindGroupLayout (无需手动定义)
    - PSO 创建时自动推断 Rasterization/Depth/Blend State
    - 材质系统自动映射 Uniform Buffer 字段
    - 编辑器 Shader 属性面板自动生成 UI
```

#### 2.3 增量编译与 Include 依赖图

```
Include Dependency Graph (IncludeGraph):

  构建时机: 每次编译前 (预处理阶段)
  
  数据结构:
    IncludeGraph:
      reverseIndex: HashMap<FilePath, HashSet<ShaderPath>>
        "common/lighting.glsl"  → { "pbr.frag", "ui.frag", "vfx_particle.comp" }
        "common/pbr.glsl"       → { "pbr.frag" }
        "common/math.glsl"      → { "common/lighting.glsl", "common/pbr.glsl" }
  
  增量编译策略:
    1. 检测变更文件: common/lighting.glsl
    2. 查询反向索引: → 受影响的 Shader = { pbr.frag, ui.frag, vfx_particle.comp }
    3. 仅重新编译受影响的 Shader (而非全部)
    
    示例场景 (150 个 Shader, 修改 1 个共有头文件):
      没有增量编译: 重新编译 150 个 Shader → 耗时 ~3-5 分钟
      有增量编译:   重新编译 3 个 Shader    → 耗时 ~2-3 秒
  
  增量编译缓存:
    .ductshadercache:
      {
        "pbr.frag": {
          "spvHash": "sha256:...",
          "reflectHash": "sha256:...",
          "includes": ["common/pbr.glsl", "common/lighting.glsl"],
          "defines": {"MAX_LIGHTS": "16", "HAS_NORMAL_MAP": "1"},
          "variantFlags": ["USE_ALBEDO_MAP", "USE_NORMAL_MAP"],
          "compileTime": 1712345600
        }
      }
    
    缓存命中判定:
      - 源 Shader 内容哈希未变
      - 所有 #include 文件内容哈希未变
      - 所有 define 值未变
      - 变体标志未变
      → 跳过编译（缓存命中）
```

---

### Planned Scene Batcher (`duct-scene`)

Status: planned. Scene batching, scene-file validation, lightmap bake orchestration, and NavMesh
generation are future editor/tooling workflows.

```
duct-scene
  输入: 场景描述文件 (JSON/TOML)
  输出: 引擎场景文件 (.ductscene)

用法:
  duct-scene --input scene.json --output scenes/level01.ductscene
  duct-scene --validate scenes/   // 验证场景文件完整性
  duct-scene --split-tiles level.ductscene   // 大场景分块
```

**批量操作**：
- 场景格式转换（TOML → 二进制）
- 光照烘焙（预计算光照到 Lightmap，后续集成）
- NavMesh 生成（Recast 离线构建）

---

### Planned Bundle Packer (`duct-pack`)

Status: planned. The current repository has no `duct-pack` target, no `.ductbundle` format, and no
shipping bundle mount path. The only current manifest is `.ductmanifest` v3 from import output; it
must not be treated as the pack manifest described here.

```
duct-pack
  输入: Cooked 资产目录
  输出: .ductbundle 文件

用法:
  duct-pack --input cooked/textures/ --output release/textures.bundle
  duct-pack --input cooked/ --output release/game.bundle --split 2GB
  duct-pack --list game.bundle   // 列出 Bundle 内容
  duct-pack --extract game.bundle --output ./unpacked/
```

**功能**：
- 打包为单个 .ductbundle
- 大 Bundle 自动分卷
- zstd 压缩
- 可选加密

#### 4.1 Bundle 打包架构

```
Bundle 打包流程:

  Stage 1 — 资产收集与排序 (Collection & Sorting):
    1. 遍历 cooked/ 目录:
       收集所有 .ducttex, .ductmesh, .ductaudio, .ductmat, .ductshader 文件
    2. 按类型分组:
        Textures[], Meshes[], Audio[], Materials[], Shaders[]
    3. 类型内排序策略:
       Textures: 按文件大小降序 (大纹理先写, 小纹理填缝)
       Meshes:   按文件大小降序
       Audio:    按文件大小降序 + 流式/非流式分组
       Materials: 按 AssetId 字典序 (无特殊排列需求)
       Shaders:  按 AssetId 字典序
    
    排序目的:
      - 大块数据对齐到 Bundle 文件系统页面边界 (4KB)
      - 同类型资源集中存放 (启动时可能按需加载某类型)
      - 运行时解压/映射效率
  
  Stage 2 — 压缩 (Compression):
    逐资源独立压缩 (非整 Bundle 压缩):
      优点: 运行时按需解压单个资源 (不需要解压整个 Bundle)
      缺点: 压缩比略低于全局压缩 (资源间冗余不可利用)
      权衡: 运行时性能优先 (按需解压 → 零等待)
    
    压缩级别:
      zstd level 3 (默认): 快速解压 + 良好压缩比
      zstd level 19:      最大压缩比 (可用于发布 Build, Cook 时间无关紧要)
      zstd level 1:       最快解压 (开发阶段, Cook 频繁)
    
    压缩豁免:
      - 已压缩纹理 (BCn): 不二次压缩 (无法进一步压缩, 反而浪费 CPU)
      - 极小资源 (< 128 bytes): 不压缩 (压缩开销大于收益)
    
    压缩配置:
      [duct-pack --compression-level 3]           // 全局压缩级别
      [duct-pack --no-compress textures/]           // 排除特定类型
      [duct-pack --compression-level 19 --release]  // 发布配置
  
  Stage 3 — 分卷策略 (Split Strategy):
    动机: 单个超大文件不利于增量更新、网络分发、文件系统限制
    
    分卷方式:
      1. 按大小分卷:
         duct-pack --input cooked/ --output game.bundle --split 2GB
         → 生成: game_000.bundle (2GB), game_001.bundle (2GB), game_002.bundle (1.3GB)
      
      2. 按类型分卷:
         duct-pack --split-by-type
         → 生成: textures.bundle, meshes.bundle, audio.bundle, shaders.bundle, materials.bundle
      
      3. 按关卡分卷 (流式加载):
         duct-pack --split-by-level
         → 生成: level_01.bundle, level_02.bundle, shared.bundle
    
    分卷索引:
      主 Bundle 包含分卷索引:
        bundle_index:
          - range: [0GB, 2GB)  → game_000.bundle
          - range: [2GB, 4GB)  → game_001.bundle
          - range: [4GB, 5.3GB) → game_002.bundle
      
      按类型分卷索引:
        bundle_index:
          - type: Texture   → textures.bundle
          - type: Mesh      → meshes.bundle
          - type: Audio     → audio.bundle
  
  Stage 4 — Bundle 索引构建 (Index Construction):
    每个 Bundle 包含 O(1) 查找索引:
    
    Bundle 内部索引:
      nameIndex: HashMap<FNV-1a Hash, ResourceTableIndex>
        通过 bundle-local debug/display name hash O(1) 查找资源；不得作为持久身份
    
      assetIdIndex: HashMap<AssetId, ResourceTableIndex>
        通过 source AssetId 或 resolved runtime artifact entry O(1) 查找资源
    
      typeIndex: MultiMap<ResourceType, ResourceTableIndex[]>
        按类型快速枚举: "Bundle 中所有 Texture"
    
    索引放在 Bundle Header 之后、Resource Blobs 之前:
      ┌─────────────────────────────────┐
      │  Header                         │
      ├─────────────────────────────────┤
      │  Name Index (Hash→Offset)       │  ← O(1) 查找
      ├─────────────────────────────────┤
      │  AssetId Index (UUID→Offset)    │  ← O(1) 查找
      ├─────────────────────────────────┤
      │  Type Index (Type→Offset[])     │  ← 类型枚举
      ├─────────────────────────────────┤
      │  Dependency Table                │
      ├─────────────────────────────────┤
      │  Resource Table                  │
      ├─────────────────────────────────┤
      │  Resource Blobs                  │
      └─────────────────────────────────┘
  
  Stage 5 — 加密 (Encryption):
    可选 AES-256-GCM 加密 (发布 Build 可选):
    
    加密粒度: 每资源独立加密 (GCM 认证加密)
    密钥管理: 外部提供 (不在 Bundle 内存储)
    
    加密流程:
      1. 外部传入 256-bit 密钥
      2. 每个资源生成随机 96-bit Nonce
      3. AES-256-GCM 加密: ResourceBlob + Nonce → CipherBlob
      4. GCM Tag (16 bytes) 附加在 CipherBlob 后 (完整性验证)
    
    解密流程 (运行时):
      1. 读取 EncryptedBlob + Nonce + Tag
      2. AES-256-GCM 解密 + 完整性验证
      3. 若 Tag 不匹配 → 资源损坏 → Err(AssetCorrupted)
    
    用法:
      duct-pack --input cooked/ --output game.bundle --encrypt \
        --key-file release_key.bin
    
    Bundle Header 标记: kEncrypted 标志位设置
```

#### 4.2 加载：Bundle vs Loose Files

```
运行时加载路径比较:

  Loose Files（开发阶段）:
    优点:
      - 修改单个资源无需重新打包
      - 编辑器直接读取 cooked/ 目录文件
      - 热重载简单 (直接检测文件修改时间)
    缺点:
      - 大量小文件: I/O 开销大 (每个文件一次 open/read/close)
      - 无全局索引: 按名称查找需线性扫描目录
      - 分发不友好: 成百上千个文件
    
    开发模式 VFS 配置:
      Mount("/assets/", "cooked/textures/")      // 目录挂载
      Mount("/assets/", "cooked/meshes/")
      Mount("/assets/", "cooked/audio/")
  
  Bundle 文件（发布阶段）:
    优点:
      - 单文件分发: 减小文件数, 加速网络传输
      - 内存映射 (mmap): 零拷贝读取, 无系统调用开销
      - O(1) 索引查找: 通过 AssetId 或 bundle-local debug name hash 瞬间定位
      - 压缩: 整体文件更小
    缺点:
      - 修改需重新打包全 Bundle (或增量补丁)
      - 热重载更复杂 (需 Unpack → 重新映射)
    
    发布模式 VFS 配置:
      Mount("/assets/", "release/textures.bundle")  // Bundle 挂载
      Mount("/assets/", "release/meshes.bundle")
      Mount("/assets/", "release/audio.bundle")
      Mount("/assets/", "release/shaders.bundle")

  VFS 透明切换:
    引擎不关心数据来自 Loose File 还是 Bundle:
      resources.Load<Texture>("/assets/textures/brick_albedo")
        → VFS 查找:
            if (loose file exists at "cooked/textures/brick_albedo.ducttex")
              → 直接读取文件
            else if (bundle entry exists in "textures.bundle" index)
              → 从 Bundle 中提取特定 Blob
            else
              → Err(ErrorCode::AssetNotFound)
    
    优先级: Loose File > Bundle (开发便利性优先)
    (可通过 CVar resource.prefer_bundle 反转)
```

---

### Planned Project Generator (`duct-project`)

Status: planned. Game projects remain separate repositories that link the engine; this section is
a future CLI contract for scaffolding, building, and packaging those external projects.

```
duct-project
  用法:
    duct-project new MyGame --template fps
    duct-project build --config release
    duct-project package --platform windows
    duct-project clean
```

**功能**：
- 新项目脚手架
- 统一构建入口（封装 CMake）
- 发布打包（可执行文件 + Assets Bundle）

#### 5.1 新项目脚手架

```
duct-project new 流程:

  Stage 1 — 模板选择:
    内置模板:
      fps:   第一人称射击
        - 预设: 角色控制器 (WASD + Mouse Look), 武器系统骨架
        - 目录: FPSCharacter/, Weapons/, FirstPersonCamera/
        - 示例: 一个简单射击关卡
    
      tps:   第三人称
        - 预设: 第三人称相机, 角色动画骨架
        - 目录: TPSCharacter/, ThirdPersonCamera/, Animations/
        - 示例: 一个带动画的角色在场景中移动
    
      rts:   即时策略
        - 预设: 顶视角相机, 单位选择系统, 基础 RTS UI
        - 目录: RTSUnits/, BuildingSystem/, RTSCamera/
        - 示例: 几个可移动 + 可选择的单位
    
      blank: 空白项目
        - 最小骨架: 空场景 + 引擎启动配置
        - 目录: src/ (仅 game_main.cpp)
        - 适合: 完全自定义项目
    
      blank-multiplayer: 空白多人项目
        - 如 blank + 网络模块基本配置
    
    模板安装:
      duct-project template list                // 列出可用模板
      duct-project template install ./my_template/  // 安装自定义模板
  
  Stage 2 — 生成目录结构:
    MyGame/
    ├── assets/                        ← 游戏资产目录
    │   └── textures/
    │       └── .gitkeep
    ├── config/
    │   ├── engine.toml                ← 引擎配置 (CVar 默认值)
    │   └── project.toml               ← 项目元数据
    ├── src/                           ← C++ 源码
    │   ├── game_main.cpp              ← 入口 (创建 World, 注册 System)
    │   └── game_system.cpp            ← 自定义 ECS System
    ├── scripts/                       ← Lua 脚本
    │   └── .gitkeep
    ├── shaders/                       ← 项目特定 Shader
    │   └── .gitkeep
    ├── CMakeLists.txt                 ← 自动生成 (引用 Duct Engine)
    ├── vcpkg.json                     ← 项目特定 vcpkg 依赖
    └── game.ductproj                  ← 项目描述 (.ductproj)
  
  Stage 3 — 默认配置生成:
    engine.toml (自动生成):
      [window]
      title = "MyGame"
      width = 1920
      height = 1080
      fullscreen = false
      vsync = true
      
      [rendering]
      msaa = 4
      shadow_resolution = 2048
      hdr = false
      
      [resource]
      cpu_budget_mb = 1024
      gpu_budget_mb = 2048
    
    project.toml (自动生成):
      [project]
      name = "MyGame"
      version = "0.1.0"
      template = "fps"
      engine_version_min = "0.1.0"
      
      [author]
      name = ""
      email = ""
  
  Stage 4 — CMake 集成:
    自动生成 CMakeLists.txt:
      cmake_minimum_required(VERSION 3.21)
      project(MyGame LANGUAGES CXX)
      
      set(CMAKE_CXX_STANDARD 20)
      set(CMAKE_CXX_STANDARD_REQUIRED ON)
      
      # 查找 Duct Engine
      find_package(DuctEngine REQUIRED)
      
      # 游戏源码
      add_executable(my_game
          src/game_main.cpp
          src/game_system.cpp
      )
      
      target_link_libraries(my_game PRIVATE DuctEngine::duct_engine)
      target_compile_definitions(my_game PRIVATE DUCT_RUNTIME)
```

> **Gap:** the engine does not provide an install/export package yet. `find_package(DuctEngine)` and
> `DuctEngine::duct_engine` are design intent only; install/package rules are not wired, and the
> former `cmake/DuctConfig.cmake.in` placeholder was removed as a non-consumed orphan.

#### 5.2 项目文件格式 (`.ductproj`)

当前 core parser 只接受 `[project]` v1 字段；下面的 `[build]` / `[platforms]` / `[features]` /
`[assets]` 是未来项目生成器扩展草案，不能当作当前 `.ductproj` 合约。

```
game.ductproj (项目描述文件, 编辑器读取):

  [project]
  version = 1
  id = "a1b2c3d4-..."
  name = "MyGame"
  content_root = "assets"
  default_scene = "scenes/main.scene"
  engine_config = "engine.toml"
  
  [build]
  output_name = "my_game"
  output_dir = "build/"
  icon = "assets/icon.png"
  
  [platforms]
  windows = true
  linux = true
  
  [features]
  editor = false
  networking = false
  physics = true
  audio = true
  
  [assets]
  source_dir = "assets/"
  cooked_dir = "cooked/"
  shader_dir = "shaders/"
  script_dir = "scripts/"
  
  [dependencies]
  # 额外的第三方库 (vcpkg)
  extra_packages = []
  
  [editor]
  default_scene = "assets/scenes/startup.ductscene"
  editor_camera_preset = "fps"
```

#### 5.3 构建和打包命令

```
duct-project build:
  封装 CMake 构建:
    1. 检查 CMakePresets.json 或自动生成 preset
    2. cmake --preset <config> -S . -B build/<config>
    3. cmake --build build/<config> --parallel
    4. 可执行文件输出到 build/<config>/my_game(.exe)
  
  配置:
    duct-project build --config debug
    duct-project build --config development
    duct-project build --config release
    duct-project build --config release --parallel 8

duct-project package:
  发布打包:
    1. duct-project build --config release  (先构建)
    2. duct-cook --input assets/ --output cooked/ --profile release  (planned)
    3. duct-pack --input cooked/ --output package/data.bundle       (planned)
    4. 复制可执行文件 + bundle 到 package/
    5. 可选: 创建安装程序 (NSIS / AppImage / Flatpak)
    
  输出结构:
    package/
    ├── my_game(.exe)          ← 可执行文件
    ├── data.bundle            ← 游戏资产
    ├── engine.toml            ← 引擎配置
    └── license.txt            ← 许可证

duct-project clean:
  - 删除 build/ 目录
  - 删除 cooked/ 目录
  - 删除 package/ 目录
  - 保留 assets/ 和 src/ (源文件)
```

---

### Planned Localization Tool (`duct-loc`)

Status: planned. Localization extraction/import/validation is not implemented as a CLI target yet.

```
duct-loc
  用法:
    duct-loc extract --source src/ --output strings.csv     // 提取所有 Key
    duct-loc import --csv strings_translated.csv --locale zh-CN  // 导入翻译
    duct-loc validate --locale zh-CN   // 检查缺失翻译
    duct-loc compare --locale en-US zh-CN   // 对比两种语言缺口
```

#### 6.1 字符串提取

```
duct-loc extract 详细流程:

  Stage 1 — 源码扫描:
    支持的语言: C++, Lua, TOML
    
    C++ 扫描 (AST 级):
      识别模式:
        _loc("string_key_here")          → 提取 "string_key_here"
        _loc_context("context", "key")   → 提取 ("context", "key")
        LOC("KEY")                       → 提取 "KEY"
      
      使用 Clang LibTooling (AST Matcher):
        match callExpr(
          callee(functionDecl(hasName("_loc"))),
          hasArgument(0, stringLiteral().bind("key"))
        ).bind("call")
      
      优点: 字符串拼接、宏展开等都会被正确解析
      避免: 正则表达式不能正确处理 C++ 的模板、宏等语法
    
    Lua 扫描 (AST 级):
      识别模式:
        loc("key")                       → 提取 "key"
        loc("key", {arg1, arg2})         → 提取 "key" + 参数占位
      
      使用 Lua 解析器 (sol2 内置)
    
    TOML/Config 扫描 (路径模式):
      识别模式:
        [ui.button_*]
        text = "..."
        tooltip = "..."
      
      提取所有 text/tooltip 值作为可本地化字符串
  
  Stage 2 — 字符串处理:
    去重: 相同 key → 只保留一次 (记录所有出现位置)
    上下文推断:
      - 文件名: "ui/main_menu.cpp" → context: "ui/main_menu"
      - 函数名: "DrawMainMenu()" → context: "ui/main_menu/DrawMainMenu"
      - 显式上下文: _loc_context("main_menu", "start_button") → context: "main_menu"
    
    占位符提取:
      _loc("score_display", score) → key: "score_display", placeholders: ["{0}"]
      _loc("item_named", itemName, itemCount) → placeholders: ["{0}", "{1}"]
  
  Stage 3 — CSV 输出:
    strings.csv 格式:
      key,context,source_file,source_line,en_US,zh_CN,ja_JP,comment
      main_menu.start,"ui/main_menu",src/ui/main_menu.cpp,42,"Start Game",,,Main menu start button
      main_menu.options,"ui/main_menu",src/ui/main_menu.cpp,45,"Options",,,
      main_menu.quit,"ui/main_menu",src/ui/main_menu.cpp,48,"Quit",,,
      hud.score,"ui/hud",src/ui/hud.cpp,30,"Score: {0}",,,Displays current score
      hud.health,"ui/hud",src/ui/hud.cpp,35,"Health: {0}/{1}",,,Current/Max health
    
    特性:
      - en_US 列自动填充为源码中的默认字符串
      - 空列 = 待翻译 (供翻译人员填写)
      - comment 列供翻译人员参考上下文
```

#### 6.2 翻译导入与校验

```
duct-loc import:
  从翻译好的 CSV 导入到引擎字符串表:

  输入: strings_translated.csv (翻译人员填写的完整 CSV)
  
  处理:
    1. 解析 CSV: 跳过 header 行, 读取每行的 key + 各 locale 列
    2. 转义处理: CSV → 内部字符串 (处理引号、换行符)
    3. 编译为 .ductlang (引擎内部二进制格式):
       ┌─────────────────────────────────┐
       │  String Table Header            │
       │    locale: "zh_CN"              │
       │    entryCount: 1247             │
       ├─────────────────────────────────┤
       │  Hash Index (FNV-1a):           │
       │    hash("main_menu.start") → idx│
       │    hash("main_menu.options")→idx│
       │    ...                          │
       ├─────────────────────────────────┤
       │  String Entries:                │
       │    { key, text, placeholders }  │
       │    ...                          │
       └─────────────────────────────────┘
    
    4. 写入 cooked/localization/zh_CN.ductlang

duct-loc validate:
  检查翻译完整性:

  检查项:
    1. 缺失翻译: key 在源文件中但 CSV 中某 locale 列为空
    2. 占位符不一致: 源字符串有 {0}, {1} 但翻译缺少一个
    3. 空翻译: 翻译字符串为空或仅空白
    4. Key 不存在: CSV 中有 key 但源码中已被删除 (过时翻译)
    5. 重复 key: 同一 key 出现多次（冲突）
  
  输出:
    [WARN]  hud.ammo: missing translation for zh_CN
    [WARN]  hud.score: placeholder mismatch (source: "{0}", zh_CN: "Score")
    [WARN]  ui.old_button: key no longer exists in source (stale)
    [ERROR] 3 warnings, 0 errors
  
  退出码:
    0: 所有翻译完整且有效
    1: 有缺失翻译或警告 (CI 中可视为 warning)
    2: 有错误的占位符或格式问题 (CI 中可视为 error)

duct-loc compare:
  对比两种语言的覆盖率和差异:

  输出:
    Locale Comparison: en_US vs zh_CN
    ═══════════════════════════════════
    Total keys in source:     1247
    en_US complete:           1247 (100.0%)
    zh_CN complete:           1189 ( 95.3%)
    Missing in zh_CN:           58
    Placeholder mismatch:        3
    Stale keys in zh_CN:         0
    
    Top missing contexts:
      ui/options/graphics:    12 missing
      ui/options/audio:        8 missing
      gameplay/weapons:        5 missing
```

#### 6.3 翻译记忆与模糊匹配

```
翻译记忆 (Translation Memory, TM):

  数据结构:
    TM 引擎维护键值对记忆库:
      memory: HashMap<(sourceText, sourceLocale), HashMap<targetLocale, targetText>>
  
  工作流程:
    1. duct-loc extract 时:
       遍历所有翻译, 将 (en_US_text, target_locale) → translation 存入 TM
    
    2. 新增字符串时:
       在 TM 中查找相同 sourceText:
         if found with exact match → 自动填充 (en_US 值相同, 翻译可直接复用)
         if not found → 留空 (待翻译)
    
    3. 字符串修改时 (模糊匹配):
       检测: 源文本变化但相似度高 (Levenshtein distance / difflib ratio)
         "Score: {0}" → "Score: {0} pts" (相似度 88%)
         → 标记为 Fuzzy Match, 提示翻译人员审查
    
    TM 存储:
      .ductlocmem (JSON 格式, 可跨项目共享)
      {
        "memory": [
          {
            "source": "Start Game",
            "zh_CN": "开始游戏",
            "ja_JP": "ゲーム開始",
            "context": "ui/main_menu",
            "last_used": "2026-04-27"
          },
          ...
        ]
      }

duct-loc tm-export / tm-import:
  导出/导入翻译记忆库:
    duct-loc tm-export --output memory.json
    duct-loc tm-import --input memory.json --merge  // 合并到现有 TM
```

---

### Planned Asset Validator (`duct-validate`)

Status: planned. Current validation coverage lives in tests and resource/importer checks. A
standalone `duct-validate` CLI remains future work and must consume the project asset database,
import graph, cook outputs, or pack manifest according to their respective contracts.

```
duct-validate
  输入: 资产文件或目录
  输出: 验证报告

用法:
  duct-validate --input assets/ --all
  duct-validate --input cooked/textures.bundle --type texture
  duct-validate --input assets/ --strict         // 严格模式 (warnings as errors)
  duct-validate --input assets/ --output report.json  // JSON 格式输出
```

**功能**: 离线和 CI 中的资产完整性验证工具，在 Cook/Pack 前发现资产管线问题。

#### 7.1 验证检查项

```
完整验证检查列表:

  1. AssetId 完整性检查:
     - 所有资源 AssetId 不为空、不重复
     - AssetId 格式合法 (canonical UUID)
     - 交叉引用: 所有依赖 AssetId 都存在于 project asset database/import graph 或 pack manifest 中
     - 悬垂引用: 引用已删除或不存在资源的 AssetId → ERROR
       示例: Material "brick_wall" 引用 Texture AssetId "xxx-yyy"
             但 Texture "xxx-yyy" 不存在 → ERROR: Dangling reference
  
  2. 材质完整性检查:
     - 必需的纹理槽已填充:
       - PBR Material: albedo, normal, roughness, metallic (至少 albedo 必需)
       - Unlit Material: albedo
     - 纹理类型匹配:
       - Albedo 槽 → sRGB 纹理 (验证格式)
       - Normal 槽 → BC5 或线性 RGB 纹理 (验证格式)
       - Roughness/Metallic/AO 槽 → 单通道或 BC4 纹理
     - Shader 引用有效: 引用的 Shader 已编译并存在
  
  3. 网格完整性检查:
     - 顶点数据完整: Position 必需, Normal/UV/Tangent 按需
     - 索引范围有效: 所有索引 < vertexCount
     - 材质槽引用有效: 所有 Material AssetId 存在
     - 包围体合理: AABB 不退化 (min < max), Sphere 半径 > 0
     - LOD 链连续: LOD0 > LOD1 > LOD2 (三角形数递减)
     - Meshlet 数据有效 (若使用): 所有 meshlet 的 vertex/primitive 索引有效
  
  4. 纹理格式检查:
     - 分辨率合理: 2 的幂次 (POT) 或至少 4 的倍数
     - 格式支持: BC1/BC3/BC4/BC5/BC6H/BC7/RGBA8
     - Mip 链完整: Mip count == floor(log2(max(w,h))) + 1
     - 文件大小合理: 不超过 GPU 最大纹理尺寸 (如 16384)
       Warning: "skybox.hdr" is 16384x16384, exceeds recommended max (8192)
  
  5. 音频有效性检查:
     - 采样率有效: 44100, 48000, 96000 (引擎支持的采样率)
     - 声道数有效: 1 (mono), 2 (stereo), 4 (quad), 6 (5.1)
     - 时长合理: > 0s, < 3600s (1 小时)
     - 文件头解析成功: 不是损坏或无格式数据
  
  6. Shader 有效性检查:
     - SPIR-V 模块可解析 (spirv-val 成功)
     - 入口点存在: "main" 函数存在于指定 stage
     - Descriptor 布局兼容: 不与引擎 Bindless/PerFrame 布局冲突
     - Push Constant 大小: <= maxPushConstantsSize (平台查询)
  
  7. 依赖图完整性检查:
     - 无循环依赖 (Tarjan's SCC 算法)
     - Hard 依赖全部可解析
     - 依赖类型匹配 (Material 槽 → Texture 类型等)
  
  8. 命名约定检查 (可选, --strict 模式):
     - 文件名符合 snake_case 约定
     - 纹理后缀: _albedo, _normal, _roughness, _metallic, _ao, _emissive
     - 无特殊字符: 空格、中文、Unicode (少数例外)
```

#### 7.2 验证报告格式

```
人类可读输出 (默认):
  duct-validate --input assets/
  
  Asset Validation Report
  ═══════════════════════
  Scanned:    247 assets (142 textures, 45 meshes, 32 materials, 18 shaders, 10 audio)
  Passed:     239
  Warnings:     5
  Errors:       3
  
  Errors:
  ────────
  [E001] Material "enemy_wall.ductmat" references missing Texture AssetId: 550e8400-xxxx
         File: assets/materials/enemy_wall.ductmat:12 (albedo slot)
  
  [E002] Mesh "broken_building.fbx" has 18 indices exceeding vertexCount (index 1042 >= 1024)
         File: assets/models/broken_building.fbx (processed as AssetId: 550e8400-yyyy)
  
  [E003] Circular dependency detected:
         A.ductmat → B.ductmat → C.ductmat → A.ductmat
         Files: assets/materials/A.ductmat, B.ductmat, C.ductmat
  
  Warnings:
  ─────────
  [W001] Texture "skybox_stars.png" is 12288x12288, large texture may impact loading time
         File: assets/textures/skybox_stars.png
  
  [W002] Texture "icon_small.ducttex" has non-power-of-two dimensions: 150x90
         File: cooked/textures/ui/icon_small.ducttex
  
  [W003] Audio "epic_bgm.ogg" is 58 minutes long, consider splitting
         File: assets/audio/epic_bgm.ogg
  
  [W004] Shader "old_effect.frag" uses deprecated extension: VK_EXT_xxx
         File: shaders/vfx/old_effect.frag
  
  [W005] Material "debug_mat.ductmat" missing normal map (recommended for PBR)
         File: assets/materials/debug_mat.ductmat
  
  Exit Code: 1 (errors found)

机器可读输出 (--output report.json):
  {
    "summary": {
      "scanned": 247,
      "passed": 239,
      "warnings": 5,
      "errors": 3,
      "by_type": {
        "texture": {"scanned": 142, "errors": 0, "warnings": 2},
        "mesh": {"scanned": 45, "errors": 1, "warnings": 0},
        "material": {"scanned": 32, "errors": 2, "warnings": 1},
        "shader": {"scanned": 18, "errors": 0, "warnings": 1},
        "audio": {"scanned": 10, "errors": 0, "warnings": 1}
      }
    },
    "issues": [
      {
        "severity": "error",
        "code": "E001",
        "category": "dependency",
        "message": "Material references missing Texture AssetId",
        "file": "assets/materials/enemy_wall.ductmat",
        "line": 12,
        "detail": {
          "material_guid": "550e8400-xxxx",
          "missing_texture_guid": "550e8400-yyyy",
          "slot": "albedo"
        }
      },
      ...
    ]
  }
```

---

### Planned Performance Profiler Tool (`duct-profile-replay`)

Status: planned. Tracy capture analysis and regression reports are future tooling.

```
duct-profile-replay
  输入: Tracy 捕获文件 (.tracy)
  输出: HTML 报告 / 对比报告

用法:
  duct-profile-replay --input capture.tracy --output report.html
  duct-profile-replay --compare before.tracy after.tracy --output diff.html
  duct-profile-replay --input capture.tracy --summary           // 命令行摘要
  duct-profile-replay --input capture.tracy --flamegraph        // 生成火焰图
```

**功能**: 离线分析 Tracy profiler 数据，生成可视化报告，支持性能回归检测。

#### 8.1 功能详解

```
duct-profile-replay --input capture.tracy --output report.html:

  分析内容:
    1. 帧时间分析:
       - 平均帧时间、P50/P95/P99 百分位帧时间
       - 帧时间分布直方图
       - 帧时间热力图 (时间轴 x 帧号, 颜色 = 帧时间)
    
    2. Zone 分析 (CPU):
       - Top N 热点函数 (按总耗时排序)
       - 热点调用栈 (合并相同调用栈的 Zone)
       - Zone 时间占比饼图或树图
       - 每个 Zone 的统计: min, max, avg, P50, P95, count
    
    3. GPU 分析:
       - GPU 时间线 (与 CPU 时间线对齐)
       - GPU Queue 利用率
       - GPU 显存分配/释放时间线
       - GPU 最大显存使用
    
    4. 内存分析:
       - 内存使用时间线 (CPU + GPU)
       - 内存分配热点 (按次数、按大小)
       - 内存泄漏检测 (分配-释放不匹配)
    
    5. 线程分析:
       - 所有线程时间线可视化
       - 线程空闲率
       - 上下文切换次数 (如果 Tracy 采样了)
    
    6. Frame Graph 分析 (引擎特定):
       - 每个 Render Pass 的 GPU 耗时
       - Pass 依赖链可视化
       - Barrier 开销分析
  
  HTML 报告特性:
    - 交互式火焰图 (点击放大/缩小/搜索)
    - 帧选择器: 点击异常帧查看详情
    - Zone 搜索: 按函数名搜索
    - 过滤器: 按线程、按 Zone 名、按耗时范围

duct-profile-replay --compare before.tracy after.tracy:

  对比分析:
    自动匹配:
      - 同一帧号、同一 Zone 名称
      - 同一线程、同一 GPU Pass
    
    对比指标:
      对于每个匹配的 Zone:
        - 耗时变化: +2.3ms (+15%)  [红色]  性能退化
        - 耗时变化: -1.2ms (-8%)   [绿色]  性能改善
        - 新增 Zone: +3 个 (之前不存在)  [黄色]
        - 移除 Zone: -2 个 (之后不存在)  [灰色]
    
    回归检测阈值:
      --regression-threshold 5%     // 耗时增加超过 5% 标记为回归
      --regression-threshold 1ms    // 绝对耗时增加超过 1ms 标记为回归
      --regression-threshold 5%,1ms // 两个条件都满足才标记
    
    对比报告:
      Performance Comparison: before.tracy vs after.tracy
      ═══════════════════════════════════════════════════
      Frame time:
        Before:  Avg 12.3ms (P95 16.1ms)
        After:   Avg 14.7ms (P95 19.2ms)
        Change:  +2.4ms (+19.5%)  ← REGRESSION DETECTED
      
      Top regressions:
        Zone                    Before    After     Delta    %
        ──────────────────────────────────────────────────────
        CullLights              1.2ms     3.1ms     +1.9ms   +158%
        ShadowMapPass           2.3ms     3.0ms     +0.7ms   +30%
        ParticleUpdate          0.5ms     0.7ms     +0.2ms   +40%
      
      Top improvements:
        Zone                    Before    After     Delta    %
        ──────────────────────────────────────────────────────
        BVHBuild                2.1ms     1.4ms     -0.7ms   -33%
        TextureUpload           0.8ms     0.3ms     -0.5ms   -63%
      
      New zones in after:
        + FrustumCullingGPU     (0.3ms)   -- GPU-based culling added
      
      Removed zones (was in before):
        - FrustumCullingCPU     (0.4ms)   -- Replaced by GPU version

duct-profile-replay --input capture.tracy --summary:

  终端摘要 (无 HTML):
    Tracy Capture Summary: capture.tracy
    ═══════════════════════════════════
    Duration:     32.5 seconds
    Frames:       1947 (@ 60fps target)
    
    Frame Time:   Avg 11.8ms | P50 11.2ms | P95 14.3ms | P99 22.1ms
    Frame Rate:   Avg 59.2fps | Min 45.3fps | Max 60.0fps
    Dropped:      12 frames (0.6%)
    
    CPU Time Top 5:
      1. SceneRenderer::Render      2.1ms (17.8%)
      2. ECS::UpdateSystems         1.8ms (15.3%)
      3. Physics::Step              1.5ms (12.7%)
      4. Culling::FrustumCull       1.2ms (10.2%)
      5. Animation::Update           0.9ms ( 7.6%)
    
    GPU Time Top 5:
      1. ShadowPass                 1.8ms (15.3%)
      2. GBufferPass                1.5ms (12.7%)
      3. LightingPass               1.2ms (10.2%)
      4. PostProcessPass            0.9ms ( 7.6%)
      5. VFXPass                    0.6ms ( 5.1%)
    
    Memory:     CPU Peak 487MB | GPU Peak 1.2GB
    GPU Queue:  Graphics 78% | Compute 45% | Transfer 12%
```

---

## 通用设计

This section is a planned shared CLI contract unless a tool-specific current v0 section says
otherwise. Current `duct_asset_importer` has its own implemented argument set and reporting
behavior above.

### CLI 框架

```
Planned shared options:
  --help          帮助信息
  --verbose       详细输出
  --quiet         静默模式
  --config        配置文件路径
  --platform      目标平台 (windows/linux)
  --log-file      日志文件输出
```

### 错误处理

```
Planned shared exit codes:
  0: 成功
  1: 一般错误（参数错误、文件未找到）
  2: 资产处理错误（格式不支持、损坏）
  3: 平台不支持

错误输出: stderr
进度输出: stdout (可重定向)
```

### 并行处理

Planned Asset Cooker 利用 future Job System 并行处理多个资产（每文件一个 Job）。当前
`duct_asset_importer` 不是完整 cook scheduler。

### 工具配置

#### 共享工具配置 (`.duct-tool.toml`)

Planned CLI 工具共享统一的配置文件，避免重复指定相同参数。当前 v0 importer 不要求
`.duct-tool.toml`。

```
.duct-tool.toml (项目根目录或 ~/.config/duct/tools.toml):

  [global]
  platform = "windows"           # 默认目标平台
  verbose = false                # 默认日志级别
  jobs = 6                       # 默认并行 Job 数 (0 = 自动)
  log_file = "logs/tools.log"    # 日志文件 (默认 stderr)
  
  [paths]
  assets = "assets/"             # 源资产目录
  cooked = "cooked/"             # Cook 输出目录
  shaders = "shaders/"           # Shader 源文件目录
  output = "output/"             # 通用输出目录
  intermediate = "temp/"         # 临时文件目录
  
  [cook]
  compression = "bc7"            # 纹理压缩默认格式
  max_texture_size = 4096        # 纹理最大分辨率
  mip_filter = "lanczos3"        # Mipmap 过滤算法
  audio_quality = 0.8            # 音频质量 (0.0-1.0)
  audio_sample_rate = 48000      # 音频采样率
  incremental = true             # 默认启用增量 Cook
  
  [shader]
  target = "vulkan1.3"           # 目标图形 API
  spv_version = "spv1.6"         # SPIR-V 版本
  optimization = "performance"   # 优化级别: debug | size | performance
  include_paths = [
    "engine/shaders/common",
    "engine/shaders/pbr",
    "engine/shaders/post_process",
  ]
  define = { MAX_LIGHTS = "16", SHADOW_MAP_SIZE = "2048" }
  
  [pack]
  compression = "zstd"           # 压缩算法
  compression_level = 3          # 压缩级别
  split_size = "2GB"             # 分卷大小
  encrypt = false                # 默认不加密
  alignment = 4096               # 数据对齐 (字节)
  
  [validate]
  strict = false                 # 严格模式 (warnings as errors)
  check_naming = false           # 检查命名约定
  allowed_non_pot_textures = true # 允许非 2 的幂纹理 (UI 常用)
  
  [profile]
  regression_threshold = "5%"    # 性能回归检测阈值
  html_report = true             # 默认生成 HTML 报告
  
  [locale]
  source_locale = "en_US"        # 源语言
  target_locales = ["zh_CN", "ja_JP", "ko_KR", "de_DE", "fr_FR"]
  translation_memory = ".ductlocmem"  # 翻译记忆文件
```

#### 配置加载优先级

```
配置加载顺序 (后加载的覆盖前面的):

  1. 工具内置默认值
     → 硬编码在工具中的最低优先级默认值
  
  2. 全局配置: ~/.config/duct/tools.toml
     → 用户级别, 适用于所有项目
  
  3. 项目配置: <project_root>/.duct-tool.toml
     → 项目级别, 覆盖全局配置
  
  4. 通过 --config <path> 指定的配置文件
     → 最高优先级 (非 env-var) 配置
  
  5. 环境变量 (最高优先级):
     DUCT_TOOLS_PLATFORM=linux
     DUCT_TOOLS_JOBS=8
     DUCT_TOOLS_COOK_COMPRESSION=bc1
     DUCT_TOOLS_PACK_SPLIT_SIZE=4GB
     
     环境变量命名规则: DUCT_TOOLS_<SECTION>_<KEY> (大写, 下划线分隔)
     值类型: 字符串 (与 TOML 中一致, 工具自行解析)
  
  6. 命令行参数 (最终覆盖):
     --platform linux          覆盖 .duct-tool.toml 中的 platform
     --compression bc1          覆盖 .duct-tool.toml 中的 cook.compression
     --jobs 8                  覆盖 .duct-tool.toml 中的 global.jobs
```

---

## CI/CD 集成

### 完整 CI 流水线

Status: planned example. Current CI/build integration should continue to use repository CMake/CTest
presets and the implemented importer/test targets. The example below becomes valid only after
`duct-validate`、`duct-project`、`duct-shaderc`、`duct-cook`、`duct-pack` and
`duct-profile-replay` exist. Platform-specific configure/build setup comes from the
[current CI](../../../.github/workflows/ci.yml); no aggregate tools target is currently implemented.

```yaml
# GitHub Actions 完整流水线
name: Duct Engine CI

on:
  push:
    branches: [main, develop]
  pull_request:
    branches: [main]

jobs:
  # Stage 1: 静态检查与验证
  validate:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      
      # Planned tools require their own implemented targets and platform-specific setup.
      # Follow the current repository CI when that implementation is available.
      
      - name: Validate Assets
        run: duct-validate --input assets/ --all --strict --output report.json
      
      - name: Validate Shaders
        run: duct-validate --input shaders/ --type shader
      
      - name: Check Localization
        run: |
          duct-loc extract --source src/ --output strings.csv
          duct-loc validate --locale zh_CN
          duct-loc validate --locale ja_JP
      
      - name: Upload Validation Report
        if: always()
        uses: actions/upload-artifact@v4
        with:
          name: validation-report
          path: report.json
  
  # Stage 2: 构建与 Cook
  build:
    needs: validate
    strategy:
      matrix:
        platform: [windows, linux]
        config: [debug, release]
    runs-on: ${{ matrix.platform == 'windows' && 'windows-latest' || 'ubuntu-latest' }}
    steps:
      - uses: actions/checkout@v4
      
      - name: Build Engine
        run: duct-project build --config ${{ matrix.config }}
      
      - name: Compile Shaders
        run: |
          duct-shaderc --input shaders/ --output cooked/shaders/ \
            --all-variants \
            --config .duct-tool.toml \
            --platform ${{ matrix.platform }}
      
      - name: Cook Assets
        run: |
          duct-cook --input assets/ --output cooked/ \
            --platform ${{ matrix.platform }} \
            --only-changed
        timeout-minutes: 30  # Cook 超时保护
      
      - name: Pack Bundle
        run: |
          duct-pack --input cooked/ --output release/game.bundle \
            --split 2GB --compression-level 7
      
      - name: Upload Build Artifacts
        uses: actions/upload-artifact@v4
        with:
          name: build-${{ matrix.platform }}-${{ matrix.config }}
          path: |
            build/${{ matrix.config }}/
            release/
  
  # Stage 3: 测试与性能
  test:
    needs: build
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      
      - name: Download Build Artifacts
        uses: actions/download-artifact@v4
        with:
          name: build-windows-debug
      
      - name: Run Unit Tests
        run: ctest --preset debug --output-on-failure
      
      - name: Run Performance Test
        run: |
          ./build/debug/tests/benchmark/duct_bench --capture-tracy perf.tracy
          duct-profile-replay --input perf.tracy --output perf_report.html
      
      - name: Compare with Baseline
        if: github.event_name == 'pull_request'
        run: |
          # 下载基线性能数据 (main 分支最近一次)
          gh run download --name perf-baseline --dir baseline/
          duct-profile-replay --compare baseline/perf.tracy perf.tracy \
            --output perf_diff.html \
            --regression-threshold 5%,1ms
      
      - name: Check Performance Regression
        if: github.event_name == 'pull_request'
        run: |
          # 解析对比结果, 有回归时失败
          duct-profile-replay --compare baseline/perf.tracy perf.tracy \
            --check-regression  # 返回非零退出码如果有回归
      
      - name: Upload Performance Reports
        if: always()
        uses: actions/upload-artifact@v4
        with:
          name: performance-reports
          path: |
            perf_report.html
            perf_diff.html
  
  # Stage 4: 打包与发布
  package:
    needs: test
    if: github.ref == 'refs/heads/main' && github.event_name == 'push'
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      
      - name: Package Release
        run: |
          duct-project package --platform windows --config release
          duct-project package --platform linux --config release
      
      - name: Create Release
        uses: softprops/action-gh-release@v2
        with:
          files: |
            package/duct-engine-windows.zip
            package/duct-engine-linux.tar.gz
```

### 退出码约定

Planned shared exit-code policy:

| 退出码 | 含义 | CI 行为 |
|--------|------|--------|
| 0 | 成功完成 | 继续 |
| 1 | 一般错误 (参数、文件未找到) | 失败并报告 |
| 2 | 资产处理错误 (格式、损坏) | 失败 (阻塞发布) |
| 3 | 平台不支持 | 跳过 (非阻塞) |
| 4 | 验证警告通过 (--strict 模式下存在警告) | 可选失败 |
| 5 | 性能回归检测到 (duct-profile-replay --check-regression) | 可选失败 |

### CI 并行执行策略

Planned CI strategy:

```
CI 中工具链的并行执行:

  可并行的 Stage:
    (同一 Stage 内可并行):
    
    Stage 1 (并行):
      - duct-validate (assets)
      - duct-validate (shaders)
      - duct-loc validate (zh_CN)
      - duct-loc validate (ja_JP)
      - duct-loc validate (ko_KR)
    
    Stage 2 (并行 per-platform):
      - duct-shaderc (windows)
      - duct-shaderc (linux)
      - duct-cook (windows, after shaderc)
      - duct-cook (linux, after shaderc)
    
    Stage 3 (并行 per-test-suite):
      - Unit Tests (15 个测试可执行文件)
      - Integration Tests
      - Protocol Tests
    
    并行加速:
      使用 CI Matrix 策略 + 依赖 (needs) 控制执行顺序
      共享构建产物 (upload/download-artifact) 避免重复构建
      工具自身使用 --jobs N 进行进程内并行
```

### CI 输出格式

Planned output policy:

```
所有工具支持两种输出格式:

  人类可读 (默认, 终端):
    - 颜色高亮 (通过 --color auto|always|never 控制)
    - 进度条 (通过 --progress bar|dots|none 控制)
    - 表格格式 (对齐的文本表格)
    - 自动检测: 交互终端 → auto; CI 管道 → never
  
  机器可读 (--output-format json, CI 中自动启用):
    - JSON 格式输出到 --output <file> 或 stdout
    - 严格 schema (可通过 JSON Schema 验证)
    - 包含所有细节 (人类可读输出可能截断)
    - 退出码中编码的摘要信息
    
  CI 自动检测:
    环境变量检测:
      if (CI == "true" || GITHUB_ACTIONS == "true" || GITLAB_CI == "true"):
        --output-format json
        --color never
        --progress none
        --log-file <specified>  // CI 日志可能截断 stdout
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| Keep current importer/dev tooling separate from cook/pack/project tooling | Current v0 produces import sidecars and `.ductmanifest` metadata; shipping bundles and project workflows need the planned contracts in 06a-06d. |
| CLI 工具而非 GUI | CI/CD 友好、可脚本化、可远程执行 |
| 增量 Cook | 大型项目全量 Cook 可能数小时 |
| 统一错误码 | 脚本化判断成功/失败 |
| 独立于编辑器 | 编辑器依赖 CLI，而非反向 |
| 资产级并行 Cook (Job System) | 多核 CPU 利用率最大化；拓扑排序处理依赖链 |
| 多输入增量检测 | mtime 只适合快速预检；source hash、settings hash、tool/schema version、external dependency hash 和输出完整性共同决定是否重 cook |
| 取消与恢复支持 | 数小时级 Cook 不能因中断而全部重来；保存进度到 Cook Cache |
| Watch 模式 + Debounce | 编辑器频繁保存，合并事件避免多余的 Cook 触发 |
| shaderc + DXC 双前端 | GLSL 用 shaderc (Google 官方, 成熟)；HLSL 用 DXC (Microsoft 官方, HLSL 2021 支持) |
| SPIR-V 编译期反射 (SPIRV-Cross) | 运行时无需手动配置 Bind Group Layout；引擎启动时自动生成 PSO 所需的所有 Layout |
| Include 依赖图 + 增量 Shader 编译 | 修改 1 个共有头文件只重编译受影响的 Shader (3 个而非 150 个) |
| 逐资源独立压缩 (非整 Bundle) | 运行时按需解压单个资源；内存映射友好 (Blob 边界已知) |
| 类型+大小排序 (Bundle) | 大块对齐；同类型集中 → 按需加载某类型时 I/O 连续 |
| Bundle 内建 O(1) 索引 | Source AssetId/runtime artifact entry 需要即时查找；debug name hash 只能作为辅助索引，避免路径/名称成为持久身份 |
| VFS 透明切换 (Loose vs Bundle) | 开发阶段用 Loose Files (迭代快)；发布阶段用 Bundle (分发好)；引擎无感知 |
| 模板系统 (FPS/TPS/RTS/Blank) | 新项目立即可用；模板包含预设的 System、Component、目录结构 |
| .duct-tool.toml 统一配置 | 避免每个命令重复指定相同参数 (路径、平台、压缩选项等) |
| 配置加载优先级链 | 默认 < 全局 < 项目 < --config < 环境变量 < CLI 参数；灵活且可覆盖 |
| AST 级字符串提取 (非正则) | C++ 宏/模板/拼接无法用正则可靠匹配；Clang AST Matcher 保证提取完整和正确 |
| 翻译记忆 (TM) + 模糊匹配 | 减少重复翻译工作；字符串修改后有相似度匹配提示 |
| duct-validate 资产验证 | 在 Cook/Pack 之前发现 AssetId 悬垂、格式错误、循环依赖；CI 中提前失败 |
| duct-profile-replay 离线分析 | Tracy 实时捕获 + 离线分析分离；HTML 报告可存档和分享；对比模式检测性能回归 |
| CI 管道分阶段 (Validate→Build→Test→Package) | 快速失败：验证阶段发现错误就不再执行后续阶段；节省 CI 时间 |
| 机器可读 + 人类可读双输出 | CI 使用 JSON 自动化解析；开发者终端使用彩色表格 |
| CI 自动检测 (环境变量) | 开发者无感知：本地自动彩色+进度条，CI 自动 JSON+无颜色 |

---

## 被依赖

- `15-build-system.md` — CMake 构建这些 CLI 工具
- `28-testing.md` — CI 使用 CLI 工具

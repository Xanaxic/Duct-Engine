# Batch RF-17 — Static Render Extensions and Public API Graduation Spec

> **Status**：direction anchor — implementation deferred
> **Architecture authority**：
> [`ADR-0003`](../adr/0003-render-stack-scene-pipeline-and-extension-boundaries.md) and
> [`Render Stack Architecture Convergence Plan`](render-stack-architecture-convergence-plan.md)
> **Depends on**：RF-16 and the graduation gates in §4
> **Scope**：future static-linked/cook-time render extension descriptors、validation、lifecycle and
> selective public API graduation。
> **Language**：Chinese

## 1. 当前裁决

RF-17 不得现在开工实现通用 plugin runtime。

原因不是 Duct 放弃可扩展渲染，而是当前只有少量真实实现，尚不足以证明长期 contract：

- one product pipeline family: Forward；
- current geometry migration source: Traditional indexed；
- one formal material model: StandardPBR；
- current Sky path: HDRI/environment v0；
- narrow overlays: analytic grid + selection outline；
- one importer family and limited cook/runtime closure。

在这个阶段创建：

```text
PluginManifest
PluginRegistry
ExtensionDomain
full lifecycle state machine
dynamic loading host
universal RenderFeature interface
```

只会把一个实现的私有形状搬进公共注册函数，并过早冻结错误 API。

RF-17 保留方向，但只有 §4 的真实消费者门槛满足后，才允许拆成可执行子批次。

## 2. 长期目标

成熟后的 Duct render extensions应支持：

```text
static/source-linked module
  -> versioned extension descriptor
  -> build/cook integration
  -> dependency/capability validation
  -> RenderStackResolver
  -> ResolvedRenderStack
  -> pipeline instance creation
  -> RenderScene / technique / pass / material contributions
```

Built-ins与third-party static extensions应共享：

- descriptor schema；
- identity/version/dependency validation；
- capability/semantic declaration；
- cook/shader/package integration；
- diagnostics；
- active-frame structural mutation restrictions。

它们不必共享一个不现实的稳定 binary C++ ABI。

## 3. 非目标

- 不支持runtime rendering路径中的`LoadLibrary`、`dlopen`或任意动态卸载。
- 不建立untrusted plugin sandbox。
- 不把extension降级成global callback list。
- 不允许extension直接修改render_core/pipeline private state。
- 不允许active frame注册、卸载或重解结构性stack。
- 不要求每个domain都使用同一个base class。
- 不把whole-pipeline replacement立即公开。
- 不让当前Overlay API成为所有render extensions的入口。
- 不把`None`、Disabled、stub、test double或lab算作真实第二实现。
- 不在没有真实cook/runtime consumer时创建新engine static library。

## 4. 启动门槛

RF-17只有在以下全部满足后才能进入实现：

### 4.1 Render Stack foundation

- `RenderStackAsset`最小结构真实存在。
- `RenderStackResolver`能生成immutable、versioned、hashed `ResolvedRenderStack`。
- dependency/conflict/cardinality/semantic/fallback validation有产品路径与negative tests。
- editor/debug可以检查resolved结果。

### 4.2 Multiple real domain implementations

至少存在：

- 两个真实SkyModel：HDRI + Procedural；
- 两个真实geometry techniques：Traditional + GPU-driven indexed；
- 第三个Mesh Shader route若RF-16已完成则作为额外验证；
- 多个真实PostChain passes：至少Tonemap + Bloom；
- 两个真实material models或一个正式Material extension slice：StandardPBR + Toon/Unlit；
- 两个明显不同的first-party Render Stack：ReferencePbrDesktop + StylizedDesktop。

### 4.3 One complex cross-domain feature

至少一个first-party复杂Feature真实闭合：

```text
Water / Terrain / Cloud / equivalent
```

它必须覆盖：

- Scene component/schema；
- import/cook；
- RenderScene persistent state；
- one or more domain techniques/passes；
- shaders/material integration；
- semantic dependencies；
- editor settings；
- diagnostics/golden/performance evidence。

只有这种消费者才能验证module-level extension contract，而不是把“Feature”误写成AddPass回调。

### 4.4 Product evidence

- Vulkan + D3D12适用性明确。
- build/cook/runtime路径真实。
- no-silent-fallback。
- active-frame mutation规则已有测试。
- shader variant/performance成本可观察。

## 5. Extension domains

成熟后可分别毕业的domain包括：

- RenderScene processor；
- geometry technique；
- material model/compiler；
- shadow technique；
- indirect-lighting contribution；
- reflection contribution；
- SkyModel；
- Atmosphere technique；
- post/reconstruction pass；
- shared renderer service；
- debug/editor overlay；
- shader package；
- asset importer/cook contribution；
- whole pipeline provider（internal until separately graduated）。

每个domain必须有自己的cardinality、lifecycle、semantic与compatibility contract。不要建立一个
`ExtensionDomain`字符串加任意void pointer的万能注册表。

## 6. Future descriptor model

当门槛满足时，定义最小descriptor family：

### 6.1 Common metadata

- `RenderExtensionId`
- `RenderExtensionVersion`
- `DeclaringModuleId`
- `BuildIntegrationMode`
- `LifecycleCompatibility`
- `SupportedPipelineFamilies`
- `SupportedViewPurposes`
- `RequiredRhiCapabilities`
- `RequiredSemanticContracts`
- `ProvidedSemanticContracts`
- `Dependencies`
- `Conflicts`
- `CookSchemaVersions`
- `ShaderPackageIds`
- `ValidationSuites`

### 6.2 Domain-specific descriptor

Common metadata不得取代domain-specific contract。例如：

- Geometry descriptor声明item/material/pass participation。
- Material descriptor声明compiler/cook/pass variants。
- Sky descriptor声明background/environment-lighting/atmosphere语义。
- Post descriptor声明input/output/history/order。
- Shared service descriptor声明scope与single-producer rules。

### 6.3 Manifest timing

如果未来需要一个source/static module manifest，它用于：

- build/cook discovery；
- dependency/version validation；
- packaging；
- tooling/display。

它不意味着runtime动态加载。Shipping runtime可消费cook后的resolved descriptor table，而不是解析
tool-only manifest或加载未知binary。

## 7. Lifecycle policy

不预先实现十一态通用plugin状态机。先按真实owner定义最小生命周期：

```text
Discovered at build/cook
  -> Validated
  -> Included in ResolvedRenderStack
  -> Instance created with pipeline/scene
  -> Active
  -> Drained
  -> Destroyed
```

Rules:

- structural registration在pipeline instance创建前完成。
- active frame不可新增/移除required extension。
- pipeline recreation必须先drain相关frames/resources。
- persistent RenderScene processor与per-pipeline technique的destroy顺序分别定义。
- shader hot reload是tooling-owned transaction，不等于extension unload。
- whole pipeline replacement继续由现有runtime provider owner控制。

如果未来真实需求要求更细状态，再从真实失败/ownership场景扩展；不为理论完整性先造状态。

## 8. Public API graduation levels

### Level 1 — stable authoring/config surface

优先公开：

- material parameters；
- shader authoring；
- LookProfile；
- Sky/Environment assets；
- render settings；
- fullscreen/post effect authoring；
- debug views。

### Level 2 — advanced static extension source API

在门槛满足后选择性公开：

- RenderFeatureModule descriptors；
- RenderScene processors；
- domain techniques；
- post passes；
- material compiler/model extension；
- semantic requests；
- diagnostics hooks。

### Level 3 — whole pipeline replacement

保持engine-internal SPI，直到至少两个真实whole pipelines共同验证：

- scene/view input；
- lifecycle；
- output；
- diagnostics；
- cook/material compatibility；
- editor integration。

Public source compatibility、binary ABI与dynamic loading是三件不同的承诺，必须分别裁决。

## 9. Error handling

未来实现必须显式失败于：

- duplicate/incompatible extension identity；
- version range mismatch；
- dependency cycle/missing dependency；
- domain cardinality conflict；
- missing required RHI capability；
- missing/incompatible semantic producer；
- unsupported pipeline family/view purpose；
- cook/schema/shader package mismatch；
- required validation suite failure；
- extension visible before validation/resolution；
- registration after pipeline instance creation；
- unload/removal while active frames or resources remain；
- extension access concrete private state outside its granted contract。

Optional downgrade只可由`ResolvedRenderStack`中的预先声明策略发生。

## 10. Tests required when activated

- descriptor parse/validation；
- identity/version ranges；
- dependency ordering/cycle rejection；
- domain cardinality；
- semantic producer/consumer resolution；
- pipeline/view compatibility；
- static built-in and static third-party-equivalent module paths；
- cook/package inclusion；
- required extension failure aborts setup；
- active-frame registration/removal rejection；
- drain/destroy ordering；
- no private-header dependency；
- no runtime dynamic loading；
- first-party complex feature through same model；
- two first-party stacks resolve independently。

Candidate targets only after implementation is admitted：

```text
duct_test_render_extension_descriptor
duct_test_render_stack_resolver
duct_test_render_extension_lifecycle
duct_test_render_extension_cook
duct_test_render_extension_boundaries
```

Do not create empty targets now merely to reserve names。

## 11. Verification when activated

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure --no-tests=error -R "^duct_test_render_(extension|stack)"
python tools/check_include_boundaries.py
archmap check
archmap generate
archmap check --generated
pytest tools/archmap/tests
git diff --check
```

## 12. Acceptance criteria

RF-17 can only close when：

- extension descriptors are domain-specific and resolver-consumed；
- built-ins use the same validation/resolution path where contract shape is genuinely shared；
- runtime rendering remains static-linked/cook-time；
- no extension mutates private render core state；
- no active-frame structural registration/unload；
- two first-party stacks and one complex feature prove the model；
- failures are diagnostic and setup-visible；
- public graduation level is explicit for each surface；
- whole-pipeline replacement remains internal unless separately proven。

## 13. Stop conditions

Stop immediately if：

- implementation starts before §4 gates。
- a universal callback list is proposed。
- runtime dynamic loading is introduced。
- only one implementation backs a new registry。
- current Forward/Traditional private types leak into public descriptors。
- `RenderOverlayPass` is renamed and expanded into a generic RenderFeature。
- common metadata replaces domain-specific contracts。
- `None`/Disabled/test doubles are used to claim second implementation。
- a full plugin ABI/lifecycle is built before source/static extension requirements are known。
- active frame can observe registry mutation。
- tool/cook manifest parsing becomes a shipping runtime dependency。

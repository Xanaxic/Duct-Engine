# Duct Engine — UI Vendor Matrix

> 性质：长期人读治理账本。记录 Duct Engine 接入的第三方 UI 库的 owner module、license、
> integration mode、include boundary 等强制性字段。**不触发 archmap**，但被 §19.4 compile-boundary
> 测试引用作为验收红线。
>
> 创建日期：2026-06-23
> 历史来源：E6 UI Vendor Stack Audit。当前以本矩阵为准，不再依赖已归档计划作为活跃输入。
>
> **更新规则**：每次集成新 vendor 库的 PR 合入时，必须回填该库的 `Pinned version / commit` 和
> `Verification test` 字段，并在后续 PR 的 compile-boundary 测试中引用本矩阵的 include boundary 规则。

---

## 强制 Include-Boundary 规则（R1–R8）

> 以下规则是 E6 及后续所有 PR 引入第三方 UI 库时的硬性红线。后续 PR 的 §19.4 compile-boundary
> 测试据此验收。

| 规则 | 内容 |
|------|------|
| R1 | 第三方 UI 头文件只出现在 owner adapter 模块的 implementation（`.cpp`），不进 public header |
| R2 | 第三方 UI 库只负责绘制和交互 |
| R3 | Duct 自己负责 identity / document / command / undo / serialization / project ownership |
| R4 | 第三方 UI 库不得决定持久化格式 |
| R5 | 第三方 UI 库不得决定 AssetId / SceneEntityId / GraphNodeId / DocumentId |
| R6 | 每个 vendor adapter 至少有编译测试或 smoke test（在引入它的 PR 落地） |
| R7 | vendor 更新必须独立 review（不与功能改动混在一个 PR） |
| R8 | Dear ImGui native headers are private to `duct_dgui` / `duct_imgui_backend`; product editor layers consume DGUI semantic contracts and opaque handles, never ImGui directly |

### Owner → Include Boundary 映射（E6 范围内）

| Vendor | Allow Include (public/private) | Forbid Include |
|--------|-------------------------------|----------------|
| Dear ImGui | `duct_dgui` / `duct_imgui_backend` implementation and their explicit tests only | all product-facing editor modules and app code |
| FreeType | `duct_imgui_backend`（font atlas） | 任何其它模块 |
| stb_image | `duct_imgui_backend`（backend-owned editor icon atlas PNG decode, implementation `.cpp` only） | public header、非 backend engine 模块、runtime-app、editor-app、tests |
| ImGuizmo | `duct_dgui`（private implementation only） | every current product-facing module |
| ImViewGizmo | `duct_dgui`（private ViewManipulate implementation only） | every current product-facing module |

---

## Part A — E6 Full-Audit 库

> 以下库是 E6 真正集成的 vendor，全部字段已填满。license / owner / boundary 无 TBD 占位。

### 1. Dear ImGui (Docking)

| 字段 | 值 |
|------|-----|
| Name | Dear ImGui |
| Purpose | Immediate-mode editor UI |
| Source | https://github.com/ocornut/imgui |
| Pinned version / commit | v1.92.8（active vcpkg dependency tree: `imgui:x64-windows@1.92.8`；`IMGUI_VERSION_NUM == 19280`） |
| License | MIT |
| Integration mode | vcpkg（`imgui::imgui` target，features: `freetype`, `docking-experimental`） |
| CMake target | `duct_imgui_backend`（backend owner）；`imgui::imgui`（vcpkg 提供） |
| Public include boundary | Native ImGui headers are private to `duct_dgui` / `duct_imgui_backend`; DGUI public headers expose only Duct-owned tokens, handles, and semantic draw contracts |
| Owning Duct module | `duct_imgui_backend` |
| Runtime dependency allowed | yes |
| Persistent data ownership | Duct owns identity / document / command / serialization / project ownership |
| Replacement strategy | DGUI is the replacement seam: a future native UI backend can change without changing widgets, surfaces, or app workflow |
| Known limitations | Project Manager 仍显式使用 `MultiViewportPolicy::Disabled`；正式 Editor 通过 `ProductUiHost` 强制选择 `Required`，并消费 managed Floating Tool Window 产品路径。docking-experimental 内部 API 非稳定，scripted lab 用 `IMGUI_VERSION_NUM == 19280` compile lock 强制升级时重新审查。Windows Vulkan/D3D12 的完整多显示器与 mixed-DPI 人工矩阵尚未认证；X11/Wayland 仍未验证，不能标 supported。 |
| Verification test | `duct_test_imgui_viewport_backend` 覆盖 Disabled/Required callbacks、typed faults、budgets 与 retirement；`duct_test_editor_product_ui_host` 锁定正式 Editor 的 Required 策略；Workspace Session/Product Path 测试覆盖 detach/redock 与宿主生命周期；`multi_window_lab` 保留双 backend foundation gate；`tools/check_include_boundaries.py` 持续校验 |

### 2. FreeType

| 字段 | 值 |
|------|-----|
| Name | FreeType |
| Purpose | TrueType 字体光栅化，供 ImGui font atlas 构建字形纹理 |
| Source | https://github.com/freetype/freetype |
| Pinned version / commit | v2.14.3（vcpkg baseline `freetype:x64-windows@2.14.3`，作为 imgui freetype feature 的传递依赖） |
| License | FTL（FreeType License）/ GPLv2 双许可；Duct 使用 FTL 条款 |
| Integration mode | vcpkg（imgui freetype feature 传递依赖，无独立 `find_package(freetype)`） |
| CMake target | `duct_imgui_backend`（font atlas 实现） |
| Public include boundary | `duct_imgui_backend` 的 font atlas 实现 `.cpp`；公共头文件不暴露 FreeType 类型 |
| Owning Duct module | `duct_imgui_backend` |
| Runtime dependency allowed | yes |
| Persistent data ownership | Duct owns identity / document / format |
| Replacement strategy | 可切换为 `stb_truetype`（public domain 单头文件）若 FreeType 许可证成为问题；当前无切换需求 |
| Known limitations | 当前仅用于默认 UI 字体光栅化；E7.4 editor icons 走 raster atlas，不走字体 glyph |
| Verification test | ImGui font atlas 构建 + UI 渲染 smoke（已存在） |

### 3. ImGuizmo

| 字段 | 值 |
|------|-----|
| Name | ImGuizmo |
| Purpose | 3D transform gizmo（translate / rotate / scale），在 Duct viewport 中操作场景实体 |
| Source | https://github.com/CedricGuillemet/ImGuizmo |
| Pinned version / commit | `be8aa4aeab86b402701c8c1df011bd8cd776760b`（upstream marker: `v1.92.5 WIP`） |
| License | MIT |
| Integration mode | Vendored source in `extern/imguizmo/`, compiled only by the PRIVATE `duct_dgui` target |
| CMake target | `duct_dgui`（private implementation）；不建立独立 vendor target |
| Public include boundary | only `engine/ui/dgui/dgui_gizmo.cpp` may include `ImGuizmo.h`; no product header exposes vendor types |
| Owning Duct module | `duct_dgui` |
| Runtime dependency allowed | yes, behind DGUI only |
| Persistent data ownership | Duct owns identity / document / command / serialization。Gizmo 不决定 EntityId、Transform 序列化格式或 undo command 数据模型 |
| Replacement strategy | `Gizmo` remains the semantic widget contract; replacing the native implementation only changes DGUI private code |
| Known limitations | standard TRS and snap operations are wired; custom constraints remain future work |
| Verification test | UI architecture boundary checker; DGUI gizmo contract tests; editor tool semantic contract tests |

### 3b. stb_image

| 字段 | 值 |
|------|-----|
| Name | stb_image |
| Purpose | Decode backend-owned editor icon atlas PNGs into RGBA8 before RHI upload |
| Source | https://github.com/nothings/stb |
| Pinned version / commit | vcpkg baseline `stb` port（same dependency already listed in root `vcpkg.json`） |
| License | Public domain or MIT |
| Integration mode | vcpkg include directory via `find_package(Stb REQUIRED)`；`STB_IMAGE_IMPLEMENTATION` appears only in `engine/ui/imgui_backend/imgui_texture_asset.cpp` for this runtime boundary |
| CMake target | `duct_imgui_backend` |
| Public include boundary | `duct_imgui_backend` implementation `.cpp` only；public headers do not expose stb types |
| Owning Duct module | `duct_imgui_backend` |
| Runtime dependency allowed | yes, narrowly for backend-owned editor icon atlas PNG decode |
| Persistent data ownership | Duct owns icon role mapping, atlas paths, provenance, and runtime texture handle contracts |
| Replacement strategy | Replace `ImGuiTextureAsset` decoder implementation; keep backend desc paths and runtime texture descriptors stable |
| Known limitations | Runtime use is limited to editor icon atlas assets. General resource/asset image decoding remains importer/tooling-owned and must not move through this path. |
| Verification test | `duct_test_imgui_font_atlas` covers backend PNG decode/upload smoke; `tools/check_include_boundaries.py` allows only the `engine/ui/imgui_backend/imgui_texture_asset.cpp` exception |

### 4. ImGuizmo ViewManipulate

| 字段 | 值 |
|------|-----|
| Name | ImGuizmo ViewManipulate |
| Purpose | Viewport 右上角 orientation gizmo（坐标轴指示器），显示当前相机方向 |
| Source | https://github.com/CedricGuillemet/ImGuizmo（同一 `ImGuizmo.h/.cpp` 内的 `ViewManipulate` API） |
| Pinned version / commit | `be8aa4aeab86b402701c8c1df011bd8cd776760b`（same as ImGuizmo） |
| License | MIT（与 ImGuizmo 同一仓库，同一许可证） |
| Integration mode | `ViewManipulate` is compiled in the same vendored source and called only by the PRIVATE DGUI gizmo seam |
| CMake target | `duct_dgui`（private implementation） |
| Public include boundary | only DGUI private implementation may include `ImGuizmo.h` |
| Owning Duct module | `duct_dgui` |
| Runtime dependency allowed | yes, behind DGUI only |
| Persistent data ownership | Duct owns identity / document / format |
| Replacement strategy | DGUI owns the native orientation-gizmo seam; editor widgets expose only the typed draw descriptor |
| Known limitations | click-to-switch-view camera command routing remains future work |
| Verification test | UI architecture boundary checker; DGUI gizmo contract tests |

---

## Part B — 未来边界登记

> 以下库不在 E6 集成。只登记 owner module + 用途 + 计划集成批次，**不做 full audit**。
> version/commit/license/integration mode 字段留空，标注 "pin at integration time"。
> 集成 PR 合入时，将对应条目升级到 Part A 并填满所有字段。

| Name | Purpose | Owning Duct module | 计划集成批次 |
|------|---------|-------------------|-------------|
| ImPlot | Plotting / debug / profiler 图表 | `duct_editor_widgets` 或 `duct_debugging_ui` | E14（Profiler / Debugging UI） |
| imnodes | Node graph UI（material / blueprint / behavior graph 画布） | `duct_editor_graph` | E11（Graph Editor Foundation） |
| ImSequencer | Timeline / sequencer 编辑 | `duct_editor_timeline` | E13（Timeline / Sequencer Foundation） |
| GraphEditor | Graph editor 参考实现或替代画布 | `duct_editor_graph` | E11（Graph Editor Foundation） |
| ImThemes | Theme authoring / reference（主题可视化编辑/生成） | `duct_ui_theme` | **非运行时依赖**。只作离线参考，不进入 Duct CMake / vcpkg |
| Raster icon atlas source updates | Replacement of generated `/engine/ui/icons/duct_editor_icons.png` from checked-in source SVGs when product art changes | `duct_imgui_backend` + `duct_ui_runtime` | 随产品视觉更新；必须更新 `resources/source/design/{brand,icons/<size>}/` source SVG 与 `editor_icons.manifest.json`，并重新生成 atlas、role header、manifest header 与 provenance |
| File dialog 候选 | Asset Browser / Open / SaveAs 原生文件对话框 | 待定 | E8（Asset Browser + Thumbnail Cache） |
| Custom Duct Widgets | Duct 自定义 editor widget（search bar / asset field / property widgets 等） | `duct_editor_widgets` | 随用随加 |

---

## 现状核对记录（2026-06-23）

> 以下为执行 PR 0 时对代码库 vendor 现状的核对结果，用于比对 plan §5.4 初版矩阵是否存在 drift。

| 检查项 | 现状（代码/CMake/vcpkg） | 初版矩阵（plan §5.4） | drift? |
|--------|------------------------|---------------------|--------|
| ImGui 版本 | v1.92.8（active dependency tree `imgui:x64-windows@1.92.8`，header `IMGUI_VERSION_NUM == 19280`） | plan 未 pin 版本 | 无冲突。本矩阵填入当前真实版本；旧 build tree 中的 1.92.7 不作为 active dependency truth |
| ImGui vcpkg features | `freetype`, `docking-experimental`（`vcpkg.json:27-29`） | plan §5.4 列 "freetype / docking-experimental" | **一致** |
| FreeType 接入方式 | imgui freetype feature 传递依赖；无独立 `find_package(freetype)`；版本 v2.14.3 | plan 将其列为独立 vendor | **drift**：本矩阵如实记录传递依赖关系，不照抄 plan 的"独立 vcpkg 项"描述 |
| `editor_widgets` 现状 | `Gizmo` / `ViewGizmo` / `ViewportRect` are Duct-owned semantic contracts; no native ImGui/ImGuizmo dependency; PUBLIC depends on `duct_ui_runtime` + `duct_ui_theme`, PRIVATE on `duct_dgui` | plan §5.4 未提及 | **drift 已闭合**：本矩阵记录当前真实依赖与 DGUI boundary |
| vcpkg manifest | 根 `vcpkg.json`：imgui 含 `freetype` + `docking-experimental` features | plan 从 vcpkg 获得 | **一致** |
| ImGuizmo / ViewManipulate | 已 vendored upstream `ImGuizmo.h/.cpp`，pin 到 `be8aa4aeab86b402701c8c1df011bd8cd776760b` | plan 已列为 editor vendor | 无冲突 |

所有 drift 项已在矩阵中用真实值，未照抄 plan 初版描述。

---

## 后续提示

- **Raster icon atlas**：runtime raster atlas 已接入，role mapping/source pipeline 由
  `resources/source/design/{brand,icons/<size>}/`、manifest、generated headers 和 provenance
  管理。后续更换图标集时更新 source SVG 与
  `resources/source/design/editor_icons.manifest.json`，运行
  `python tools/ui_icon_atlas/build_editor_icon_atlas.py` 重新生成 atlas、role header、manifest header、
  provenance 与相关测试，不回退到字形编号路径或手写 UV 表。图标资产交付规格见
  [ui-icon-asset-standards.md](ui-icon-asset-standards.md)。
  已批准的双色吸附图标采用同一 atlas 内的白色主体/细节蒙版，绘制时分别 tint；不引入额外
  runtime SVG 解码依赖或纹理生命周期。Viewport 的五个布局 SVG 同样登记稳定角色、生成 1x / 2x atlas，并经
  `Canvas::AddIcon` 绘制；Surface 和控件不接收自绘图标回调。
- **E11–E14（Graph / Timeline / Profiler 等）**：集成对应 vendor 时，各自按本矩阵的 R1–R8 规则
  和字段模板做 full audit，将条目从 Part B 升级到 Part A。

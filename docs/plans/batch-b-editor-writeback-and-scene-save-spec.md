# Batch B — Editor 写回 + dirty 跟踪 + Scene 保存（可执行 spec）

> **面向 agent 执行者：** 使用 superpowers:subagent-driven-development（推荐）或 superpowers:executing-plans，按任务逐步实施。步骤使用复选框（`- [ ]`）语法跟踪。
>
> **本 spec 是 [`batch-a-dual-execution-domains-spec.md`](batch-a-dual-execution-domains-spec.md) 路线图中 "B" 条目的完整可执行版本。** A（双执行域）是它的前置——本计划假设 A 已落地（simulation 域写入权威 `Transform`）。

**目标：** 把 reflection 从「显示元数据」升级为「修改运行时状态」，并让编辑器编辑能进入持久化 scene 文件。具体：用户在 Inspector 中改一个属性（如 Transform.position）→ 写回 ECS 存储 + 标记该实体 `TransformDirty`（使 A 的 render 域下一帧重刷 `LocalToWorld`）+ 置编辑器 dirty 标志；File → Save 将 scene 经生产级 `SceneSerializer::Save`（v4）写盘；Save 成功后 dirty 清零。

**架构：** 现有 Inspector 链路是**全 const**（`ComponentInspectorRegistry` 返回 `const void*`、`InspectorPanel::Draw` 接收 `const SceneWorld&`、`PropertyRenderer::DrawComponent` 接收 `const void*`）。这是 v0 的有意设计，**本计划不破坏它**。取而代之，新增一条**并行的、显式命名的 mutable accessor 路径**（`ComponentEditorRegistry`，返回 `void*`）—— 与 A「新增第二个 scheduler，而非搬迁 render scheduler」同构。dirty 标志 + scene 文件路径状态由 `EditorRenderPath::Impl` 持有（与现有 `reflection`/`selection` 同层），Save 动作经新增主菜单条触发。

**技术栈：** C++20、EnTT-backed ECS（`duct::ecs`）、ImGui、gtest（`duct_add_gtest`）、CMake。构建/测试通过 `tools/run_with_watchdog.ps1` + `tools/with_msvc_env.ps1`（本地 agent 验证使用 NMake preset）。

---

## 设计决策（开始前必读）

> 这些决策基于 **2026-06-15 逐行读源码核实**的事实，不从 A 的路线图笔记推断。路线图笔记中的个别陈述（如「`editor_reflection_context.cpp` 仅注册 const accessor」）经核实为方向性描述——实际代码已注册 const accessor，但写回需要的 mutable accessor **不存在**，必须新增。

1. **不破坏 read-only 契约，新增并行 mutable registry。** 现有 `ComponentInspectorRegistry`（`engine/ecs/component_inspector_registry.h:42`）的 `Accessor` 返回 `Result<const void*>`，内部包 `World::GetComponent<T>() const`；`GetInstance` 签名锁死 `const World&`。改它会让「Inspector 是只读」这一不变量失效，并污染 `tests/unit/ecs/test_component_inspector_registry.cpp` 已固化的 8 条契约。**新增独立文件 `engine/ecs/component_editor_registry.h/.cpp`**（同 `duct_ecs` target、同 `duct::ecs` 命名空间，但独立 TU——见 Task 1 文件结构定稿）中的 `ComponentEditorRegistry`，镜像只读 registry 的 API 但返回 `void*`，包 `World::GetComponent<T>()`（非 const 重载，`engine/ecs/world.h:74,161` 已存在）。错误契约一字不差地复刻只读版（`ComponentTypeNotFound` / 空 view / `EntityNotFound`）。

2. **`PropertyRenderer` 新增可写重载，保留只读重载。** 现有 `DrawComponent(const ComponentTypeDesc&, const void*, const TypeRegistry&)` 不变。新增 `DrawComponent(const ComponentTypeDesc&, void* instance, const TypeRegistry&, WriteCallback)`——`WriteCallback` 在每帧某个 widget 的值实际被用户改写时回调（携带 `PropertyInfo&` + 新值 buffer），由 `InspectorPanel` 路由到 `PropertyInfo::SetRawValue` + dirty 标记。**理由：** renderer 是纯 UI 层（见其头注释「不依赖 ECS/Scene」）；把「写回 ECS」这件事通过回调交给上层，保持 renderer 可单元测试、不引入对 `World` 的依赖。

3. **写回必须经过 `PropertyInfo::SetRawValue`。** `PropertyInfo::SetValue<T>` / `SetRawValue`（`engine/core/reflection/type_registry.h:121,137` + impl `type_registry.cpp:163-185`）已处理 `CanWrite()` 检查、null 检查、`OffsetTrivialCopy`/`Callback` 两条 accessor 路径。**不要**绕过它直接写 offset——会丢失 `ReadOnly` hint 保护。核实：Transform 的三个属性经 `DUCT_PROPERTY` → `MakePropertyAccessor`，`float3` 非算术 → `Callback` kind，getter+setter 都已挂（`reflection_registry.h:232`、`type_registry.h:228`）。所有已反射属性天然可写，无需新增 accessor 元数据。

4. **写回 Transform 后必须重新标记 dirty。** 这是与 A 的接合点。A 的 `VelocityIntegrator` 已证明：写 `Transform.position` 不标 dirty → 位移不到 `LocalToWorld`（`batch-a-dual-execution-domains-spec.md` 设计决策 2）。Inspector 写回同样调 `SceneWorld::MarkTransformDirty(entity)`（`engine/scene/scene_world.h:48`，真实、已测）。**对非 Transform 属性的写回**（如 CameraComponent.fov）**不标 TransformDirty**——它是相机内部参数，渲染域自有消费路径。dirty 判定按属性语义路由，而非无脑全标。具体：本计划的 `InspectorPanel` 写回调里，**仅当被写属性属于 `Transform`（`typeHash == Transform::StaticTypeHash()`）时**调 `MarkTransformDirty`。这是最小、最不越权的判定。

5. **E4 enum 写回可直接做，无需新基础设施。** 路线图笔记把 enum 标为「陷阱 `[[editor-e4-enum-reflection-gap]]`」。核实：`EnumTypeDesc.values`（`EnumValueInfo{name, rawValue}` 向量）已存在；`GetRawValue(name)` / `GetName(rawValue)` 已实现（`type_registry.cpp:187-200`）；`ProjectionType` 的 enum metadata 经 `RegisterCameraReflection` 已注册（`editor_reflection_context.cpp:36`）。**所以 E4 不是元数据缺口，是纯渲染缺口**：现有 `DrawEnum` 用只读 `LabelText`（`property_renderer.cpp:184-186`）。可写路径把 `LabelText` 换成 `Combo`，从 `EnumTypeDesc.values` 拼名字数组、用 `GetRawValue` 反查回写。无前置 batch。

6. **dirty 标志 + scene 文件路径状态归属 `EditorRenderPath::Impl`。** 全仓 grep 确认：`engine/**` 与 `editor-app/**` 当前**零** dirty/scenePath/SaveAction 概念（2026-06-15 复核）。新增最小状态：`bool sceneDirty`、`std::filesystem::path scenePath`（首次 Save 走固定默认路径，见决策 7；不做文件对话框—— ImGui 无原生 file picker，原生 dialog 是 C 跨平台工程量，超出 B 范围）。`sceneDirty` 在「任一属性写回」时置 true；Save 成功置 false。

7. **Save 路径：固定默认路径，不做 file picker（YAGNI）。** 场景经 `SceneSerializer::Save(const SceneWorld&)` 序列化为 `std::vector<std::byte>`（`scene_serializer.h:21`），写出到 `resources/scenes/editor_default.scene`（与 `config/engine.toml` 同级的约定路径）。首次 Save 创建该文件；后续 Save 覆盖。**不做** Open/SaveAs 对话框、不做多场景 tab——这些依赖 file picker，是独立的后续 batch。本计划只证明「改属性 → 存盘 → 重启加载 → 改动还在」这条最小回路。

8. **范围外（不要构建）：** Undo/Redo、file picker / Open / SaveAs、多场景 tab、Gizmo、Asset Browser、editor world（编辑器 own entities）、Add/Remove Component UI、多选编辑、属性的 Range/Color/FilePick/AssetRef hint 渲染（`PropertyHints` 已定义但 renderer 尚未消费——B 不做，留 C）。

---

## 文件结构

| 文件 | 创建/修改 | 职责 |
|------|-----------|------|
| `engine/ecs/component_editor_registry.h` | 创建 | `duct::ecs::ComponentEditorRegistry`：mutable、type-erased accessor。**独立头文件**（不污染只读 registry 头），镜像只读 registry 的 API，返回 `void*`。模板便利方法在类内；非模板成员实现落 `.cpp`。 |
| `engine/ecs/component_editor_registry.cpp` | 创建 | `ComponentEditorRegistry` 非模板成员（`RegisterAccessor`/`GetInstance`/`Contains`）实现。 |
| `engine/ecs/CMakeLists.txt` | 修改 | 把 `component_editor_registry.h` + `.cpp` 加入 `duct_ecs` sources + `source_group`。 |
| `tests/unit/ecs/test_component_editor_registry.cpp` | 创建 | mutable accessor 契约测试（镜像 `test_component_inspector_registry.cpp` 全部 8 条 + 写回真的改了存储）。 |
| `tests/unit/ecs/CMakeLists.txt` | 修改 | 添加 `duct_test_component_editor_registry` target。 |
| `engine/ui/editor_ui/property_renderer.h` | 修改 | 新增 `PropertyWriteCallback`（返回 `Result<void>`）类型别名 + 可写 `DrawComponent` 重载。只读重载签名零变更。 |
| `engine/ui/editor_ui/property_renderer.cpp` | 修改 | 实现可写重载：移除 `BeginDisabled`，widget 值变化时经 `ReadValue` 读当前 → ImGui 编辑 → 若 ImGui 报 change 则调回调；回调返 `Err` 即停并传播。enum 走 `Combo`，含空 `values` 显式分支。 |
| `tests/unit/editor_ui/test_property_renderer.cpp` | 修改 | 新增可写重载的测试：改值触发 callback、callback 写回改了实例、enum Combo 改值。复用现有 `ImGuiFrameFixture`。 |
| `engine/ui/editor_framework/editor_reflection_context.h` | 修改 | 在 `EditorReflectionContext` 中新增 `ComponentEditorRegistry editorRegistry_` + `Editors()` accessor。 |
| `engine/ui/editor_framework/editor_reflection_context.cpp` | 修改 | `RegisterBuiltinComponents` 同时向 inspector registry（只读）和 editor registry（mutable）注册 Transform + CameraComponent。 |
| `tests/unit/editor_framework/test_editor_reflection_context.cpp` | 修改 | 新增：`Editors()` 对 Transform 返回 mutable 指针，写回改了 ECS 存储。 |
| `engine/ui/editor_panels/property_writeback.h` | 创建 | `duct::editor` 自由函数：`WriteReflectedProperty`（写回链路单一事实源，依 typeHash 决定是否标 dirty）+ `WriteBinaryFile`（save-to-disk IO + 错误契约，单一事实源，可单测）。 |
| `engine/ui/editor_panels/property_writeback.cpp` | 创建 | 两个自由函数实现。 |
| `engine/ui/editor_panels/inspector_panel.h` | 修改 | `Draw` 签名由 `const SceneWorld&` 改为 `SceneWorld&`（写回需非 const），新增默认 `bool* sceneModifiedOut = nullptr` 出参（每帧有写则 OR 置位，供 render path 持久化 dirty）。 |
| `engine/ui/editor_panels/inspector_panel.cpp` | 修改 | 用 `editorRegistry_` 取 mutable instance；per-component 写回调委托 `WriteReflectedProperty`；写回失败传播 `Err`；经出参上报 dirty。 |
| `engine/ui/editor_panels/CMakeLists.txt` | 修改 | 把 `property_writeback.h/.cpp` 加入 `editor_panels` sources + `source_group`。 |
| `tests/unit/editor_panels/test_inspector_panel.cpp` | 修改 | 新增写回测试：直接调产品 `WriteReflectedProperty`，断言 instance 真改 + Transform 标 dirty + 非 Transform 不标。 |
| `editor-app/app/editor_render_path.cpp` | 修改 | `Impl` 新增持久状态 `sceneDirty`/`scenePendingModified`/`scenePath`/`sceneSerializer`；`Create` 构造 serializer；`Tick` 把 inspector dirty 出参 latch 进 `sceneDirty` 并每帧画 menu；实现 `SaveSceneNow`/`DrawMainMenuBar`（File → Save，dirty 时启用）。 |
| `editor-app/app/editor_render_path.h` | 修改 | `EditorRenderPath` 私有区新增 `DrawMainMenuBar(EngineContext&)` 与 `SaveSceneNow(EngineContext&) -> Result<void>`（行为取 `EngineContext`，状态归 `Impl`——见 Task 5 架构定稿）。 |

**任务顺序：** Task 1（ComponentEditorRegistry）→ Task 2（PropertyRenderer 可写重载）→ Task 3（EditorReflectionContext 接入 editor registry）→ Task 4（InspectorPanel 写回 + dirty 上报）→ Task 5（editor render path：dirty 状态 + Save 菜单 + SceneSerializer 接线）→ Task 6（端到端 Save/Load 往返验证）。每个任务可独立提交。

---

### Task 1: ComponentEditorRegistry（mutable type-erased accessor）

只读契约的 mutable 镜像。纯增量；不碰 `ComponentInspectorRegistry` 的任何一行。落在 `duct_ecs`（与只读 registry 同 target，但 **独立文件**）。

> **文件结构定稿（修正早期草案的自相矛盾）：** 早期草案在文件表说「创建 `component_editor_registry.h`」，又在步骤里说「追加到 `component_inspector_registry.h`、无需改 CMake」——二者冲突，且测试 `#include "engine/ecs/component_editor_registry.h"` 会因头不存在而编译失败。**定稿：创建独立的 `component_editor_registry.h` + `.cpp`，加入 `duct_ecs` CMake。** 只读 registry 与 mutable registry 是两个正式边界，独立文件更干净，也符合「并行 mutable registry」的设计目标，并让测试 include 成立。

**文件：**
- 创建：`engine/ecs/component_editor_registry.h`
- 创建：`engine/ecs/component_editor_registry.cpp`
- 修改：`engine/ecs/CMakeLists.txt`（sources + `source_group` 各加两行）
- 修改：`tests/unit/ecs/CMakeLists.txt`
- 测试：`tests/unit/ecs/test_component_editor_registry.cpp`

- [ ] **Step 1: 编写失败测试**

创建 `tests/unit/ecs/test_component_editor_registry.cpp`（镜像 `test_component_inspector_registry.cpp` 的全部契约，外加「写回真改存储」）：

```cpp
// Unit tests for ecs::ComponentEditorRegistry (spec §Batch-B Task 1).
//
// Mirrors the read-only ComponentInspectorRegistry contract but asserts the
// mutable path: the returned pointer lets the caller write the live component,
// and writes are observed by a subsequent read.

#include "engine/ecs/component_editor_registry.h"
#include "engine/ecs/world.h"

#include "engine/core/error/error_code.h"

#include <cstdint>
#include <gtest/gtest.h>

using namespace duct;
using duct::ecs::ComponentEditorRegistry;
using duct::ecs::World;

namespace {

struct Health {
    std::int32_t current = 0;
    std::int32_t max = 0;
};

struct Tag {
    std::uint32_t value = 0;
};

constexpr std::uint64_t kHealthHash = 0xA11CE;
constexpr std::uint64_t kTagHash = 0xB0B;

} // namespace

TEST(ComponentEditorRegistry, RegisteredTypeReturnsMutableInstance) {
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Health>(entity, Health{.current = 7, .max = 10}).IsOk());

    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());
    EXPECT_EQ(view.Unwrap().typeHash, kHealthHash);

    // The crux of the mutable contract: writing through the returned pointer
    // mutates the live component storage, observable by a fresh read.
    auto* health = static_cast<Health*>(view.Unwrap().instance);
    ASSERT_NE(health, nullptr);
    health->current = 99;
    EXPECT_EQ(world.GetComponent<Health>(entity).Unwrap().get().current, 99);
}

TEST(ComponentEditorRegistry, UnregisteredTypeReturnsComponentTypeNotFound) {
    World world;
    ComponentEditorRegistry editor;
    auto entity = world.CreateEntity();

    auto view = editor.GetInstance(world, entity, kHealthHash); // never registered
    ASSERT_TRUE(view.IsErr());
    EXPECT_EQ(view.GetError(), ErrorCode::ComponentTypeNotFound);
}

TEST(ComponentEditorRegistry, ValidEntityWithoutComponentReturnsEmptyView) {
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity(); // exists, but has no Health
    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk()) << "missing component must be Ok, not Err";
    EXPECT_FALSE(view.Unwrap().IsPresent());
    EXPECT_EQ(view.Unwrap().instance, nullptr);
}

TEST(ComponentEditorRegistry, InvalidEntityPropagatesEntityNotFound) {
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.DestroyEntity(entity).IsOk()); // now stale

    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsErr());
    EXPECT_EQ(view.GetError(), ErrorCode::EntityNotFound);

    auto nullView = editor.GetInstance(world, ecs::EntityHandle::Null(), kHealthHash);
    ASSERT_TRUE(nullView.IsErr());
    EXPECT_EQ(nullView.GetError(), ErrorCode::EntityNotFound);
}

TEST(ComponentEditorRegistry, DuplicateRegistrationRejected) {
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());
    auto again = editor.RegisterComponent<Health>(kHealthHash);
    ASSERT_TRUE(again.IsErr());
    EXPECT_EQ(again.GetError(), ErrorCode::AlreadyExists);
}

TEST(ComponentEditorRegistry, ZeroHashAndEmptyAccessorRejected) {
    ComponentEditorRegistry editor;
    EXPECT_TRUE(editor.RegisterComponent<Health>(0).IsErr());
    EXPECT_TRUE(editor.RegisterAccessor(kTagHash, {}).IsErr());
}

TEST(ComponentEditorRegistry, IndependentOfReadOnlyRegistry) {
    // The mutable and read-only registries are independent types with independent
    // storage — registering on one does not register on the other.
    World world;
    ComponentEditorRegistry editor;
    ASSERT_TRUE(editor.RegisterComponent<Health>(kHealthHash).IsOk());

    auto entity = world.CreateEntity();
    ASSERT_TRUE(world.AddComponent<Health>(entity, Health{.current = 1}).IsOk());

    auto view = editor.GetInstance(world, entity, kHealthHash);
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());
    // Write through mutable path.
    static_cast<Health*>(view.Unwrap().instance)->current = 42;
    // Read-only path (separate registry) observes the same storage.
    EXPECT_EQ(world.GetComponent<Health>(entity).Unwrap().get().current, 42);
}
```

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_component_editor_registry`
预期：FAIL — 编译错误 `cannot open source file "engine/ecs/component_editor_registry.h"`（头与 target 均不存在）。

- [ ] **Step 3: 创建独立头文件 `component_editor_registry.h`**

创建 `engine/ecs/component_editor_registry.h`（独立、自包含；不改 `component_inspector_registry.h`）：

```cpp
#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"
#include "engine/ecs/world.h"

#include <cstdint>
#include <functional>
#include <unordered_map>

namespace duct::ecs {

/// A mutable, type-erased view of one component instance on one entity.
///
/// Identical layout to ComponentInstanceView, but `instance` is a MUTABLE
/// pointer. Distinct type so a read-only accessor can never accidentally supply
/// a mutable view (and vice versa). Same frame-local lifetime contract: the
/// pointer is borrowed into the World's storage and valid only until the World
/// is next mutated.
struct MutableComponentInstanceView {
    void* instance = nullptr;
    std::uint64_t typeHash = 0;

    [[nodiscard]] auto IsPresent() const noexcept -> bool { return instance != nullptr; }
};

/// Mutable foundation that lets non-template code (the editor Inspector) obtain
/// a WRITABLE component instance by its reflection type hash. Mirror of
/// ComponentInspectorRegistry, but the accessor returns void* and internally
/// wraps the non-const World::GetComponent<T>() (engine/ecs/world.h:74).
///
/// The read-only and mutable registries are deliberately separate classes in
/// separate files with separate storage: the read-only contract (Inspector
/// never mutates the scene) must not be weakened by sharing a map that hands
/// out mutable pointers.
///
/// Error contract (identical to ComponentInspectorRegistry):
///   * unregistered type hash      -> Err(ComponentTypeNotFound)
///   * valid entity, no component  -> Ok(empty view)
///   * invalid/stale entity        -> Err(EntityNotFound)
class ComponentEditorRegistry {
  public:
    /// Signature of a type-erased MUTABLE accessor: resolves the component on
    /// `entity` in `world`, returning a borrowed mutable pointer (or Ok(nullptr)
    /// when the entity lacks the component, or Err for an invalid entity).
    using Accessor = std::function<Result<void*>(World&, EntityHandle)>;

    /// Register a mutable accessor for the component identified by `typeHash`.
    /// Duplicate registration is rejected (AlreadyExists).
    [[nodiscard]] auto RegisterAccessor(std::uint64_t typeHash, Accessor accessor) -> Result<void>;

    /// Convenience: register the mutable accessor for component type `T`,
    /// wrapping the non-const World::GetComponent<T>().
    template <typename T>
    [[nodiscard]] auto RegisterComponent(std::uint64_t typeHash) -> Result<void> {
        return RegisterAccessor(typeHash, [](World& world,
                                             EntityHandle entity) -> Result<void*> {
            auto result = world.GetComponent<T>(entity);
            if (result.IsOk()) {
                return Result<void*>::Ok(static_cast<void*>(&result.Unwrap().get()));
            }
            if (result.GetError() == ErrorCode::ComponentRequired) {
                return Result<void*>::Ok(nullptr);
            }
            return Result<void*>::Err(result.GetError(), std::string(result.GetMessage()));
        });
    }

    /// Resolve the mutable component `typeHash` on `entity`.
    [[nodiscard]] auto GetInstance(World& world, EntityHandle entity,
                                   std::uint64_t typeHash) const -> Result<MutableComponentInstanceView>;

    [[nodiscard]] auto Contains(std::uint64_t typeHash) const noexcept -> bool;
    [[nodiscard]] auto GetCount() const noexcept -> std::size_t { return accessors_.size(); }

  private:
    std::unordered_map<std::uint64_t, Accessor> accessors_{};
};

} // namespace duct::ecs
```

> include 集与 `component_inspector_registry.h` 完全一致（`result.h` / `entity_handle.h` / `world.h` + `<cstdint>` / `<functional>` / `<unordered_map>`）——核实 `entity_handle.h` 实际路径为 `engine/core/identity/entity_handle.h`（与只读头一致）。

- [ ] **Step 4: 创建 `component_editor_registry.cpp`**

创建 `engine/ecs/component_editor_registry.cpp`（独立翻译单元，与头同名）：

```cpp
#include "engine/ecs/component_editor_registry.h"

namespace duct::ecs {

auto ComponentEditorRegistry::RegisterAccessor(std::uint64_t typeHash, Accessor accessor)
    -> Result<void> {
    if (typeHash == 0) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComponentEditorRegistry: typeHash must not be 0");
    }
    if (!accessor) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "ComponentEditorRegistry: accessor must not be empty");
    }
    if (accessors_.contains(typeHash)) {
        return Result<void>::Err(ErrorCode::AlreadyExists,
                                 "ComponentEditorRegistry: accessor already registered");
    }
    accessors_.emplace(typeHash, std::move(accessor));
    return Result<void>::Ok();
}

auto ComponentEditorRegistry::GetInstance(World& world, EntityHandle entity,
                                          std::uint64_t typeHash) const
    -> Result<MutableComponentInstanceView> {
    auto it = accessors_.find(typeHash);
    if (it == accessors_.end()) {
        return Result<MutableComponentInstanceView>::Err(
            ErrorCode::ComponentTypeNotFound,
            "ComponentEditorRegistry: no accessor registered for type hash");
    }
    auto resolved = it->second(world, entity);
    if (resolved.IsErr()) {
        return Result<MutableComponentInstanceView>::Err(resolved.GetError(),
                                                         std::string(resolved.GetMessage()));
    }
    return Result<MutableComponentInstanceView>::Ok(
        MutableComponentInstanceView{.instance = resolved.Unwrap(), .typeHash = typeHash});
}

auto ComponentEditorRegistry::Contains(std::uint64_t typeHash) const noexcept -> bool {
    return accessors_.contains(typeHash);
}

} // namespace duct::ecs
```

> 注：`GetInstance` 标 `const`（不改 map 结构），但持有的 `Accessor` 取 `World&`——「registry 自身不变，但它交出的指针可写」的语义与只读 registry 的 const 方法持非 const `std::function` 一致。

- [ ] **Step 5: 注册到 `duct_ecs` CMake**

`engine/ecs/CMakeLists.txt` 的 `duct_ecs` sources 列表中，在 `component_inspector_registry.cpp` 行之后加：

```cmake
    component_editor_registry.h
    component_editor_registry.cpp
```

镜像的 `source_group(TREE ...)` 块（若存在，列出相同文件）也加这两行。**核实** `engine/ecs/CMakeLists.txt` 中只读 registry 两文件的确切登记位置，按同样模式插入。

- [ ] **Step 6: 添加测试 target**

在 `tests/unit/ecs/CMakeLists.txt` 中，在 `duct_test_component_inspector_registry` 块之后追加：

```cmake
duct_add_gtest(duct_test_component_editor_registry
    SOURCES test_component_editor_registry.cpp
    LIBS
        duct_ecs
    LABELS unit
)
```

- [ ] **Step 7: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_component_editor_registry`
预期：PASS — 7 个测试。**关键断言**：`RegisteredTypeReturnsMutableInstance` 中写回后被 `GetComponent` 读出 `99`，证明 mutable 路径真的改了 ECS 存储。

- [ ] **Step 8: 回归只读 registry 未被破坏**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_component_inspector_registry`
预期：PASS — 原 8 条契约全绿，证明只读路径一字未动。

- [ ] **Step 9: 提交**

```bash
git add engine/ecs/component_editor_registry.h engine/ecs/component_editor_registry.cpp engine/ecs/CMakeLists.txt tests/unit/ecs/test_component_editor_registry.cpp tests/unit/ecs/CMakeLists.txt
git commit -m "feat(ecs): add ComponentEditorRegistry mutable type-erased accessor"
```

---

### Task 2: PropertyRenderer 可写重载

把 renderer 从「只读渲染」扩展为「可选写回」。只读 `DrawComponent` 重载零变更（向下兼容所有现有调用与测试）。新增的重载接收 mutable `void*` + 一个 `WriteCallback`，在 ImGui widget 报告值变化时回调。

**WriteCallback 签名约定**：`std::function<Result<void>(const core::PropertyInfo& prop, const void* newValue)>`。上层（InspectorPanel）在回调里调 `prop.SetRawValue(...)`（renderer 不直接写——保持 renderer 不依赖「写回策略」，见设计决策 2）。回调返回 `Result<void>`：真实写回链路（`SetRawValue`、`MarkTransformDirty`）是 fallible，callback 必须能报错；`DrawComponent` 在 callback 返回 `Err` 时立即停止并传播该 `Err`（禁止 silent fallback）。

**文件：**
- 修改：`engine/ui/editor_ui/property_renderer.h`
- 修改：`engine/ui/editor_ui/property_renderer.cpp`
- 修改：`tests/unit/editor_ui/test_property_renderer.cpp`

- [ ] **Step 1: 编写失败测试**

在 `tests/unit/editor_ui/test_property_renderer.cpp` 末尾追加可写测试。**复用文件顶部已有的辅助**：`MakeFloat3ComponentDesc()`（行 79）、`MakeEnum16ComponentDesc(enumHash)`（行 96）、`MakeSignedShortModeEnumDesc(enumHash)`（行 138）——这些是文件里 **已存在** 的工厂，不要新造也不要改名。`ImGuiFrameFixture` 同样已在文件顶部。

```cpp
// ── Writeable DrawComponent overload (spec §Batch-B Task 2) ─────────────────
// 复用文件顶部已有的 MakeFloat3ComponentDesc / MakeEnum16ComponentDesc /
// MakeSignedShortModeEnumDesc / ImGuiFrameFixture —— 不新增工厂。

TEST(PropertyRendererWriteable, Float3NoInputDoesNotInvokeCallback) {
    ImGuiFrameFixture frame;

    duct::math::float3 instance{1.0F, 2.0F, 3.0F};
    const auto desc = MakeFloat3ComponentDesc();
    duct::core::TypeRegistry typeRegistry;

    duct::editor_ui::PropertyRenderer renderer;
    int callbackCount = 0;
    auto cb = [&callbackCount](const duct::core::PropertyInfo&,
                               const void*) -> duct::Result<void> {
        ++callbackCount;
        return duct::Result<void>::Ok();
    };

    // Headless ImGui synthesizes no input, so no widget reports an edit.
    auto result = renderer.DrawComponent(desc, &instance, typeRegistry, cb);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(callbackCount, 0); // contract: renderer never spuriously reports dirty
}

TEST(PropertyRendererWriteable, NullInstanceIsInvalidData) {
    ImGuiFrameFixture frame;
    const auto desc = MakeFloat3ComponentDesc();
    duct::core::TypeRegistry typeRegistry;
    duct::editor_ui::PropertyRenderer renderer;
    auto cb = [](const duct::core::PropertyInfo&, const void*) -> duct::Result<void> {
        return duct::Result<void>::Ok();
    };

    auto result = renderer.DrawComponent(desc, /*instance=*/nullptr, typeRegistry, cb);
    ASSERT_TRUE(result.IsErr());
    EXPECT_EQ(result.GetError(), duct::ErrorCode::InvalidData);
}

TEST(PropertyRendererWriteable, EnumComboNoInputDoesNotInvokeCallback) {
    ImGuiFrameFixture frame;

    constexpr std::uint64_t kEnumHash = 0xE0E0;
    duct::core::TypeRegistry typeRegistry;
    ASSERT_TRUE(typeRegistry.RegisterEnum(MakeSignedShortModeEnumDesc(kEnumHash)).IsOk());
    const auto desc = MakeEnum16ComponentDesc(kEnumHash);

    // The enum-backed component instance: a 2-byte underlying value. Use the same
    // sample layout MakeEnum16ComponentDesc describes (see the read-only test that
    // already drives it at line ~188).
    std::uint16_t instance = 0;
    duct::editor_ui::PropertyRenderer renderer;
    int callbackCount = 0;
    auto cb = [&callbackCount](const duct::core::PropertyInfo&,
                               const void*) -> duct::Result<void> {
        ++callbackCount;
        return duct::Result<void>::Ok();
    };

    auto result = renderer.DrawComponent(desc, &instance, typeRegistry, cb);
    ASSERT_TRUE(result.IsOk());
    EXPECT_EQ(callbackCount, 0);
}
```

> **核实点：** 上面 `instance` 的具体类型（`duct::math::float3` / `std::uint16_t`）必须与 `MakeFloat3ComponentDesc` / `MakeEnum16ComponentDesc` 描述的组件布局（offset + size）一致——读 `test_property_renderer.cpp:79-160` 确认这些工厂描述的实例形状，按其实际定义对齐 `instance` 的声明。若工厂描述的是一个含命名字段的 `struct`，用那个 struct。

> **测试策略说明（重要）：** ImGui 在无真实输入设备注入时不会报告 widget 编辑。因此这些 renderer 测试 **不** 断言「用户键入后回调触发」——那需要 ImGui Test Engine（仓库未集成）。它们断言 **契约结构**：(a) 可写重载编译且接受返回 `Result` 的 callback；(b) null instance → `InvalidData`；(c) 无输入时回调不误触发（防回归：renderer 不能每帧无脑报 dirty）。**写回真的改存储 + 错误传播** 由 Task 4 的 `WriteReflectedProperty` 测试覆盖（真实 ECS World，直接驱动写回链路）。这是诚实划分：renderer 测「不误报 + 编译契约」，集成路径测「真写回 + 真报错」。

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_property_renderer`
预期：FAIL — 编译错误 `no matching function for call to 'DrawComponent'`（4 参数可写重载不存在）。

- [ ] **Step 3: 扩展 `property_renderer.h`**

在 `PropertyRenderer` 类中，**保留**现有只读 `DrawComponent`，新增可写重载 + callback 类型别名：

```cpp
namespace duct::editor_ui {

/// Callback fired by the writeable DrawComponent overload when a property's
/// value is changed through its ImGui widget within a single Draw call.
/// `prop` is the reflected property being written; `newValue` points to a
/// buffer of `prop.size` bytes holding the new value. The callee owns the write
/// (typically PropertyInfo::SetRawValue) — the renderer does not write storage.
/// Returns Result<void>: the real writeback path (SetRawValue, MarkTransformDirty)
/// is fallible, so the callback MUST be able to report failure. DrawComponent
/// stops and propagates the first Err (no silent fallback).
using PropertyWriteCallback =
    std::function<Result<void>(const core::PropertyInfo& prop, const void* newValue)>;

class PropertyRenderer {
  public:
    // Existing read-only overload — unchanged.
    [[nodiscard]] auto DrawComponent(const core::ComponentTypeDesc& desc, const void* instance,
                                     const core::TypeRegistry& typeRegistry) -> Result<void>;

    /// Writeable overload: like the read-only one, but widgets are editable and,
    /// when a widget reports a changed value this frame, `onWrite` is invoked
    /// with the new value buffer. If `onWrite` returns Err, DrawComponent stops
    /// iterating and returns that Err. `instance` must point at a live, mutable
    /// component instance for the duration of the call.
    [[nodiscard]] auto DrawComponent(const core::ComponentTypeDesc& desc, void* instance,
                                     const core::TypeRegistry& typeRegistry,
                                     const PropertyWriteCallback& onWrite) -> Result<void>;

  private:
    // ... (no new state; renderer is stateless)
};
} // namespace duct::editor_ui
```

在文件顶部 include 区加 `<functional>`。

- [ ] **Step 4: 实现可写重载（`property_renderer.cpp`）**

在匿名命名空间内新增可写版本的 `DrawScalarWriteable` 与 `DrawEnumWriteable`，再实现新重载。只读函数不动。

```cpp
namespace {

// (existing ReadValue, DrawScalar, DrawEnum, formatters — unchanged)

// Read current value into a widget buffer, draw an editable widget, and if ImGui
// reports it edited, invoke onWrite with the new value. Returns:
//   Ok(true)  — handled this PropertyType (edited or not)
//   Ok(false) — PropertyType not handled here (caller shows "unsupported")
//   Err       — onWrite reported a write failure (propagated up, no fallback)
auto DrawScalarWriteable(const core::PropertyInfo& prop, void* instance,
                         const PropertyWriteCallback& onWrite) -> Result<bool> {
    using PT = core::PropertyType;
    const char* label = prop.name.c_str();
    switch (prop.type) {
    case PT::Bool: {
        bool v = false;
        if (!ReadValue(prop, instance, v)) { return Result<bool>::Ok(false); }
        if (ImGui::Checkbox(label, &v)) {
            if (auto r = onWrite(prop, &v); r.IsErr()) { return Result<bool>::Err(r.GetError(), std::string(r.GetMessage())); }
        }
        return Result<bool>::Ok(true);
    }
    case PT::Int32: {
        std::int32_t v = 0;
        if (!ReadValue(prop, instance, v)) { return Result<bool>::Ok(false); }
        if (ImGui::InputInt(label, &v)) {
            if (auto r = onWrite(prop, &v); r.IsErr()) { return Result<bool>::Err(r.GetError(), std::string(r.GetMessage())); }
        }
        return Result<bool>::Ok(true);
    }
    case PT::Float32: {
        float v = 0.0F;
        if (!ReadValue(prop, instance, v)) { return Result<bool>::Ok(false); }
        if (ImGui::InputFloat(label, &v)) {
            if (auto r = onWrite(prop, &v); r.IsErr()) { return Result<bool>::Err(r.GetError(), std::string(r.GetMessage())); }
        }
        return Result<bool>::Ok(true);
    }
    case PT::Float3: {
        math::float3 v{};
        if (!ReadValue(prop, instance, v)) { return Result<bool>::Ok(false); }
        float values[3]{v.x, v.y, v.z};
        if (ImGui::InputFloat3(label, values)) {
            const math::float3 nv{values[0], values[1], values[2]};
            if (auto r = onWrite(prop, &nv); r.IsErr()) { return Result<bool>::Err(r.GetError(), std::string(r.GetMessage())); }
        }
        return Result<bool>::Ok(true);
    }
    default:
        return Result<bool>::Ok(false);
    }
}

// Returns Err only when onWrite fails; metadata/read problems render a disabled
// marker and return Ok (they are display states, not write failures).
auto DrawEnumWriteable(const core::PropertyInfo& prop, void* instance,
                       const core::TypeRegistry& typeRegistry,
                       const PropertyWriteCallback& onWrite) -> Result<void> {
    auto enumDesc = typeRegistry.GetEnumType(prop.enumHash);
    if (enumDesc.IsErr() || enumDesc.Unwrap().get().underlyingSize != prop.size) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum metadata missing>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }
    const auto& metadata = enumDesc.Unwrap().get();

    // B8: explicit empty-values branch — never feed an empty names array to
    // Combo or default a selection into a value that doesn't exist.
    if (metadata.values.empty()) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<enum values missing>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }

    std::uint64_t raw = 0;
    if (!ReadEnumRawValue(prop, instance, raw)) {
        ImGui::BeginDisabled();
        ImGui::LabelText(prop.name.c_str(), "%s", "<unreadable>");
        ImGui::EndDisabled();
        return Result<void>::Ok();
    }

    // Build name list + locate current selection.
    std::vector<const char*> names;
    names.reserve(metadata.values.size());
    int current = -1;
    for (int i = 0; const auto& ev : metadata.values) {
        names.push_back(ev.name.c_str());
        if (ev.rawValue == raw) { current = i; }
        ++i;
    }
    int selected = current < 0 ? 0 : current;
    if (ImGui::Combo(prop.name.c_str(), &selected, names.data(),
                     static_cast<int>(names.size()))) {
        if (selected != current) {
            const std::uint64_t newRaw =
                metadata.values[static_cast<std::size_t>(selected)].rawValue;
            // Write back in the property's native width via a fixed 8-byte scratch
            // buffer; SetRawValue copies prop.size bytes. Little-endian targets
            // (project platforms) take the low bytes — matches the read path's
            // CanonicalizeEnumRawValue width handling.
            std::uint64_t scratch = newRaw;
            if (auto r = onWrite(prop, &scratch); r.IsErr()) {
                return Result<void>::Err(r.GetError(), std::string(r.GetMessage()));
            }
        }
    }
    return Result<void>::Ok();
}

} // namespace

auto PropertyRenderer::DrawComponent(const core::ComponentTypeDesc& desc, void* instance,
                                     const core::TypeRegistry& typeRegistry,
                                     const PropertyWriteCallback& onWrite) -> Result<void> {
    if (instance == nullptr) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "PropertyRenderer::DrawComponent: instance is null");
    }
    for (const auto& prop : desc.properties) {
        if (!prop.IsVisible()) { continue; }
        if (prop.type == core::PropertyType::Enum) {
            if (auto r = DrawEnumWriteable(prop, instance, typeRegistry, onWrite); r.IsErr()) {
                return r; // write failure — propagate, do not continue.
            }
            continue;
        }
        auto handled = DrawScalarWriteable(prop, instance, onWrite);
        if (handled.IsErr()) {
            return Result<void>::Err(handled.GetError(), std::string(handled.GetMessage()));
        }
        if (!handled.Unwrap()) {
            ImGui::BeginDisabled();
            ImGui::LabelText(prop.name.c_str(), "(unsupported type)");
            ImGui::EndDisabled();
        }
    }
    return Result<void>::Ok();
}
```

> **enum 写回宽度（B8 收口）：** 用固定 8 字节 scratch（`std::uint64_t scratch = newRaw`）+ `SetRawValue`（按 `prop.size` 拷贝），取代早期草案按 `prop.size` 分支 memcpy 的分散写法。项目目标平台均小端，`SetRawValue` 拷 `prop.size` 字节即取低位字节，与读路径 `CanonicalizeEnumRawValue` 的宽度语义一致。
> 需在 cpp 顶部 include `<vector>`（若未隐式含）。

- [ ] **Step 5: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_property_renderer`
预期：PASS — 既有只读测试全绿（向下兼容）+ 2 条新可写测试通过（无输入 → 不误触发回调）。

- [ ] **Step 6: 提交**

```bash
git add engine/ui/editor_ui/property_renderer.h engine/ui/editor_ui/property_renderer.cpp tests/unit/editor_ui/test_property_renderer.cpp
git commit -m "feat(editor-ui): add writeable PropertyRenderer::DrawComponent overload"
```

---

### Task 3: EditorReflectionContext 接入 mutable registry

让 editor 的反射 context 同时持有只读 inspector registry 和 mutable editor registry，二者在 `RegisterBuiltinComponents` 中成对注册。这样 InspectorPanel 能从同一 context 取到 mutable 指针。

**文件：**
- 修改：`engine/ui/editor_framework/editor_reflection_context.h`
- 修改：`engine/ui/editor_framework/editor_reflection_context.cpp`
- 修改：`tests/unit/editor_framework/test_editor_reflection_context.cpp`

- [ ] **Step 1: 编写失败测试**

在 `tests/unit/editor_framework/test_editor_reflection_context.cpp` 末尾追加：

```cpp
TEST(EditorReflectionContext, EditorsReturnsMutableAccessorForTransform) {
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk());
    auto context = std::move(ctxResult).Unwrap();

    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto entity = sceneWorld.CreateEntity().Unwrap();

    auto& editor = context.Editors();
    auto view = editor.GetInstance(world, entity, duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk());
    ASSERT_TRUE(view.Unwrap().IsPresent());

    // Mutable path: write position through the type-erased pointer.
    auto* transform = static_cast<duct::scene::Transform*>(view.Unwrap().instance);
    transform->position = duct::math::float3{5.0F, 0.0F, 0.0F};
    EXPECT_FLOAT_EQ(
        world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x, 5.0F);
}
```

> 若该测试文件尚未 include `engine/ecs/world.h`、`engine/scene/scene_world.h`、`engine/scene/components/transform.h`，按现有 include 风格补齐。

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_editor_reflection_context`
预期：FAIL — 编译错误 `no member named 'Editors'`（context 尚无 mutable registry）。

- [ ] **Step 3: 扩展 `editor_reflection_context.h`**

加 include（`ComponentEditorRegistry` 声明在独立头 `engine/ecs/component_editor_registry.h` 中——见 Task 1 文件结构定稿——故显式 include 它）：

```cpp
#include "engine/ecs/component_editor_registry.h"
```

在类中加成员与 accessor（紧邻 `inspectorRegistry_`）：

```cpp
    [[nodiscard]] auto Editors() noexcept -> ecs::ComponentEditorRegistry& { return editorRegistry_; }
    [[nodiscard]] auto Editors() const noexcept -> const ecs::ComponentEditorRegistry& {
        return editorRegistry_;
    }

  private:
    // ...
    ecs::ComponentInspectorRegistry inspectorRegistry_{};
    ecs::ComponentEditorRegistry editorRegistry_{};
```

- [ ] **Step 4: 在 `RegisterBuiltinComponents` 成对注册**

`engine/ui/editor_framework/editor_reflection_context.cpp` 的 `RegisterBuiltinComponents` 中，在每个 `inspectorRegistry_.RegisterComponent<T>(...)` 之后，追加对应 `editorRegistry_.RegisterComponent<T>(...)`。Transform 块与 CameraComponent 块都加。

Transform 块改后：
```cpp
    {
        serial::ReflectionRegistry reflection(typeRegistry_);
        if (auto result = scene::Transform::RegisterReflection(reflection); result.IsErr()) {
            return result;
        }
        if (auto result = inspectorRegistry_.RegisterComponent<scene::Transform>(
                scene::Transform::StaticTypeHash());
            result.IsErr() && result.GetError() != ErrorCode::AlreadyExists) {
            return result;
        }
        if (auto result = editorRegistry_.RegisterComponent<scene::Transform>(
                scene::Transform::StaticTypeHash());
            result.IsErr() && result.GetError() != ErrorCode::AlreadyExists) {
            return result;
        }
    }
```

CameraComponent：`RegisterCameraReflection` 当前只注册 inspector registry。**核实其签名**——若它接收两个 registry 参数（inspector + editor），改调用；若只接收一个，需扩展 `RegisterCameraReflection` 签名加 `ComponentEditorRegistry&` 参数并在内部成对注册。**优先核实 `engine/camera/...` 中的 `RegisterCameraReflection` 实现**（见 Step 4a）。

- [ ] **Step 4a: 核实并扩展 `RegisterCameraReflection`**

读 `engine/camera/` 下定义 `RegisterCameraReflection` 的文件。它当前签名为 `RegisterCameraReflection(TypeRegistry&, ComponentInspectorRegistry&)`。扩展为接收第三个参数 `ComponentEditorRegistry&`，并在注册 inspector accessor 之后成对注册 editor accessor（CameraComponent + ProjectionType enum metadata 保持不变，仅多注册一个 mutable accessor）。调用点（`editor_reflection_context.cpp:36`）同步改。

- [ ] **Step 5: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_editor_reflection_context`
预期：PASS — 既有测试 + 新 mutable 测试。

- [ ] **Step 6: 提交**

```bash
git add engine/ui/editor_framework/editor_reflection_context.h engine/ui/editor_framework/editor_reflection_context.cpp engine/camera/* tests/unit/editor_framework/test_editor_reflection_context.cpp
git commit -m "feat(editor-framework): register mutable accessors in EditorReflectionContext"
```

---

### Task 4: InspectorPanel 写回 + dirty 上报

把 Task 1/2/3 的部件接成「用户编辑 → 写回 ECS → 标 TransformDirty → 上报 dirty」。这是 B 的功能核心。

**文件：**
- 创建：`engine/ui/editor_panels/property_writeback.h`（`WriteReflectedProperty` + `WriteBinaryFile` 自由函数：写回链路与 save IO 的单一事实源，panel 与测试共用）
- 创建：`engine/ui/editor_panels/property_writeback.cpp`
- 修改：`engine/ui/editor_panels/inspector_panel.h`
- 修改：`engine/ui/editor_panels/inspector_panel.cpp`
- 修改：`engine/ui/editor_panels/CMakeLists.txt`（加 `property_writeback.h/.cpp`）
- 修改：`tests/unit/editor_panels/test_inspector_panel.cpp`
- 修改：`tests/unit/editor_panels/CMakeLists.txt`（`duct_test_inspector_panel` 的 `LIBS` 加 `duct_camera`——新测试用 `duct::camera::CameraComponent`，而 `duct_camera` 在 `duct_editor_framework` 是 **PRIVATE** 链接，不传递）

> **B4 核心：写回链路必须是被测的共享代码，而非测试里手抄一遍。** 早期草案的 Task 4 测试 **不** 调任何产品代码——它在测试体内自己 `SetRawValue` + `MarkTransformDirty`，于是「测的逻辑」和「产品的逻辑」是两份拷贝，产品 bug 无法被这条测试捕获（fake coverage）。定稿：抽出自由函数 `WriteReflectedProperty`，`InspectorPanel` 的写回调与单元测试 **都调用它**，测试因此真的覆盖产品路径。

写回链路单一事实源：

```cpp
// engine/ui/editor_panels/property_writeback.h
#pragma once

#include "engine/core/error/result.h"
#include "engine/core/identity/entity_handle.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>

namespace duct::core { struct PropertyInfo; }
namespace duct::scene { class SceneWorld; }

namespace duct::editor {

/// Apply one reflected-property edit to a live component instance, then run the
/// semantic side effect the edit implies. THE single source of truth for editor
/// writeback — both InspectorPanel's PropertyWriteCallback and the unit tests
/// call this; neither re-implements it.
///
/// Steps (any failure short-circuits, no silent fallback):
///   1. prop.SetRawValue(instance, newValue)            — honors CanWrite/ReadOnly
///   2. if the edited component IS Transform:
///        sceneWorld.MarkTransformDirty(entity)         — render-domain handoff
///
/// The "is this Transform?" decision is made HERE from `componentTypeHash`, not
/// by the caller passing a bool — so the dirty side-effect policy has exactly
/// one home (design decision 4). A caller cannot pass a wrong bool and make this
/// function legally do the wrong thing.
[[nodiscard]] auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance,
                                          const void* newValue, scene::SceneWorld& sceneWorld,
                                          ecs::EntityHandle entity,
                                          std::uint64_t componentTypeHash) -> Result<void>;

/// Write `bytes` to `path`, creating missing parent directories. THE single home
/// for editor save-to-disk IO + its error contract (so SaveSceneNow stays thin
/// and the IO logic is unit-testable without an EngineContext / ImGui frame):
///   - parent dir creation fails  → Err(InvalidPath)   (checks error_code, not the
///                                   create_directories bool — false also means
///                                   "already exists", which is NOT an error)
///   - file cannot be opened      → Err(InvalidPath)
///   - write fails mid-stream     → Err(Unknown)
/// Matches the existing repo IO convention (scene_preview_render_path.cpp:203-217).
[[nodiscard]] auto WriteBinaryFile(const std::filesystem::path& path,
                                   std::span<const std::byte> bytes) -> Result<void>;

} // namespace duct::editor
```

```cpp
// engine/ui/editor_panels/property_writeback.cpp
#include "engine/ui/editor_panels/property_writeback.h"

#include "engine/core/error/error_code.h"
#include "engine/core/reflection/type_registry.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_world.h"

#include <fstream>
#include <system_error>

namespace duct::editor {

auto WriteReflectedProperty(const core::PropertyInfo& prop, void* instance,
                            const void* newValue, scene::SceneWorld& sceneWorld,
                            ecs::EntityHandle entity,
                            std::uint64_t componentTypeHash) -> Result<void> {
    if (auto r = prop.SetRawValue(instance, newValue); r.IsErr()) {
        return r; // ReadOnly / null / size mismatch — surface it.
    }
    // Dirty side-effect policy lives here, not at the call site: only edits to a
    // Transform re-mark the render-domain dirty protocol. Camera fov/projection
    // and other components have their own consumption paths and must NOT mark it.
    if (componentTypeHash == scene::Transform::StaticTypeHash()) {
        if (auto r = sceneWorld.MarkTransformDirty(entity); r.IsErr()) {
            return r; // broken dirty protocol — surface it, do not swallow.
        }
    }
    return Result<void>::Ok();
}

auto WriteBinaryFile(const std::filesystem::path& path, std::span<const std::byte> bytes)
    -> Result<void> {
    if (auto parent = path.parent_path(); !parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        // NOTE: create_directories returns false BOTH on failure AND when the dir
        // already exists. Only the error_code distinguishes them — never the bool.
        if (ec) {
            return Result<void>::Err(ErrorCode::InvalidPath,
                                     "WriteBinaryFile mkdir: " + parent.string() + ": " +
                                         ec.message());
        }
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        return Result<void>::Err(ErrorCode::InvalidPath,
                                 "WriteBinaryFile open: " + path.string());
    }
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    // Persisted-write hardening: flush + explicit close, checking state after each.
    // A bad stream after write means the bytes never reached the OS; a bad stream
    // after close means flush-on-close failed (e.g. disk full) — both must surface,
    // not be silently reported as a successful save.
    out.flush();
    if (!out.good()) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteBinaryFile write: " + path.string());
    }
    out.close();
    if (!out.good()) {
        return Result<void>::Err(ErrorCode::Unknown,
                                 "WriteBinaryFile close: " + path.string());
    }
    return Result<void>::Ok();
}

} // namespace duct::editor
```

> 命名空间 `duct::editor`——与 `InspectorPanel`（`inspector_panel.h:15` 实测为 `duct::editor`）保持 `editor_panels` 模块单一命名空间，不引入第二个 `duct::editor_panels`。`EntityHandle` 头核实为 `engine/core/identity/entity_handle.h`（`SceneWorld` 即如此 include，`scene_world.h:3`）；`World` 无需在本头出现（`SceneWorld&` 足够，`ecs::EntityHandle` 值类型经 `entity_handle.h` 完整定义）。`ErrorCode::InvalidPath`/`Unknown` 经 `error_code.h` 核实存在（`scene_preview_render_path.cpp` 同款用法）。

- [ ] **Step 1: 编写失败测试（调用真实 `WriteReflectedProperty`）**

在 `tests/unit/editor_panels/test_inspector_panel.cpp` 末尾追加。**关键（B4）：测试调用产品代码 `WriteReflectedProperty`，不手抄写回逻辑。** 这覆盖「真写回 + Transform 标 dirty + 错误传播」三个契约。

```cpp
#include "engine/ui/editor_panels/property_writeback.h"

TEST(InspectorPanelWriteback, WriteReflectedPropertyPersistsAndMarksTransformDirty) {
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk());
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    auto view = context.Editors().GetInstance(
        world, entity, duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());

    auto transformDesc =
        context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(transformDesc.IsOk());
    const duct::core::PropertyInfo* posProp = nullptr;
    for (const auto& p : transformDesc.Unwrap().get().properties) {
        if (p.name == "position") { posProp = &p; }
    }
    ASSERT_NE(posProp, nullptr);

    // Call the PRODUCT writeback path — same function InspectorPanel's callback uses.
    // Pass the component's typeHash; the function decides the dirty side-effect.
    duct::math::float3 newPos{7.0F, 8.0F, 9.0F};
    auto wrote = duct::editor::WriteReflectedProperty(
        *posProp, view.Unwrap().instance, &newPos, sceneWorld, entity,
        duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetMessage();

    EXPECT_FLOAT_EQ(
        world.GetComponent<duct::scene::Transform>(entity).Unwrap().get().position.x, 7.0F);
    EXPECT_TRUE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);
}

TEST(InspectorPanelWriteback, TransformScaleWriteAlsoMarksDirty) {
    // A DIFFERENT Transform property (scale) must STILL mark dirty — the policy is
    // "the component is Transform", not "the property is position".
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk());
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    // Clear any baseline dirty so the assertion is meaningful.
    ASSERT_TRUE(sceneWorld.MarkTransformDirty(entity).IsOk());
    world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value = false;

    auto view = context.Editors().GetInstance(
        world, entity, duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(view.IsOk() && view.Unwrap().IsPresent());
    auto desc = context.Types().GetComponentType(duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(desc.IsOk());
    const duct::core::PropertyInfo* scaleProp = nullptr;
    for (const auto& p : desc.Unwrap().get().properties) {
        if (p.name == "scale") { scaleProp = &p; }
    }
    ASSERT_NE(scaleProp, nullptr);

    duct::math::float3 newScale{2.0F, 2.0F, 2.0F};
    auto wrote = duct::editor::WriteReflectedProperty(
        *scaleProp, view.Unwrap().instance, &newScale, sceneWorld, entity,
        duct::scene::Transform::StaticTypeHash());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetMessage();
    EXPECT_TRUE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);
}

TEST(InspectorPanelWriteback, NonTransformWriteDoesNotMarkTransformDirty) {
    // A NON-Transform edit (CameraComponent.fovY) must NOT touch the Transform
    // dirty protocol — the side-effect policy keys on the real component typeHash
    // (design decision 4), so passing a camera hash leaves dirty untouched.
    duct::ecs::World world;
    duct::scene::SceneWorld sceneWorld{world};
    auto ctxResult = duct::editor_framework::EditorReflectionContext::Create();
    ASSERT_TRUE(ctxResult.IsOk());
    auto context = std::move(ctxResult).Unwrap();

    auto entity = sceneWorld.CreateEntity().Unwrap();
    // Give the entity a Transform too, mark+clear dirty, so a stray mark is detectable.
    ASSERT_TRUE(sceneWorld.MarkTransformDirty(entity).IsOk());
    world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value = false;

    // CameraComponent's fovY property + a standalone instance: this is a pure
    // WriteReflectedProperty test, so the instance need not live on the entity.
    auto camDesc = context.Types().GetComponentType(duct::camera::CameraComponent::StaticTypeHash());
    ASSERT_TRUE(camDesc.IsOk());
    const duct::core::PropertyInfo* fovProp = nullptr;
    for (const auto& p : camDesc.Unwrap().get().properties) {
        if (p.name == "fovY") { fovProp = &p; }
    }
    ASSERT_NE(fovProp, nullptr);

    duct::camera::CameraComponent cam{};
    const float newFov = 1.2F;
    auto wrote = duct::editor::WriteReflectedProperty(
        *fovProp, &cam, &newFov, sceneWorld, entity,
        duct::camera::CameraComponent::StaticTypeHash());
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetMessage();
    EXPECT_FLOAT_EQ(cam.fovY, 1.2F);  // value was written
    // ...but the Transform dirty protocol was untouched.
    EXPECT_FALSE(world.GetComponent<duct::scene::TransformDirty>(entity).Unwrap().get().value);
}

// ── WriteBinaryFile: the editor save-to-disk IO contract (spec §Batch-B Task 4/5) ──
// SaveSceneNow delegates its disk side to this; testing it here covers the IO error
// policy without needing an EngineContext or ImGui frame.

TEST(EditorWriteBinaryFile, CreatesParentDirsAndRoundTripsBytes) {
    namespace fs = std::filesystem;
    // Unique temp path under a NON-existent nested dir, to exercise mkdir.
    const fs::path dir = fs::temp_directory_path() / "duct_wbf_test" / "nested";
    const fs::path file = dir / "scene.bin";
    std::error_code ec;
    fs::remove_all(dir.parent_path(), ec); // clean slate; ignore "not found"

    const std::array<std::byte, 4> payload{
        std::byte{0xDE}, std::byte{0xAD}, std::byte{0xBE}, std::byte{0xEF}};
    auto wrote = duct::editor::WriteBinaryFile(file, payload);
    ASSERT_TRUE(wrote.IsOk()) << wrote.GetMessage();
    ASSERT_TRUE(fs::exists(file));

    std::ifstream in(file, std::ios::binary);
    std::vector<char> readBack((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
    ASSERT_EQ(readBack.size(), payload.size());
    EXPECT_EQ(static_cast<unsigned char>(readBack[0]), 0xDEu);
    EXPECT_EQ(static_cast<unsigned char>(readBack[3]), 0xEFu);

    fs::remove_all(dir.parent_path(), ec); // cleanup
}

TEST(EditorWriteBinaryFile, OverwritingExistingDirIsNotAnError) {
    namespace fs = std::filesystem;
    // Parent already exists (temp dir itself): create_directories returns false but
    // ec is clear — must NOT be treated as failure.
    const fs::path file = fs::temp_directory_path() /
                          ("duct_wbf_existing_" + std::to_string(
                               std::hash<std::string>{}("seed")) + ".bin");
    const std::array<std::byte, 1> payload{std::byte{0x01}};
    auto wrote = duct::editor::WriteBinaryFile(file, payload);
    EXPECT_TRUE(wrote.IsOk()) << wrote.GetMessage();
    std::error_code ec;
    fs::remove(file, ec);
}

TEST(EditorWriteBinaryFile, UnopenablePathReturnsInvalidPath) {
    namespace fs = std::filesystem;
    // A path whose "parent" is actually an existing FILE -> open must fail.
    const fs::path blocker = fs::temp_directory_path() / "duct_wbf_blocker.bin";
    { std::ofstream(blocker, std::ios::binary).put('x'); }
    const fs::path bad = blocker / "child.bin"; // blocker is a file, not a dir
    const std::array<std::byte, 1> payload{std::byte{0x02}};
    auto wrote = duct::editor::WriteBinaryFile(bad, payload);
    ASSERT_TRUE(wrote.IsErr());
    EXPECT_EQ(wrote.GetError(), duct::ErrorCode::InvalidPath);
    std::error_code ec;
    fs::remove(blocker, ec);
}
```

> **覆盖边界（诚实）：** 前三条测试覆盖产品写回链路 `WriteReflectedProperty` 的全部语义分支：(1) Transform.position 写 → 标 dirty；(2) Transform.scale 写 → 仍标 dirty（策略键于「组件是 Transform」而非「属性是 position」）；(3) CameraComponent.fovY 写 → **不**标 TransformDirty。dirty side-effect 的判定在产品函数内（依 `componentTypeHash`），调用者无法传错布尔。后三条覆盖 `WriteBinaryFile` 的 IO 契约：建父目录 + 字节往返、父目录已存在非错误（`create_directories` 返 false 但 `ec` 清空）、不可打开路径 → `InvalidPath`。`SaveSceneNow` 成功后 `sceneDirty=false` 由 Task 6 往返测试 + 手测覆盖（它需 `EngineContext`，超出本单测边界）。`InspectorPanel::Draw` 自身的 ImGui 接线由「整引擎构建 + 既有 inspector 测试不回归」+ 手测覆盖——ImGui 输入注入不可用。
> **核实点：** `camDesc` / `fovProp` 名称（`"fovY"`）须与 `CameraComponent` 的反射注册（`engine/camera/camera_component.cpp` 的 `DUCT_*_PROPERTY`）一致——实现前读该文件确认属性名。测试需 include `engine/camera/camera_component.h`、`<array>`、`<fstream>`、`<filesystem>`、`<iterator>`、`<vector>`。`CameraComponent` 的反射经 `EditorReflectionContext::Create()` 内 `RegisterCameraReflection` 注册（`editor_reflection_context.cpp:36`），故 `Types().GetComponentType` 可取到。`UnopenablePathReturnsInvalidPath` 用「父路径是文件」触发 open 失败——比依赖权限的路径更可移植；若某平台 `create_directories` 对此先返 `ec`，断言仍为 `InvalidPath`（两条失败分支同码）。

- [ ] **Step 2: 运行测试以验证失败**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_test_inspector_panel`
预期：FAIL — 编译错误 `cannot open source file "engine/ui/editor_panels/property_writeback.h"`（头与 target 尚不存在）。

- [ ] **Step 3: 改 `InspectorPanel::Draw` 签名为 mutable + 接 editor registry + 写回调**

`engine/ui/editor_panels/inspector_panel.h`：

```cpp
class InspectorPanel {
  public:
    /// Draw the "Inspector" window. Writeable: edits route through
    /// duct::editor::WriteReflectedProperty (SetRawValue; Transform writes also
    /// MarkTransformDirty). If `sceneModifiedOut` is non-null, it is OR-ed with
    /// true on any frame where a property was successfully written, so the host
    /// (EditorRenderPath) can track scene-dirty state. Returns Err if a write or
    /// registry access fails (no silent fallback).
    auto Draw(scene::SceneWorld& sceneWorld,
              const editor_framework::EditorReflectionContext& reflection,
              const EditorSelection& selection,
              bool* sceneModifiedOut = nullptr) -> Result<void>;

  private:
    editor_ui::PropertyRenderer renderer_{};
};
```

> `Draw` 的 `const scene::SceneWorld&` → `scene::SceneWorld&`。这会改 `editor_render_path.cpp:305` 的调用点（Task 5 处理）。

`engine/ui/editor_panels/inspector_panel.cpp` 重写 `Draw`：

```cpp
auto InspectorPanel::Draw(const scene::SceneWorld& /*unusedConst*/, ...) 
```
改为：

```cpp
auto InspectorPanel::Draw(scene::SceneWorld& sceneWorld,
                          const editor_framework::EditorReflectionContext& reflection,
                          const EditorSelection& selection,
                          bool* sceneModifiedOut) -> Result<void> {
    if (ImGui::Begin("Inspector")) {
        if (!selection.HasSelection()) {
            ImGui::TextDisabled("No entity selected.");
            ImGui::End();
            return Result<void>::Ok();
        }

        const ecs::EntityHandle entity = selection.selected;
        auto& world = sceneWorld.GetWorld();              // 非 const 重载
        const auto& typeRegistry = reflection.Types();
        const auto& inspector = reflection.Inspector();   // 只读，仅用于 IsPresent 判定
        auto& editor = reflection.Editors();              // mutable

        ImGui::Text("Entity %u", entity.index);
        const std::string name = sceneWorld.GetName(entity);
        if (!name.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("(%s)", name.c_str());
        }
        ImGui::Separator();

        bool anyComponent = false;
        Result<void> accessResult = Result<void>::Ok();
        bool wroteThisFrame = false;

        typeRegistry.ForEachComponent([&](const core::ComponentTypeDesc& desc) {
            if (accessResult.IsErr()) { return; }
            // 用只读 inspector 判定 IsPresent（不改只读契约）。
            auto present = inspector.GetInstance(world, entity, desc.typeHash);
            if (present.IsErr()) {
                accessResult = Result<void>::Err(present.GetError(),
                                                 "InspectorPanel: " + std::string(present.GetMessage()));
                return;
            }
            if (!present.Unwrap().IsPresent()) { return; }
            anyComponent = true;

            if (ImGui::CollapsingHeader(desc.typeName.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
                // 取 mutable instance（本组件本帧一次）。
                auto mutView = editor.GetInstance(world, entity, desc.typeHash);
                if (mutView.IsErr()) {
                    accessResult = Result<void>::Err(mutView.GetError(),
                                                    "InspectorPanel mutable: " + std::string(mutView.GetMessage()));
                    return;
                }
                void* mutableInstance = mutView.Unwrap().instance; // 非空（IsPresent 已确认）

                // per-component 写闭包：捕获该实例 + entity + desc.typeHash，委托给
                // 产品写回链路 WriteReflectedProperty（单一事实源，与单测同一函数）。
                // dirty side-effect 由 WriteReflectedProperty 依 typeHash 自行判定——
                // 闭包不传布尔、不做策略。返回 PropertyWriteCallback 约定的
                // Result<void>：写回失败被传播，不静默吞掉。
                const std::uint64_t componentTypeHash = desc.typeHash;
                auto onWrite = [&](const core::PropertyInfo& prop,
                                   const void* newValue) -> Result<void> {
                    auto r = WriteReflectedProperty(
                        prop, mutableInstance, newValue, sceneWorld, entity, componentTypeHash);
                    if (r.IsOk()) {
                        wroteThisFrame = true;
                    }
                    return r;
                };

                auto drawResult = renderer_.DrawComponent(desc, mutableInstance, typeRegistry, onWrite);
                if (drawResult.IsErr()) {
                    // 写回失败：可见标记 + 记录到 accessResult，让 Draw 返回 Err（不静默）。
                    ImGui::TextDisabled("(write failed: %s)",
                                        std::string(drawResult.GetMessage()).c_str());
                    accessResult = Result<void>::Err(drawResult.GetError(),
                                                     "InspectorPanel write: " +
                                                         std::string(drawResult.GetMessage()));
                }
            }
        });

        // 经 sceneModifiedOut 出参上报「本帧有写」，由 Task 5 的 render path 置持久 dirty。
        if (sceneModifiedOut != nullptr) {
            *sceneModifiedOut |= wroteThisFrame;
        }

        if (accessResult.IsErr()) {
            ImGui::End();
            return accessResult;
        }
        if (!anyComponent) {
            ImGui::TextDisabled("No inspectable components.");
        }
    }
    ImGui::End();
    return Result<void>::Ok();
}
```

> **dirty 上报机制：** `Draw` 签名带 `bool* sceneModifiedOut = nullptr` 出参（见上方 `inspector_panel.h` 块）。非 null 时 `Draw` 写 `*sceneModifiedOut |= wroteThisFrame`。render path 传入 `&impl_->scenePendingModified`，每帧后 `sceneDirty |= scenePendingModified; scenePendingModified = false`（Task 5 Step 4）。这把「面板感知」与「持久 dirty 持有」干净分层。

- [ ] **Step 4: 重新配置、构建并运行测试**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_inspector_panel`
预期：PASS — 既有只读 inspector 测试（需确认它们是否调旧签名；若调，更新调用点加默认 `nullptr` 出参）+ 新写回测试。

> **回归注意：** `tests/unit/editor_panels/test_inspector_panel.cpp` 现有测试若调 `Draw(const SceneWorld&, ...)`，因签名改 mutable 会编译失败。这些测试的 `SceneWorld` 本就是非 const 局部，去掉 `const` 即可；`Draw` 签名由 const ref 改 mutable ref，调用点传非 const 对象天然兼容。新出参有默认 `nullptr`，既有调用点无需改。

- [ ] **Step 5: 提交**

```bash
git add engine/ui/editor_panels/property_writeback.h engine/ui/editor_panels/property_writeback.cpp engine/ui/editor_panels/inspector_panel.h engine/ui/editor_panels/inspector_panel.cpp engine/ui/editor_panels/CMakeLists.txt tests/unit/editor_panels/test_inspector_panel.cpp tests/unit/editor_panels/CMakeLists.txt
git commit -m "feat(editor-panels): InspectorPanel writes back to ECS via WriteReflectedProperty and reports scene-modified"
```

---

### Task 5: EditorRenderPath — dirty 状态 + Save 菜单 + SceneSerializer 接线

把 Task 4 的 dirty 上报接成持久 `sceneDirty`，加 File → Save 主菜单项，Save 经 `SceneSerializer::Save` 写盘。

> **架构定稿（消除早期草案的方法摇摆）：** 早期草案先把 `DrawMainMenuBar`/`SaveSceneNow` 设为 `Impl` 方法（Step 2），又在 Step 3/4 发现它们需要 `EngineContext`（持 `sceneWorld`）而 `Impl` 不持有，于是反复「改为 `EditorRenderPath` 成员」。直接定稿，不留中间废案：
> - **状态**（`sceneDirty` / `scenePendingModified` / `scenePath` / `sceneSerializer`）归 `Impl`——它们是 render path 的内部状态。
> - **行为**（`DrawMainMenuBar` / `SaveSceneNow`）是 `EditorRenderPath` 的 **私有成员函数**，签名都取 `app::EngineContext&`——它们需要 `engine.sceneWorld`，而 `Tick(EngineContext&)` 每帧传入它（render path 从不缓存 `EngineContext`，见 `editor_render_path.cpp:97-100` 的既有注释）。`Impl` **不** 持有 menu/save 逻辑。

**文件：**
- 修改：`editor-app/app/editor_render_path.h`（`EditorRenderPath` 加两个私有成员函数声明）
- 修改：`editor-app/app/editor_render_path.cpp`（`Impl` 状态 + `Create` 构造 serializer + `Tick` 接线 + 两个成员函数实现）

> **`ErrorCode` 核实结果（实现前已读 `engine/core/error/error_code.h`）：** 不存在 `IOFailure` / `InvalidState`。采用仓库既有 IO 约定（见 `engine/application/scene_preview_render_path.cpp:203-217` 的 `WriteBinaryFile`）：**打开失败 → `ErrorCode::InvalidPath`；写入失败 → `ErrorCode::Unknown`；前置不满足（serializer/scene 不可用）→ `ErrorCode::InvalidData`**。

- [ ] **Step 1: 向 `Impl` 加持久状态**

在 `editor_render_path.cpp` 的 `struct Impl` 中，`selection` 之后加（仅状态，无方法）：

```cpp
    // B — scene persistence state (owned here; behavior lives on EditorRenderPath).
    bool sceneDirty = false;            // unsaved edits exist (persists across frames)
    bool scenePendingModified = false;  // per-frame OR-target written by InspectorPanel::Draw
    std::filesystem::path scenePath{"resources/scenes/editor_default.scene"};
    std::optional<scene::SceneSerializer> sceneSerializer; // constructed in Create (holds TypeRegistry&)
```

> include：`editor_render_path.cpp` 顶部加 `<filesystem>`、`<optional>`（若未含）、`engine/scene/scene_serializer.h`、`engine/scene/scene_world.h`、`engine/ui/editor_panels/property_writeback.h`（用 `WriteBinaryFile`）。**不再需要** `<fstream>`/`<span>`——磁盘写入已下沉到 `WriteBinaryFile`。

`sceneSerializer` 持 `TypeRegistry&`，须在 reflection context 建好后构造。在 `Create()` 的 `path->impl_->reflection.emplace(...)`（`editor_render_path.cpp:223`）之后加：

```cpp
    path->impl_->sceneSerializer.emplace(path->impl_->reflection->Types());
```

> **路径契约（editor v0 — 故意固定，非缺陷）：** `scenePath` 固定为 `resources/scenes/editor_default.scene`，**无 file picker**（设计决策 7：editor v0 不引入文件对话框 / 多场景管理）。这是 **开发期编辑器单场景** 的明确契约，不是「忘了做选择器」。后续 file picker / 多场景是独立 batch（在「范围外」已声明）。相对路径相对于进程 CWD（editor 启动目录）——与现有 editor 资源加载的 CWD 假设一致。

- [ ] **Step 2: 声明两个私有成员函数（`editor_render_path.h`）**

在 `EditorRenderPath` 的 private 区加：

```cpp
    // B — scene persistence. Both take the per-frame EngineContext (for sceneWorld);
    // the render path never caches an EngineContext (see Tick).
    void DrawMainMenuBar(app::EngineContext& engine);          // File ▸ Save (enabled when dirty)
    [[nodiscard]] auto SaveSceneNow(app::EngineContext& engine) -> Result<void>;
```

- [ ] **Step 3: 实现 `SaveSceneNow` + `DrawMainMenuBar`（`editor_render_path.cpp`）**

```cpp
auto EditorRenderPath::SaveSceneNow(app::EngineContext& engine) -> Result<void> {
    if (engine.sceneWorld == nullptr || !impl_->sceneSerializer.has_value()) {
        return Result<void>::Err(ErrorCode::InvalidData,
                                 "SaveSceneNow: scene or serializer unavailable");
    }
    auto bytes = impl_->sceneSerializer->Save(*engine.sceneWorld);
    if (bytes.IsErr()) {
        return Result<void>::Err(bytes.GetError(),
                                 "SaveSceneNow serialize: " + std::string(bytes.GetMessage()));
    }

    // Delegate the disk side (mkdir + open + write + error contract) to the tested
    // editor::WriteBinaryFile helper — SaveSceneNow stays thin and the IO logic is
    // unit-tested without an EngineContext/ImGui frame (see Task 4 helper tests).
    const auto& data = bytes.Unwrap();
    if (auto wrote = WriteBinaryFile(impl_->scenePath, data); wrote.IsErr()) {
        return Result<void>::Err(wrote.GetError(),
                                 "SaveSceneNow: " + std::string(wrote.GetMessage()));
    }

    impl_->sceneDirty = false;
    DUCT_LOG_INFO(kLogCategory, "Scene saved to %s (%zu bytes)",
                  impl_->scenePath.string().c_str(), data.size());
    return Result<void>::Ok();
}

void EditorRenderPath::DrawMainMenuBar(app::EngineContext& engine) {
    if (!ImGui::BeginMainMenuBar()) { return; }
    if (ImGui::BeginMenu("File")) {
        // Save is enabled only when there are unsaved edits.
        if (ImGui::MenuItem("Save", "Ctrl+S", /*selected=*/false, /*enabled=*/impl_->sceneDirty)) {
            if (auto saved = SaveSceneNow(engine); saved.IsErr()) {
                // Surface, do not swallow: a failed save must be visible.
                DUCT_LOG_ERROR(kLogCategory, "Save failed: %s",
                               std::string(saved.GetMessage()).c_str());
            }
        }
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}
```

> `Ctrl+S` 快捷键字符串仅为显示，ImGui 不自动绑定。键绑定（在 `HandleEvent` 的 key-down 加 `Ctrl+S` → `SaveSceneNow`）是 **可选增强**，本任务不做；留 `// TODO(batch-B+): bind Ctrl+S in HandleEvent` 注释。最小可用路径是菜单点击。`DUCT_LOG_ERROR` / `DUCT_LOG_INFO` 参数风格以 `editor_render_path.cpp` 既有用法为准。

- [ ] **Step 4: 在 `Tick` 中接 dirty 上报 + menu**

`Tick` 的「6b. Hierarchy + Inspector」段（`editor_render_path.cpp:297-305`）：把 inspector 调用改为传 dirty 出参，并在其后画 menu：

```cpp
    // 6b. Hierarchy + writeable Inspector over the live SceneWorld.
    if (engine.sceneWorld != nullptr && impl_->reflection.has_value()) {
        auto hierResult = impl_->hierarchyPanel.Draw(*engine.sceneWorld, impl_->selection);
        if (hierResult.IsErr()) { return hierResult; }

        impl_->scenePendingModified = false;
        auto inspResult = impl_->inspectorPanel.Draw(
            *engine.sceneWorld, *impl_->reflection, impl_->selection,
            &impl_->scenePendingModified);
        if (inspResult.IsErr()) { return inspResult; }
        // Latch per-frame "modified" into persistent dirty (cleared only by a save).
        impl_->sceneDirty = impl_->sceneDirty || impl_->scenePendingModified;
    }

    // B — main menu bar (File ▸ Save). Drawn every frame; Save enabled when dirty.
    DrawMainMenuBar(engine);
```

- [ ] **Step 5: 构建整引擎并跑完整单元套件**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure`
预期：PASS — 全绿。Task 5 无独立单测（是已测单元的接线），靠「整构建 + 全套件绿」+ Task 6 端到端验证。

- [ ] **Step 6: 提交**

```bash
git add editor-app/app/editor_render_path.cpp editor-app/app/editor_render_path.h
git commit -m "feat(editor): scene dirty tracking, Save menu, SceneSerializer writeback"
```

---

### Task 6: 端到端 Save/Load 往返验证

证明「改属性 → 存盘 → 重新加载 → 改动还在」。这是 B 的验收测试。

**文件：**
- 测试：`tests/integration/editor/test_scene_save_load_roundtrip.cpp`（新）
- 修改：`tests/integration/editor/CMakeLists.txt`（若无此目录，确认 integration 测试的 CMake 组织——见 Step 1）

- [ ] **Step 1: 核实 integration 测试 CMake 组织**

读 `tests/integration/CMakeLists.txt` 与一个现有 integration 测试（如 `tests/integration/serialization/`）的 CMake，确认 target 命名、LABELS、链接库惯例。新测试 `duct_test_scene_save_load_roundtrip`、`LABELS "integration"`、链接 `duct_scene`（传递 `duct_ecs`/`duct_core`）+ `duct_serialization`（若 SceneSerializer 在独立 target）。

- [ ] **Step 2: 编写往返测试**

```cpp
// Integration test for spec §Batch-B Task 6: edit -> save -> reload -> edit persists.
#include "engine/core/reflection/type_registry.h"
#include "engine/ecs/world.h"
#include "engine/scene/components/transform.h"
#include "engine/scene/scene_serializer.h"
#include "engine/scene/scene_world.h"
#include "engine/serialization/reflection_registry.h"

#include <gtest/gtest.h>

#include <vector>

TEST(SceneSaveLoadRoundtrip, EditedTransformPersistsAcrossSaveLoad) {
    duct::core::TypeRegistry typeRegistry;
    duct::serial::ReflectionRegistry reg(typeRegistry);
    ASSERT_TRUE(duct::scene::Transform::RegisterReflection(reg).IsOk());

    // 1. Build a scene, edit a Transform position (simulating an Inspector write).
    duct::ecs::World world1;
    duct::scene::SceneWorld scene1{world1};
    duct::scene::SceneSerializer saver{typeRegistry};
    auto e = scene1.CreateEntity().Unwrap();
    ASSERT_TRUE(scene1.SetTransform(e, duct::scene::Transform{
        .position = {3.0F, 4.0F, 5.0F}, .rotation = {}, .scale = {1.0F, 1.0F, 1.0F}}).IsOk());

    // 2. Save.
    auto bytes = saver.Save(scene1);
    ASSERT_TRUE(bytes.IsOk()) << bytes.GetMessage();
    ASSERT_FALSE(bytes.Unwrap().empty());

    // 3. Load into a fresh scene.
    duct::ecs::World world2;
    duct::scene::SceneWorld scene2{world2};
    auto loadResult = saver.Load(scene2, bytes.Unwrap());
    ASSERT_TRUE(loadResult.IsOk()) << loadResult.GetMessage();

    // 4. The edited position survives.
    ASSERT_EQ(scene2.GetSceneEntityCount(), 1u);
    // Locate the entity by its persisted SceneEntityId (round-trip identity).
    auto sceneId1 = scene1.GetSceneId(e);
    ASSERT_TRUE(sceneId1.has_value());
    auto e2opt = scene2.FindBySceneId(*sceneId1);
    ASSERT_TRUE(e2opt.has_value());
    const auto& t2 = world2.GetComponent<duct::scene::Transform>(*e2opt).Unwrap().get();
    EXPECT_FLOAT_EQ(t2.position.x, 3.0F);
    EXPECT_FLOAT_EQ(t2.position.y, 4.0F);
    EXPECT_FLOAT_EQ(t2.position.z, 5.0F);
}
```

- [ ] **Step 3: 构建、运行、回归**

运行：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
然后：`.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure -R duct_test_scene_save_load_roundtrip`
预期：PASS。**这条测试不依赖 A**——它只验证 Save/Load 往返，是 B 持久化层的核心验收。若 A 尚未落地，本测试仍应绿（不涉及 simulation 域）。

- [ ] **Step 4: 提交**

```bash
git add tests/integration/editor/test_scene_save_load_roundtrip.cpp tests/integration/editor/CMakeLists.txt
git commit -m "test(scene): integration test for editor save/load roundtrip"
```

---

## 最终验证

六个任务全部完成后：

- [ ] **完整单元 + 集成套件（NMake，watchdog 包装）：**

```
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake-no-benchmark --output-on-failure
```
预期：全部绿色，包括 A 的 `duct_test_dual_domain_handoff`（若 A 已落地）、Task 1 的 `duct_test_component_editor_registry`、Task 6 的 `duct_test_scene_save_load_roundtrip`。

- [ ] **Linux 可移植性检查（捕获仅 MSVC 构造）：**

```
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```
预期：通过 WSL 在 gcc + clang 下配置、构建并测试。

- [ ] **手动验证编辑器写回（需 GPU + 显示，非 CI）：**

```
.\build\debug-nmake\editor-app\duct_editor.exe
```
手动：选中实体 → Inspector 改 Transform.position → 视口内物体移动（证明 A 的 render 域消费了 dirty）→ File → Save → 重启编辑器（若有 Load 入口；否则用 runtime 验证 scene 文件）→ 位置持久。**注**：runtime 当前是否加载 `editor_default.scene` 需在 Task 5 后核实 `runtime-app` 的 scene 加载路径；若不加载，手动验证降级为「scene 文件存在且非空 + 字节可被 SceneSerializer::Load 重新解析」（Task 6 已覆盖后者）。

- [ ] **确认无架构文档漂移：** 本计划在 **现有 target 内** 新增源文件：`duct_ecs` 加 `component_editor_registry.h/.cpp`、`editor_panels` 加 `property_writeback.h/.cpp`（均编辑对应 `CMakeLists.txt` 的 sources 列表，**非新 target**）；修改 editor_ui/editor_framework/editor_panels/editor render path（均在现有 target 内）；新增测试 target（tests 不触发 archmap）。**不新增模块、不新增模块间依赖边、不改任何 front-matter status**——新增文件落在已存在的模块边界内，archmap 以模块（target）为节点，故无需重新生成。健全性检查：

```
git diff --check
```
预期：无空白字符错误。若触及任何 `docs/architecture/**` front-matter（不应发生），按 `AGENTS.md` archmap 工作流处理。

- [ ] **更新 `CODEBASE_REALITY.md` / `IMPLEMENTATION_STATUS.md`：** B 完成后，两文档中 Editor 相关条目（`editor-panels`、`editor-framework`、`Editor Foundation` 行）的「只读」「未实现写回/Scene save」表述需更新为「已实现」。这是文档同步规则（agent-coding-guidelines §9）的强制项。

---

## 自检（计划作者已完成）

**1. 规格覆盖** — 设计决策的每个元素都映射到任务：

| 规格元素（设计决策） | 任务 |
|---|---|
| 新增并行 mutable registry，不破坏只读契约（决策 1） | Task 1（`ComponentEditorRegistry`）+ Task 1 Step 8（只读回归） |
| PropertyRenderer 可写重载，renderer 不写存储（决策 2） | Task 2 |
| 写回经 `PropertyInfo::SetRawValue`（决策 3） | Task 4 Step 3（`onWrite` 闭包内） |
| 写回 Transform 后 `MarkTransformDirty`，非 Transform 不标（决策 4） | Task 4 `WriteReflectedProperty`（依 `componentTypeHash` 自判，非调用者传 bool） |
| E4 enum 写回用 Combo，无新基础设施（决策 5） | Task 2 Step 4（`DrawEnumWriteable`） |
| dirty 标志 + scenePath 归 EditorRenderPath::Impl（决策 6） | Task 5 Step 1 |
| Save 固定默认路径，无 file picker（决策 7） | Task 5 Step 3 |
| 不做 Undo/file picker/Gizmo/Asset Browser（决策 8） | 各任务的「范围外」声明 |

**2. 占位符扫描** — 每个代码步骤展示完整代码（除 Step 4a 的 `RegisterCameraReflection` 扩展，因需先读其当前实现——明确标注「先核实」而非编造签名）。运行步骤展示确切命令与预期结果。测试覆盖边界（renderer 无输入不误报、写回真改存储、Save/Load 往返）诚实标注（Task 2/4 测试策略说明）。

**3. 类型一致性** — 跨任务已验证：
- `ComponentEditorRegistry::Accessor = std::function<Result<void*>(World&, EntityHandle)>` — Task 1 声明与实现一致；包 `World::GetComponent<T>()`（非 const，`world.h:74`）返回 `std::reference_wrapper<T>`，取地址得 `void*`。
- `MutableComponentInstanceView{ void* instance; std::uint64_t typeHash; }` — Task 1、3、4 一致。
- `PropertyWriteCallback = std::function<Result<void>(const PropertyInfo&, const void*)>` — Task 2、4 一致；返回 `Result<void>` 使写回失败可传播（`DrawComponent` 遇 `Err` 即停并上抛）。
- `duct::editor::WriteReflectedProperty(const PropertyInfo&, void*, const void*, SceneWorld&, EntityHandle, std::uint64_t componentTypeHash) -> Result<void>` — Task 4 写回链路单一事实源（dirty side-effect 依 typeHash 自判），InspectorPanel 写回调与单测共用。命名空间 `duct::editor`（与 `InspectorPanel` 一致）。
- `duct::editor::WriteBinaryFile(const std::filesystem::path&, std::span<const std::byte>) -> Result<void>` — Task 4/5 save-to-disk IO 单一事实源（mkdir + open + write + 错误契约）。`SaveSceneNow` 委托它；单测直接覆盖其 IO 分支。
- `PropertyInfo::SetRawValue(void*, const void*) -> Result<void>` — `type_registry.h:121`；Task 4 `onWrite` 调用匹配。
- `SceneSerializer::Save(const SceneWorld&) -> Result<vector<byte>>` — `scene_serializer.h:21`；Task 5、6 调用匹配。
- `SceneWorld::MarkTransformDirty(EntityHandle) -> Result<void>` — `scene_world.h:48`；Task 4 调用匹配。
- `Transform::StaticTypeHash()` — 经 `DUCT_REFLECT_BEGIN_STABLE` 定义（`transform.cpp:3`）；Task 3、4、6 引用匹配。
- `SceneWorld::GetWorld() -> World&`（非 const，`scene_world.h:26`）— Task 4 `Draw` 用非 const 重载。

**4. 已知风险与诚实标注：**
- **ImGui 输入注入不可用**：Task 2/4 的 renderer 测试断言「契约结构 + 不误报」，而非「用户键入触发」。真写回由 Task 4 直接驱动回调路径 + Task 6 往返覆盖，手动验证覆盖交互。
- **Step 4a（`RegisterCameraReflection` 扩展）**：未读到其当前实现，明确要求「先核实签名」而非给出可能错误的代码。
- **Ctrl+S 键绑定**（Task 5 Step 2 注）：标为可选增强，若超时留 TODO。
- **runtime 是否加载 `editor_default.scene`**（最终验证手动项）：标为「需在 Task 5 后核实」，降级方案已给。

未发现致命缺口。所有「陷阱」均已映射到具体步骤或诚实标注为后续工作。

---

## 与路线图的关系

本 spec 完成后，A 的路线图中 B 条目的全部 deliverable 落地。**后续 D（N2 networking replication pilot）**此时可复制 B/A 产出的真实权威 Transform 状态，并受益于 B 的「Inspector 可调参 + 可保存」用于网络调试。**C（渲染/基础设施加固）**保持雷达上，按 A 路线图姿态「仅在压力真实时拉入」，不因 B 而提前。

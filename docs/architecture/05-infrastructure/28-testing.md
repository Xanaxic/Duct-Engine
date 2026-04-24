# L?: Testing Strategy

## 职责

定义引擎的测试体系和工具链。保证各模块在开发中不引入回归错误。**测试不是"后续补"的工作——从 Phase 0 开始写。**

## 依赖

- `15-build-system.md` — CMake 测试集成

---

## 测试金字塔

```
        ╱  E2E Tests  ╲         少量，慢，测试完整场景
       ╱────────────────╲
      ╱  Integration Tests ╲     中量，中速，测试模块间交互
     ╱──────────────────────╲
    ╱    Unit Tests           ╲   大量，快速，测试单个函数/类
   ╱──────────────────────────╲
```

---

## Unit Tests

### 框架：Catch2 或 doctest

```
选择 doctest: 单头文件、编译快、与 Catch2 语法兼容
```

### 覆盖目标

| 模块 | 测试重点 |
|------|---------|
| Math | 向量/矩阵/四元数运算正确性、边界、NaN |
| Memory | 分配器泄漏、对齐、OOM 处理 |
| ECS | Entity 创建/销毁、Component 读写、Archetype 迁移、Query 正确性 |
| Serialization | 序列化→反序列化往返一致性、版本迁移 |
| Job System | 并行正确性（无 data race）、工作窃取 |
| Resource | Handle 引用计数、加载/卸载生命周期 |
| VFS | 路径解析、优先级、Pak 读写 |

### 示例

```cpp
TEST_CASE("ECS - Entity creation and component access") {
    World world;
    Entity e = world.CreateEntity("Transform", "MeshRenderer");

    REQUIRE(world.HasComponent<Transform>(e));
    REQUIRE(world.HasComponent<MeshRenderer>(e));
    REQUIRE_FALSE(world.HasComponent<RigidBody>(e));

    auto& t = world.GetComponent<Transform>(e);
    t.position = float3(1, 2, 3);
    world.SetComponent(e, t);

    auto& t2 = world.GetComponent<Transform>(e);
    REQUIRE(t2.position.x == Approx(1.0f));
}
```

---

## Integration Tests

测试多个模块协作：

```
示例:
  "创建窗口 → 初始化 Vulkan → 渲染一帧 → 验证 Swapchain 有效"
  "加载纹理资源 → 绑定到 Material → 渲染预览 → 截图对比"
  "ECS World 序列化 → 写入文件 → 反序列化 → 验证所有 Entity 恢复"
```

**截图对比测试**：渲染预期画面 → 保存 reference 截图 → 后续测试对比差异（容忍 1% 像素差异）。

---

## 性能测试 (Benchmark)

```
Benchmark 示例:
  "ECS: 遍历 100k Entity 的 Query 耗时"
  "Math: 10M 次矩阵乘法平均耗时"
  "Allocator: TLSF vs Pool 分配 1M 次对比"
```

**性能回归门槛**：超过上一次基准 10% → 测试失败。

---

## CI/CD 集成

### 每次 Push 触发

```
CI Pipeline:
  1. Build (Debug + Release, Windows + Linux)
  2. Unit Tests (全部)
  3. Integration Tests (核心流程)
  4. Lint (clang-tidy / clang-format check)
  5. Sanitizers:
     Debug: AddressSanitizer + UndefinedBehaviorSanitizer
     Optional: ThreadSanitizer (慢)
  6. (可选) Benchmark Regression Check
```

### 推荐 CI 平台

**GitHub Actions**（跨平台、免费额度充足）。

---

## 渲染回归测试

### 方法：Golden Image Test

```
Golden Image Test:
  1. 初始化渲染器（Headless，无窗口）
  2. 渲染特定场景到 RenderTexture
  3. Readback 到 CPU
  4. 与 reference PNG 像素对比
  5. 差异 < 0.5% → PASS
```

**挑战**：不同 GPU/驱动可能产生微小差异 → 容忍度调大，或指定测试 GPU。

---

## 编辑器测试

```
编辑器集成测试:
  "创建 Entity → Inspector 修改属性 → Undo → 验证属性恢复"
  "拖入纹理到 Asset Browser → 验证缩略图生成"
  "Play Mode 切换 → 验证复制了正确的 World 状态"
```

---

## 物理测试

```
Physics Tests:
  "Box 自由落体 → 验证 t=1s 时高度 ≈ h - 1/2gt²"
  "Raycast 命中静态平面 → 验证命中点和法线"
  "碰撞回调 → 验证 CollisionEvent phase=Enter 触发"
```

---

## 测试基础设施

```
测试目录结构:
  tests/
  ├── unit/
  │   ├── math/
  │   ├── memory/
  │   ├── ecs/
  │   └── serialization/
  ├── integration/
  │   ├── rendering/
  │   ├── resource/
  │   ├── physics/
  │   ├── editor/
  │   └── fixtures/         ← 测试资产（最小纹理/模型）
  ├── benchmark/
  ├── regression/
  │   └── golden_images/    ← 渲染参考截图
  └── CMakeLists.txt
```

---

## 设计决策

| 决策 | 理由 |
|------|------|
| doctest 框架 | 编译极快，单头文件，无依赖 |
| Phase 0 开始写测试 | 越晚写成本越高 |
| Golden Image 测试 | 渲染回归唯一可靠方案 |
| 跨平台 CI | 防止平台特定 bug |

---

## 被依赖

- 所有模块（测试覆盖）

# Batch 3 — 资源与并发契约（GPU 缓存只做统计/预算）

> Wave 3｜类别 HARDEN｜范围 IG-060 / IG-067 + IG-061(降级)｜依赖：Batch 0｜建议分支 `foundation/batch-3-concurrency`
> 目标：给 `ResourceRegistry` 与 VFS 明确并发契约并强制；GPU 缓存**只加统计 + 预算告警，不做 eviction、不新增直接 destroy**（按 S7）。本 batch 末把 TSan 转 required。
> 前置标准：S4（并发）、S7（GPU 生命周期）。

---

## 复用：已有的线程归属断言模式（直接照搬）
实测 `engine/resource/resource_load_queue.{h,cpp}` 已实现 debug 线程归属：
- `.h`：`#if defined(DUCT_DEBUG)||defined(DUCT_DEVELOPMENT)` 下 `std::thread::id ownerThread_;`
- `.cpp:41` 构造捕获 `std::this_thread::get_id()`；`:165-172 CheckOwnerThread()` 用 `DUCT_ASSERT` 比对；所有公共 API 首行调用（`Submit:51` 等）。release 无开销。

**Batch 3 的并发契约就照这个模式做**（单线程归属断言），除非某类型确需内部同步。

---

## 改动清单

### 3.1 ResourceRegistry 线程契约 + load-in-progress（IG-060）
实测 `engine/resource/resource_registry.h`：私有成员 `slots_(:80) / freeList_(:81) / pathIndex_(:82) / loadedCount_(:83)`；`Load`(:89-172)、`FindLoaded`(:235-271)、`Unload`(:360-404) 全程无锁、无线程检查。同路径重入窗口：`Load` 在 `:109` 查 `pathIndex_`、`:122` `AddRef`、`:154-168` 分配 slot + `AddRef` + 写 `pathIndex_`——两线程并发同路径会各自建 slot/各自 AddRef。

改动：
1. 照 `resource_load_queue` 加 debug `ownerThread_` + `CheckOwnerThread()`，在 `Load/FindLoaded/Unload/ResolveRef` 等所有公共 API 首行调用。头部写明："single-thread-owned; not internally synchronized. Async/streaming must not assume thread-safety（IG-060）。"
2. **load-in-progress 状态**：在 `Slot` 加一个 `loading` 标记（或 `ResourceState::Loading`），`Load` 进入时若同路径已 in-progress 则按契约处理（单线程下不会并发，但要防"加载回调里再次 Load 同路径"的重入双计数）——至少加 `DUCT_ASSERT` 检出重入。
> 若未来确定要多线程加载：那时改为内部 mutex/分片锁，但**那是异步加载特性（DEFER）**，本 batch 只钉契约 + 断言。

### 3.2 VFS 线程契约（IG-067）
实测 `engine/core/io/vfs.h:20-26` 注释"NOT thread-safe"，`mounts_`(:82) 无同步；`ReadText`(:223-290)/`ReadBinary`(:292-359) 遍历 mounts。

改动：同模式加 debug `ownerThread_` + `CheckOwnerThread()` 于公共 API 首行（Mount/Unmount/ReadText/ReadBinary/Resolve 等），把"注释说不安全"升级为"**断言强制**"。契约注释保留并指明已强制。
> 注：本 batch 不改 IG-049 的"读失败 fallback 吞错"语义（那是独立条目，按 register P4 后续处理）；只加并发强制。

### 3.3 GPU 缓存：统计 + 预算告警，**不 evict**（IG-061，按 S7）
实测三缓存均无任何 size/byte 计费；`DestroyAll` 直接 `device_->Destroy*`：
- `gpu_mesh_cache.cpp`：insert `:40 emplace`，`DestroyAll:45-52`（`:49 DestroyMeshBuffers`）。
- `gpu_texture_cache.cpp`：insert `:104`，`DestroyAll:237-263`（`:244 DestroyTexture` / `:247 DestroySampler`）。
- `gpu_material_cache.cpp`：insert `:196`，`DestroyAll:226-252`（`:233 FreeDescriptorSet` / `:236 DestroyBuffer`）。

改动（**只加观测，不动销毁路径**）：
1. 每个缓存加 `std::size_t residentCount_` 与（可得时）`std::size_t residentBytes_`，在 insert 点（`:40`/`:104`/`:196`）累加，在 `DestroyAll` 清零。
2. 加一个可配置预算（CVar 或常量）+ 超预算 `log::Warn` 告警（在 insert 后检查）。
3. **不新增任何 per-entry destroy / eviction**；现有 `DestroyAll` 的 shutdown 直销**保留**（按 S7 属合法 shutdown 路径）。
4. 暴露只读 getter（`GetResidentCount()` 等）供测试/observability。

> 真正的 bounded eviction 依赖 Batch 3b 的 retirement 队列，本 batch **不做**。

---

> **门禁口径修订（review P2）：本 batch 选定的标准是"单线程归属（owner-thread assertion）"，不是"内部同步"。两者不可混。** 因此：
> - **正向 TSan 测试只跑合法的单线程工作流**（registry/VFS 在单线程下 Load/FindLoaded/Unload/Read），TSan 应零报——这验证"单线程下本来就无竞争"，而不是"并发安全"。
> - **跨线程访问是断言/死亡测试**（debug 下 `CheckOwnerThread()` 触发 `DUCT_ASSERT`），**不是**"并发零竞争测试"。绝不写"多线程并发 Load 同一 registry 期望零竞争"的用例——那会违反本 batch 定下的契约（真要并发零竞争，得改成内部同步，那是异步加载特性，DEFER）。

## 锁定门禁
- `concurrency` label 用例：(a) TSan 下**单线程** Load/FindLoaded/Unload 与 VFS 读 → 零报；(b) debug 下**跨线程**访问 registry/VFS → `CheckOwnerThread()` 断言命中（死亡/断言测试）。
- 死亡/断言测试若无现成 harness，必须用子进程/独立测试可执行体承接预期 abort；不要让普通 CTest 主进程直接 abort 后被误判为失败。
- 缓存"无为 eviction 新增直接 destroy"的代码审查/断言；缓存统计 getter 的单测。
- 本 batch 末 **TSan job 转 required**（仅锁"单线程工作流 TSan 零报 + 既有测试不退化"）。

## 验收清单
- [ ] `ResourceRegistry` / VFS 头部有明确并发契约（**单线程归属**），且 debug 下 `CheckOwnerThread()` 强制；跨线程使用触发断言。
- [ ] `ResourceRegistry` 有 load-in-progress 状态 / 重入断言。
- [ ] 正向 TSan 测试覆盖**单线程**工作流并零报；跨线程为独立断言/死亡测试（**不**做并发零竞争断言）。
- [ ] 三个 GPU 缓存有 resident 计数 + 超预算告警；**无新增 eviction/直接 destroy**；shutdown `DestroyAll` 保留且仅在 `WaitIdle`/idle 下调用（按 S7）。
- [ ] **TSan job 转 required 且本 PR 绿**。

## 命令
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L "unit" --output-on-failure
# Linux TSan：
.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer tsan
```

## 退出条件
TSan required 且本 PR 绿；registry/VFS 并发契约有强制；GPU 缓存可观测且无为 eviction 而做的直接 destroy。

## 不做
不实现异步/流式加载（DEFER）；不做 bounded eviction（依赖 Batch 3b）；不改 IG-049 VFS fallback 语义；不把 registry 改成内部多线程同步（那是异步特性的事）。

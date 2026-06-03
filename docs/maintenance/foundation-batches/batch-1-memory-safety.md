# Batch 1 — 内存安全门禁（真 bug + ASan/UBSan 转 required）

> Wave 1｜类别 FIX｜范围 IG-062 / IG-063｜依赖：Batch 0｜建议分支 `foundation/batch-1-memory-safety`
> 目标：修两处真实整数溢出（越界写隐患）+ 给 pool/linear 分配器定线程契约 + 新增溢出测试，并在本 batch 末把 ASan/UBSan 从 non-blocking 转 **required**。
> 前置标准：S3（内存安全）。

---

## 改动清单

### 1.1 新增 checked-arithmetic 助手（当前无）

实测 `engine/core/` 无任何 checked-mul/add（无 `__builtin_*_overflow`）。新增轻量 header `engine/core/memory/checked_math.h`（或放 `engine/core/math` 视层次，但分配器在 memory 层，就近放 memory）：

```cpp
#pragma once
#include <cstddef>
#include <limits>
namespace duct::memory {
inline constexpr std::size_t kSizeMax = std::numeric_limits<std::size_t>::max();
// 返回 false 表示溢出。可移植实现（不依赖编译器内建）。
[[nodiscard]] constexpr bool CheckedMul(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (a != 0 && b > (kSizeMax / a)) return false;
    out = a * b; return true;
}
[[nodiscard]] constexpr bool CheckedAdd(std::size_t a, std::size_t b, std::size_t& out) noexcept {
    if (b > (kSizeMax - a)) return false;
    out = a + b; return true;
}
} // namespace duct::memory
```
（用 `std::numeric_limits<std::size_t>::max()` + `<limits>`，类型匹配，不用宏 `SIZE_MAX`；保持纯 constexpr 便于编译期/测试。）

### 1.2 修 PoolAllocator 构造溢出（IG-062）

实测 `engine/core/memory/pool_allocator.cpp:22-26`：
```cpp
PoolAllocator::PoolAllocator(std::size_t blockSize, std::size_t maxBlocks)
    : blockSize_(...), userOffset_(...), blockStride_(...),
      maxBlocks_(maxBlocks), storage_(std::make_unique<std::byte[]>(blockStride_ * maxBlocks)) {
```
`blockStride_ * maxBlocks` 无溢出检查。改法：**不能在初始化列表里检查**（storage_ 在那里就分配了）。把容量计算移出初始化列表：在构造体里先 `CheckedMul(blockStride_, maxBlocks_, total)`，溢出 → `Fatal("PoolAllocator", "capacity overflow")`（`Fatal` 签名实测 `engine/core/error/assert.h:7`，`[[noreturn]]`），再 `storage_ = std::make_unique<std::byte[]>(total)`。即把 `storage_` 从初始化列表挪到构造函数体，保留 `DUCT_ASSERT(maxBlocks_ > 0, ...)`。

### 1.3 修 LinearAllocator::Allocate 溢出（IG-062）

实测 `engine/core/memory/linear_allocator.cpp:21-26`：
```cpp
const std::size_t alignedOffset = AlignUp(offsetBytes_, alignment);
const std::size_t required = alignedOffset + size + sizeof(kGuardPattern);
if (required > capacityBytes_) { Fatal("LinearAllocator", "Frame allocator exhausted"); }
```
`alignedOffset + size + guard` 溢出后 `required` 回绕 → 通过容量检查 → 后续 `storage_.get() + alignedOffset` 写 guard 越界。改法：用 `CheckedAdd` 串联（`alignedOffset + size`，再 `+ sizeof(kGuardPattern)`），任一溢出 → 与超容量同样 `Fatal`（或返回拒绝，但该分配器现策略是 Fatal，保持一致）。`AlignUp` 本身 `(value+mask)&~mask` 在 `value` 接近 `SIZE_MAX` 也会回绕——`offsetBytes_` 有界（≤capacity）所以安全，但仍建议对 `alignment` 合法性已有 `DUCT_ASSERT`(18-19)，保留。

### 1.4 定 pool/linear 线程契约（IG-063）

实测 `default_allocator` 有 `mutable std::mutex allocationsMutex_`(.h:24) + `lock_guard`(.cpp:55/78/95)；`pool_allocator.h` / `linear_allocator.h` **无任何同步、无契约注释**。

**决策（推荐）**：这两个是**单线程域分配器**（frame allocator 实测 `memory.cpp:10-15` 是按帧单线程用），不要为它们加锁（加锁改变性能语义、且 LinearAllocator 本就是 per-frame 单线程）。改为**显式声明单线程契约 + debug 线程归属断言**，模式照搬 `ResourceLoadQueue`（见 Batch 3 引用的 `resource_load_queue.cpp:165-172`）：
- 头部注释写明："Not thread-safe by design; single-thread-owned. Use a DefaultAllocator (mutex-guarded) for shared allocation."
- debug 构建捕获 `ownerThread_` + 在 `Allocate`/`Free`/`Reset` 调 `CheckOwnerThread()`（`#if defined(DUCT_DEBUG) || defined(DUCT_DEVELOPMENT)`）。
> 若团队更想要"内部同步"，则照 `default_allocator` 加 `mutable std::mutex` + `lock_guard`。二选一，但**必须写进头部契约**，消除"有的锁有的不锁还没说"的不一致。本计划推荐单线程断言（性能 + 真实用法）。

### 1.5 新增溢出测试（locking gate）

照搬 `tests/unit/core/test_allocator.cpp` 风格（`int main()` + `<cassert>`）与 CMake 注册（`tests/unit/core/CMakeLists.txt:55-66` 的 add_executable/add_test/`LABELS unit` 模式）。新建 `tests/unit/core/test_allocator_overflow.cpp`：
- 构造 `PoolAllocator(blockSize, maxBlocks)`，令 `blockStride * maxBlocks` 溢出 → 期望进程 `Fatal`/abort（用 death-test 风格：fork/子进程，或在本仓约定下断言不可达前已 abort；若无 death-test 设施，则用足够大但不溢出的值验证正常路径 + 一个会触发 `CheckedMul==false` 的内部单元，直接测 `CheckedMul/CheckedAdd` 返回 false）。
- **最稳妥**：单独直接测 `CheckedMul`/`CheckedAdd` 的溢出返回值（纯函数，无需 death-test），并对分配器加一个"接近边界但合法"的成功用例。死亡路径用注释说明依赖 ASan/UBSan job 兜底。
- CMake：`add_test(... )` + `set_tests_properties(duct_test_allocator_overflow PROPERTIES LABELS "unit;memory-safety")`。

### 1.6 ASan/UBSan 转 required（IG-068）

确认 ASan/UBSan 下 `-L unit` + 非 GPU `-L integration` 全绿后，**删除 Batch 0 建的 `asan-ubsan` job 的 `continue-on-error` 行**（两个 sanitizer job 已拆开，此处只动 asan-ubsan）。TSan job 仍保留 `continue-on-error`，留 Batch 3。

---

## 锁定门禁
- `memory-safety` label 的 `CheckedMul/CheckedAdd` 溢出用例（编译期可 `static_assert` 一部分）。
- **已转 required 的 ASan/UBSan job**。

## 验收清单
- [ ] `pool_allocator` / `linear_allocator` 溢出路径用 `CheckedMul/CheckedAdd`，溢出在分配/写入前 `Fatal`。
- [ ] 两个分配器头部有明确线程契约；debug 下有线程归属断言（或内部 mutex）。
- [ ] `test_allocator_overflow` 通过；近边界合法用例通过。
- [ ] ASan/UBSan 下 memory 模块零报错；**ASan/UBSan job 已转 required 且本 PR 绿**。
- [ ] 现有 `test_allocator` 全绿（未回归）。

## 命令
```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L "unit" --output-on-failure
# Linux ASan/UBSan：
.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer asan-ubsan
```

## 退出条件
ASan/UBSan required 且本 PR 绿；溢出路径有红线护栏。（TSan 仍 non-blocking。）

## 不做
不实现内存域/预算/tag 系统（IG-008/040/042，DEFER）；不动 GPU 分配（IG-009）；不改 frame allocator 的 4MB 容量策略（只防溢出，不做动态增长）。

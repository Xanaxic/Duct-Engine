# Batch 0 — 验证基础设施落地（non-blocking 先行）

> Wave 0｜类别 HARDEN｜范围 IG-068 / IG-069 / IG-053 / IG-039｜依赖：无｜建议分支 `foundation/batch-0-verification-infra`
> 目标：让后续所有 batch 的门禁有处可落。**本 batch 不把任何 sanitizer 设为 required**（required 在 Batch 1/3 才落），所以本 PR 自身全绿。
> 前置标准：S6（验证）、S3 第 3 条（CI 必须有 sanitizer）。

---

## 改动清单

### 0.1 新增 sanitizer CMake 预设（IG-068）

`CMakePresets.json` 现有继承链（实测）：`debug`(5-12) → `debug-vcpkg-env`(49-54) → `linux-clang-vcpkg-env`(119-134)；build/test 预设分别在 ~206 / ~276。

**最省事且全覆盖的注入点 = 在新 configure preset 的 `cacheVariables` 里设 `CMAKE_CXX_FLAGS` / `CMAKE_EXE_LINKER_FLAGS`**，不必改每个 target（现有 flag 是 `cmake/CompilerWarnings.cmake` 的 per-target `duct_set_target_warnings`，加 sanitizer 不要走那条，避免漏 target）。

新增 configure 预设（继承 `linux-clang-vcpkg-env`）：

```jsonc
// asan+ubsan
{
  "name": "linux-clang-asan-ubsan",
  "inherits": "linux-clang-vcpkg-env",
  "binaryDir": "${sourceDir}/build/linux-clang-asan",
  "cacheVariables": {
    "CMAKE_CXX_FLAGS": "-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g",
    "CMAKE_EXE_LINKER_FLAGS": "-fsanitize=address,undefined"
  }
},
// tsan（单独 build dir，ASan 与 TSan 不可同时链接）
{
  "name": "linux-clang-tsan",
  "inherits": "linux-clang-vcpkg-env",
  "binaryDir": "${sourceDir}/build/linux-clang-tsan",
  "cacheVariables": {
    "CMAKE_CXX_FLAGS": "-fsanitize=thread -fno-omit-frame-pointer -g",
    "CMAKE_EXE_LINKER_FLAGS": "-fsanitize=thread"
  }
}
```

对应 build 预设（`configurePreset` 指同名）与 test 预设（`configuration: Debug` + `outputOnFailure: true`），照搬 `linux-clang` 测试预设(276-286)结构，命名 `linux-clang-asan` / `linux-clang-tsan`。

> 备选：若想要一个可开关的本地选项，在 `CMakeLists.txt:113-117` 现有 `option(...)` 块加 `option(DUCT_ENABLE_SANITIZERS ...)`，并在顶层 append 到 `CMAKE_CXX_FLAGS`。但 preset 方案更干净、CI 直接用，推荐 preset。

### 0.2 扩展 WSL 验证脚本，让本地命令能真实跑 sanitizer

当前 `tools/run_wsl_linux_verification.ps1` 只接受 `-Compiler gcc|clang|both`，内部固定使用 `linux-gcc-vcpkg-env` / `linux-clang-vcpkg-env` 与普通 test preset。**只加 CMake preset 不够**：后续 batch 若继续调用这个脚本，会以为跑了 sanitizer，实际仍在跑普通 clang。

本 batch 同步给脚本加一个显式参数：
```powershell
[ValidateSet('none', 'asan-ubsan', 'tsan')]
[string]$Sanitizer = 'none'
```
- `none`：保持现状，`-Compiler gcc|clang|both` 均可用。
- `asan-ubsan`：强制 clang，configure/build preset = `linux-clang-asan-ubsan`，test preset = `linux-clang-asan`。
- `tsan`：强制 clang，configure/build/test preset = `linux-clang-tsan`。
- sanitizer 模式仍跑 `check_include_boundaries.py`、`ctest -L unit`、`ctest -L integration -LE 'gpu|window|vulkan'`。

### 0.3 CI 新增 sanitizer job（non-blocking）（IG-068）

照搬 `.github/workflows/ci.yml` 的 `build` job(38-90)，新增**两个独立 job**——`asan-ubsan` 与 `tsan` 分开，各自 `continue-on-error`。**不要**合成一个带 matrix 的 job（review P3）：那样 Batch 1 想把 ASan 转 required、Batch 3 想把 TSan 转 required 时无法独立翻转。分两个 job 后，Batch 1 只删 `asan-ubsan` job 的 `continue-on-error`，Batch 3 只删 `tsan` job 的。

```yaml
  asan-ubsan:
    name: ASan+UBSan
    runs-on: ubuntu-latest
    continue-on-error: true          # Batch 1 末删除此行 → required
    steps:
      # ... checkout / Install deps / Set VCPKG_ROOT 同 build job ...
      - name: Configure
        run: cmake --preset linux-clang-asan-ubsan
      - name: Build
        run: cmake --build --preset linux-clang-asan-ubsan
      - name: Test (unit)
        run: ctest --preset linux-clang-asan -L unit --output-on-failure
      - name: Test (integration, no GPU)
        run: ctest --preset linux-clang-asan -L integration -LE "gpu|window|vulkan" --output-on-failure

  tsan:
    name: TSan
    runs-on: ubuntu-latest
    continue-on-error: true          # Batch 3 末删除此行 → required
    steps:
      # ... 同上，preset 换 linux-clang-tsan / 测试 preset linux-clang-tsan ...
```

**精确命令很重要**：GPU/window/vulkan 集成测试也带 `integration` label（实测 `tests/integration/rendering/CMakeLists.txt:14-18`），必须 `-LE "gpu|window|vulkan"` 排除，与现有 `ci.yml:90` 一致。不要写成 `-L integration` 全跑。

> 备选：若坚持单 job + matrix，则 `continue-on-error` 必须**矩阵级**（`continue-on-error: ${{ matrix.soft }}`，各矩阵项各自一个 `soft` 布尔），不能用 job 级——否则无法独立翻转。推荐直接两个 job，最清晰。

### 0.4 引入 risk label 体系（IG-053）

现有 label（实测 grep）：`unit` / `integration` / `benchmark` / `vulkan` / `gpu` / `window` / `tools` / `asset_to_frame` / `smoke`。注册模式（实测 `tests/integration/tools/CMakeLists.txt:29-32`）：

```cmake
set_tests_properties(<target> PROPERTIES LABELS "integration;tools")
```

新增 risk label（追加到现有 LABELS，分号分隔，**不删旧 label**）：`asset-identity` / `memory-safety` / `concurrency` / `persistence` / `golden` / `migration` / `contract`。本 batch 只给**已存在**的相关测试补标（后续 batch 新建测试时自带标）：
- `persistence` / `asset-identity`：`tests/unit/tools/test_asset_database.cpp`、`test_asset_manifest_json.cpp`、`tests/unit/serialization/test_*`。
- `memory-safety`：`tests/unit/core/test_allocator.cpp`。
- 暂不强制全覆盖；缺的由对应 batch 补。

### 0.5 统一 temp dir，清除 std::rand()（IG-039）

`tests/shared/temp_dir.h` API（实测 23-56）：`TempDir::Create(label) -> Result<TempDir>`，析构自动 `Cleanup()`；`Path()` / `Subpath(rel)`。

唯一违规文件：`tests/unit/tools/test_manifest_load_and_mount.cpp`，**13 处** `std::rand()` 构造临时路径（行 117/160/201/230/254/284/317/342/372/405/435/471/512）。逐处改为：
```cpp
auto td = duct::tests::TempDir::Create("lu1");
assert(td.IsOk());
auto dir = std::move(td).Unwrap();
// 用 dir.Path() / dir.Subpath("...") 替换原 std::filesystem::temp_directory_path()/("duct_test_lu1_"+rand())
// 删除手写的 create_directories / remove_all（析构负责清理）
```
确认该测试 CMake 已链接到能访问 `tests/shared` 的 include（其它用 TempDir 的 integration 测试可参照）。

### 0.6（可选、non-blocking）coverage + fuzz 骨架（IG-069）

- coverage：加 `linux-gcc-coverage` 预设（`--coverage`），CI 出 lcov 报告，**non-blocking**，先只覆盖 persistence/identity/memory 模块。
- fuzz：为 `binary_reader` / 场景加载 / manifest-json / 路径规范化建空的 libFuzzer 目标骨架（可留到 Batch 2 末尾接 seed corpus）。本 batch 可只占位，不强制。

---

## 锁定门禁
- 本 batch 只交付**能跑的 non-blocking** sanitizer job + label 体系 + 无 `std::rand()`。**不设任何 required**。

## 验收清单
- [ ] `linux-clang-asan-ubsan` / `linux-clang-tsan` 预设 configure+build 通过。
- [ ] `tools/run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer asan-ubsan` 与 `-Sanitizer tsan` 会选择 sanitizer presets，不再误跑普通 `linux-clang`。
- [ ] CI sanitizer job 能跑出报告（**红也接受**，因 `continue-on-error`，正好暴露 Batch 1 目标）。
- [ ] sanitizer 测试命令使用 `-LE "gpu|window|vulkan"`。
- [ ] risk label 已加到相关已存在测试；`ctest -L asset-identity` / `-L memory-safety` 能筛到用例。
- [ ] `test_manifest_load_and_mount.cpp` 无 `std::rand()`；`grep -rn "std::rand" tests/` 为空。
- [ ] 本 PR 在现有 required gate 上全绿。

## 命令
```powershell
# 本地 Windows 仍按主路径验证未回归：
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake -L unit --output-on-failure
# Linux/CI 验证 sanitizer 预设可 configure（WSL）：
.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer asan-ubsan
.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer tsan
```

## 退出条件
CI 能在 ASan/UBSan/TSan 下跑非 GPU 测试集；label 可定向筛选；本 PR 自身全绿。required 状态留给 Batch 1（ASan/UBSan）与 Batch 3（TSan）。

## 不做
不修任何 sanitizer 报出的 bug（那是 Batch 1/3 的事）；不把任何 sanitizer 设 required。

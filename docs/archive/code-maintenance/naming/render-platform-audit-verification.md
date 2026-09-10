# Rendering / Platform 命名执行 — 验证范围

状态：2026-09-09 Codex 已裁定。仅在 193 项批准映射执行完并通过静态等价检查后使用。

唯一目标表：[render-platform-verification.tsv](render-platform-verification.tsv)。表含 **45 个构建目标，其中 41 个目标运行测试，4 个只构建**。它们已在当前 `build/debug-msvc-ninja/build.ninja` 中核实存在；核实不等于已经构建或运行。

## 范围与选择依据

- 35 个 unit 目标直接拥有命中批准标识符的测试源码；含 Windows D3D12 条件目标与 startup source-list。新增 6 个入口/传递消费者目标：RHI adapter/device-lost、presentation retirement、GPU progress、Editor chrome、Vulkan command list。
- 构建产品 `duct_editor`、`duct_runtime` 和后端库 `duct_rhi_vulkan`、`duct_rhi_d3d12`，确保公共接口的真实调用方与两后端编译。
- 目标表 `test_dir` 非空的行逐个发现并运行 `^<target>(::|$)`，每个过滤器发现数必须非零。不能用一个大 regex 的非零结果替代逐项核对。
- startup 的 Linux 条件文件、labs 和 GPU integration 消费者同步源码引用并做精确映射核对，但本批不运行它们的构建/测试。结论必须明确这些配置未编译；不据此宣称 Linux/GPU/实验程序通过。
- 本批不改类型布局、算法、访问/同步或平台策略，因此不自动启动全量 build/CTest、GPU strict、WSL、benchmark、人工 UI、archmap 生成。若实际出现需要改变这些语义才能编译的情况，已超纯改名，报告并停下相关项。

## 预算与复用

- **一次具名增量构建，最多 40 分钟；41 个过滤器合计测试预算 10 分钟。** 这是包含 RHI 公共头扇出的整批预算，不是每组可花 50 分钟。
- 直接 Ninja `-n` 预览一次，记录重编/链接任务数；若有 cache 丢失、重新配置到其他树、无关顶层目标或预计超预算，不启动不受控真实构建，报告具体范围。
- 未改源码前不构建；不每组构建；不在完成后为了提交重复构建。出现可解释的映射/限定名编译失败，只补跑失败后的受影响目标，计入总预算。
- 已有 UI 953 个测试和本轮只读审计不能复用为新代码验证。若另有确切相同源码、配置与产物的测试，可给出 fingerprint 对应后复用。
- 不清缓存、不换树、不并发两次 Ninja。Editor 锁文件按现有规则识别，不能杀不明进程或另建编译树。

## 命令入口（执行者整批完成后使用）

先在 PowerShell 从现有缓存读取 Ninja 路径，直接预览，不经过 wrapper 转发 `-- -n`：

```powershell
$rpTargets = Import-Csv docs/archive/code-maintenance/naming/render-platform-verification.tsv -Delimiter "`t"
$rpBuildTargets = @($rpTargets.target | Select-Object -Unique)
$rpMakeLine = Select-String -Path build/debug-msvc-ninja/CMakeCache.txt -Pattern '^CMAKE_MAKE_PROGRAM:FILEPATH='
if (@($rpMakeLine).Count -ne 1) { throw 'Expected one configured Ninja path' }
$rpNinja = $rpMakeLine.Line.Split('=', 2)[1]
& $rpNinja -C build/debug-msvc-ninja -n @rpBuildTargets
if ($LASTEXITCODE -ne 0) { throw 'Ninja dry-run failed' }
```

确认范围后，一次具名构建，保存原始日志：

```powershell
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 2400 -IdleTimeoutSeconds 300 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja --target @rpBuildTargets
if ($LASTEXITCODE -ne 0) { throw 'Named build failed; classify before retry' }
```

测试按 TSV 给出的模块目录操作，**先发现每个过滤器**，再执行一次。下面是单行模板，实际 target/目录来自 TSV，不是全仓 discovery：

```powershell
ctest --test-dir $rpRow.test_dir -N -R $rpFilter
# 保存输出并确认匹配数 > 0，再执行；$rpFilter = '^' + [regex]::Escape($rpRow.target) + '(::|$)'
.\tools\run_with_watchdog.ps1 -TimeoutSeconds 600 -IdleTimeoutSeconds 120 -- .\tools\with_msvc_env.ps1 ctest --test-dir $rpRow.test_dir -R $rpFilter --output-on-failure --no-tests=error
```

执行脚本应在两条命令后检查退出码，发现阶段失败不能继续假定有测试。总预算到达后不追加下一个过滤器。可以在本批私有日志目录写循环脚本；不要为这次交接新建公共测试框架。

## 静态证明与交付

执行 [批次记录](batches-2026-09-09.md) 的映射重放、literal/TEST 保护、限定名记录要求。原 rename checker 不理解保护区，按主计划分别报告原始退出码和精确重放结果，不能抹掉失败或扩大 `--allow` 吞掉源码。

最后 `git diff --check`；维护文档和映射的新文件也做空白/TSV 结构检查。仅正文标识符同步不触发 archmap；不能未经许可改 front-matter 后又免掉其检查。

日志目录：`build/verification/maintenance-render-platform-rename/`。首个完整命令输出必须保留，聊天只报摘要。报告实际 build/CTest 退出码、逐过滤器 discovered/passed/failed/skipped、源码 fingerprint、受保护字符串/TEST 一致性、未验证的平台。构建失败的旧 exe 不能当本次测试产物。

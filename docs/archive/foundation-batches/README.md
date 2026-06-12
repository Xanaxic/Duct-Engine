# Foundation Batches — 可执行实施计划

这些是 `../industrialization-foundation-plan.md` 各 Wave 的 **file:line 级可执行拆解**。一个 batch 一个独立分支/PR。

> 阅读顺序 = 执行顺序。每个 batch 文档自带：前置标准(S1–S7) → 改动清单(精确到文件/函数/行) → 新增文件 + CMake 注册 → 锁定门禁 → 验收清单 → 构建/测试命令 → 退出条件。
> 铁律(来自 plan §0)：**No fix lands without a locking gate**；**新加的 required gate 必须在它合并的那个 PR 里就是绿的**。

| Batch | 文件 | 范围(IG) | 类别 | 依赖 | 当前状态 |
|---|---|---|---|---|---|
| 0 | [batch-0-verification-infra.md](batch-0-verification-infra.md) | IG-068/069/053/039 | HARDEN | 无 | 已落地 |
| 1 | [batch-1-memory-safety.md](batch-1-memory-safety.md) | IG-062/063 | FIX | Batch 0 | 已落地 |
| 2 | [batch-2-identity.md](batch-2-identity.md) | IG-001/020/021/033/057/058/059 | FIX/HARDEN | Batch 0 | 已落地 |
| ↳ 2a-i | （同上）源身份 sidecar + 强类型 + DB 索引化 | IG-001/020/033/057(src) | FIX/HARDEN | Batch 0 | 已落地 |
| ↳ 2a-ii | （同上）ArtifactId + SHA-256 + 内容哈希 | IG-021/057(artifact) | FIX | 2a-i | 已落地 |
| ↳ 2b | （同上）字节序不变量 + type hash 防碰撞 | IG-058/059 | FIX/HARDEN | Batch 0 | 已落地 |
| 3 | [batch-3-concurrency.md](batch-3-concurrency.md) | IG-060/067/061(降级) | HARDEN | Batch 0 | 已落地 |
| 3b | [batch-3b-gpu-retirement.md](batch-3b-gpu-retirement.md) | IG-025(最小) | FIX | Batch 3 | 已落地 |
| 4 | [batch-4-rendering-robustness.md](batch-4-rendering-robustness.md) | IG-064/065/066 | FIX/HARDEN | 无(可并行) | 已实现；GPU/window gate 需硬件环境复跑 |

> Batch 4 的无 GPU 锁定门禁已覆盖 SUBOPTIMAL 策略、FIFO fallback、image count / frame slot
> 对账。真实 resize/SUBOPTIMAL 路径仍需要 `debug-vcpkg-gpu` 或等价 GPU/window runner 复跑。

> 仓库构建/测试入口（Windows NMake）：
> `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
> `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -L unit`
> Linux：普通跨编译器用 `.\tools\run_wsl_linux_verification.ps1 -Compiler both`；sanitizer 用 Batch 0 扩展后的 `.\tools\run_wsl_linux_verification.ps1 -Compiler clang -Sanitizer asan-ubsan|tsan` 或 CI 等价 job。

<!-- markdownlint-configure-file {"MD024": false, "MD031": false, "MD032": false, "MD036": false, "MD040": false, "MD060": false} -->

# Batch B7 — Core backlog ledger cleanup

> 文档性质:可分发给次级模型执行的任务计划(execution spec)。
> 创建日期:2026-06-13
> 上游路线图:`docs/plans/core-foundation-and-benchmark-batch-breakdown.md`(本 spec 是其 B7)。
> **本批次是 docs-only ledger cleanup,不写 C++。**
>
> 本批次目标:把 B7 从旧版“把 VFS/time/logging/config/containers 延后登记”的含糊状态,收敛为真正的
> backlog ledger:五个 core 硬化项已经提升为 B8-B12;B7 只登记 networking、完整 crash/minidump、
> deeper diagnostics 等前置未齐的未来项。

---

## 0. 范围

### 0.1 范围内

- 更新:
  - `docs/plans/core-foundation-and-benchmark-macro-plan.md`
  - `docs/plans/core-foundation-and-benchmark-batch-breakdown.md`
- 核对:
  - B8-B12 已有独立 spec。
  - B7 不再重复描述 B8-B12 的实现计划。

### 0.2 范围外

- 不写 C++。
- 不新建 docs 顶层目录。
- 不新增 networking/crash/diagnostics 详细实现 spec。
- 不把 backlog 项伪装成当前阶段可执行代码任务。

---

## 1. Backlog entries

B7 ledger must keep only true deferred items:

- Networking foundation:
  - depends on memory domain, handle pool, string-id, serialization identity gates.
  - belongs above core, not this foundation batch.
- Full crash/minidump pipeline:
  - B11 may provide logging emergency hook.
  - full capture/symbolication/upload/reporting is separate infra/debugging work.
- Deep diagnostics:
  - trace export, remote telemetry, long-run diagnostics.
  - profiler is already not the weak point for this B-phase.

Do not re-add:

- allocator-aware containers (B8).
- time (B9).
- VFS (B10).
- logging failure model/async/ring (B11).
- config snapshot (B12).

---

## 2. Required edits

1. In macro plan:
   - Ensure §0.3 says B8-B12 are promoted first-class phases.
   - Ensure B-Phase 7 lists only true deferred backlog.
2. In batch breakdown:
   - Ensure B7 section says docs-only ledger.
   - Ensure “已展开为 execution spec” includes B8-B12 and, after this work, B1-B7.
   - Ensure dependency graph shows B7 as no-code ledger, not hard dependency for B8-B12.
3. Run grep checks.

---

## 3. Verification

```powershell
rg -n "B-Phase 7|### B7|B8|B9|B10|B11|B12|Networking|crash|minidump|diagnostics" docs\plans\core-foundation-and-benchmark-macro-plan.md docs\plans\core-foundation-and-benchmark-batch-breakdown.md
rg -n "VFS.*延后|time.*延后|logging.*延后|config.*延后|containers.*延后" docs\plans\core-foundation-and-benchmark-macro-plan.md docs\plans\core-foundation-and-benchmark-batch-breakdown.md
git diff --check -- docs\plans\core-foundation-and-benchmark-macro-plan.md docs\plans\core-foundation-and-benchmark-batch-breakdown.md
```

No build/test required for B7 itself because it is docs-only.

---

## 4. Stop conditions

Stop and report if:

- owner wants networking/crash/diagnostics expanded now; that is a new plan, not B7 cleanup.
- macro plan and breakdown disagree about B8-B12 promotion.
- a new docs location seems needed; re-read `docs/README.md` and avoid new folder.

---

## 5. DoD

- [ ] B7 clearly docs-only.
- [ ] B8-B12 are not described as delayed backlog.
- [ ] true deferred backlog remains visible.
- [ ] no new docs folder.
- [ ] `git diff --check` clean except known line-ending warnings.

---
name: duct-engine-task-executor
description: Execute approved Duct-Engine implementation tasks from a plan while following project docs and coding constraints. Use when the user asks to implement a plan, complete a batch, write code according to a Markdown spec, fix verified review findings, run builds/tests, or commit task work while respecting Duct architecture, AGENTS.md, agent-coding-guidelines, and project overrides.
---

# Duct Engine Task Executor

## Purpose

Implement Duct-Engine tasks according to the approved plan and project rules. Do not improvise a different architecture just because it is faster.

## Required Reading

Before editing code, read:

1. The approved plan or issue/task text
2. `AGENTS.md`
3. Relevant `docs/architecture/**` docs
4. `docs/engineering/agent-coding-guidelines.md`
5. `docs/engineering/project-coding-overrides.md` if non-empty
6. Existing source, tests, CMake, and checker scripts for the touched area

If no plan exists and the task has architectural risk, stop and write or request a plan before coding.

## Execution Rules

- Follow the plan unless repo reality proves it is stale or unsafe.
- If the plan is wrong, do not silently deviate. Explain the mismatch, update the plan if authorized, then implement the corrected path.
- Keep edits scoped to the task. Do not perform opportunistic refactors or broad formatting.
- Preserve layer direction and public contracts.
- Do not use shortcut architecture: path hashes as GUIDs, runtime handles as persistent IDs, magic constants, silent fallbacks, fake ownership, or test-only mappings in runtime/public contracts.
- Avoid over-defensive or redundant code. Add wrappers only when they enforce a real invariant, ownership boundary, error policy, cross-platform boundary, or remove meaningful duplication.
- Use project-native patterns: `Result<T>`, explicit errors, RAII, C++20, local naming conventions, and existing module APIs.
- Update docs when public APIs, dependencies, workflows, or validation commands change.

## Implementation Workflow

1. Inspect `git status --short` and identify unrelated changes.
2. Read the required docs and the touched code.
3. Map plan steps to exact files, tests, and CMake targets.
4. Apply the smallest coherent patch.
5. Add or update focused tests for behavior, edge cases, and contracts.
6. Run formatting only on touched files when appropriate.
7. Run targeted verification first, then broader verification when the touched surface warrants it.
8. Review the diff for architecture drift, redundant defensive glue, and accidental unrelated edits.
9. Commit only when the user asks to commit.

## Verification Defaults

For Windows local verification, use the canonical watchdog-wrapped MSVC + Ninja commands from
`AGENTS.md`:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

For GPU work, use `debug-msvc-vcpkg-ninja-gpu` with the canonical `debug-gpu` test preset. NMake is
deprecated and may only be used as a last-resort compatibility fallback after both Ninja paths have
actually failed or stalled.

For Linux portability or compiler-sensitivity work from Windows, prefer:

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

Always run `git diff --check` before claiming completion when files changed. If a command cannot run, state exactly why and what risk remains.

## Final Response

Summarize:

- What was implemented
- Important files changed
- Verification run and result
- Any plan deviations, residual risks, or uncommitted work

Do not claim a build/test passed unless it actually ran.

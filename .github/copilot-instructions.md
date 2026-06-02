# Duct Engine — Workspace AI Instructions

**Scope:** This file is the **repository-wide** entry policy for any AI coding assistant working in this repo—including **GitHub Copilot**, **Cursor**, **Claude Code**, and others—not Copilot-only.

**Why this path:** The file stays at `.github/copilot-instructions.md` so **GitHub Copilot** can auto-load it. Other tools should still treat it as the same mandatory short ruleset (see also root `AGENTS.md` and `CLAUDE.md`).

## Mandatory Read Order

Before implementing any code change, always follow this order:

1. Relevant module docs under `docs/architecture/`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md` (if non-empty)
4. `README.md` and current task context

## Non-Negotiable Rules

### Core Philosophy: Industrial-Grade Engine

**Duct Engine is built to industrial, production-quality standards — not prototype or demo quality.**
Every subsystem, interface, and data model must be engineered to last: correct by construction,
explicit in ownership, versioned where persistent, and replaceable without full rewrites.
"Engineering" (工程化) describes the process discipline; "industrialization" (工业化) is the
quality bar — the output must meet the standard a shipping game engine demands, not just
"good enough to unblock the next task". When in doubt, build the real thing.

1. Keep changes minimal and task-focused; do not refactor unrelated code.
2. Respect layer dependencies; never introduce reverse dependencies.
3. Use unified error handling (`Result<T>` / explicit errors), do not hide failures with silent fallback.
4. Do not use shortcut architecture to hit a local milestone. If a standard engine concept
   is required (for example stable GUID/UID identity, asset database ownership, scene
   entity identity, explicit lifetime ownership, or a real subsystem boundary), implement the
   proper foundation, plan the missing prerequisite first, or stop and report the gap. Do not
   substitute path hashes, runtime handles, magic constants, silent fallbacks, or temporary
   local conventions as if they were final design.
5. Keep naming/style aligned with project conventions and `.clang-format`.
6. Update docs when public APIs, dependencies, or workflows change.
7. Verify with build/test commands before claiming completion whenever feasible.
8. Do not add thin wrappers around standard library or existing project APIs unless the wrapper
   enforces a real domain invariant, error policy, lifetime boundary, or removes meaningful
   duplication. Prefer direct calls when they are already clear and locally scoped.

## Architecture Doc Changes

Architecture front-matter is the source of truth for module status, layer, dependencies, CMake
target ownership, and standards declarations. When changing `docs/architecture/**/*.md`, module
front-matter, dependency/status markers, standards declarations, or architecture-visible CMake
targets:

- update the relevant front-matter instead of only changing prose
- do not hand-edit generated outputs as source; regenerate them
- run `archmap check`, `archmap generate`, `archmap check --generated`,
  `pytest tools/archmap/tests`, and `git diff --check`
- if `archmap` is not installed as a console script, use `python -m archmap.cli ...`

For `status: planned` / future-line docs, treat the document as design intent, not an executable
implementation spec. Before coding from it, revalidate current code, generated ArchMap outputs,
foundation contracts, and update the doc/plan if they disagree.

## Build/Test Baseline

Use repository presets by default:

- `cmake --preset debug-vcpkg`
- `cmake --build --preset debug-vcpkg`
- `ctest --preset debug --output-on-failure`

For agent-driven local verification on Windows, prefer the NMake preset because the local Ninja
command-execution path can stall before spawning child commands in this Codex/PowerShell
environment:

- `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake`
- `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake`
- `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure`

For Linux portability checks from a Windows machine with WSL, use:

- `.\tools\run_wsl_linux_verification.ps1 -Compiler both`

Wrap long-running local build/test commands with `tools/run_with_watchdog.ps1` so a silent
process emits heartbeat output and is stopped after the configured no-output timeout.

If a command cannot be run, state exactly why.

## Commit Message Convention

Use Conventional Commits: `type(scope): subject` (subject in English).

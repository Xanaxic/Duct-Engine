# AGENTS.md — Duct Engine Workspace AI Entry

> **This is the single source of truth for AI assistant behavior in this repo.**
> It is IDE-neutral (the `agents.md` convention). `CLAUDE.md`, `.cursor/rules/*`, and any other
> per-tool file are thin forwarders that point here — do not duplicate rules into them.
>
> For the **current codebase reality** (what actually exists vs doc-only), read
> `docs/architecture/CODEBASE_REALITY.md`. Do not trust phase/feature claims in prose as
> implemented contract.
> `CLAUDE.md` forwards here; no return read is needed.

## Project Overview

Duct Engine — C++20 3D game engine (PC: Windows/Linux). Vulkan 1.3 rendering, SDL3 platform layer,
ECS (EnTT-based), scene/resource/serialization foundations, editor UI v0, and networking N0+N1
foundation are implemented. Gameplay-facing systems such as physics, scripting, audio, runtime UI,
and save remain design-stage — see `docs/architecture/CODEBASE_REALITY.md` for the authoritative
real-vs-planned split.

## Task Authority and Scope

These rules apply to every model, whether working independently or taking a handoff. Within
repository guidance, explicit user decisions take precedence, followed by this file, applicable
`docs/engineering/project-coding-overrides.md` entries, and the Base coding guidelines. Architecture
documents define domain contracts; plans and skills supply task-specific instructions within them.
A request to execute is not permission to waive a contract or user acceptance gate.

- For a direct task, own the outcome through verification. A bounded fix with a known contract
  does not require a separate plan or another model's approval.
- For an approved plan, preserve its scope, decisions, acceptance gates, and stop conditions.
  Choose routine implementation details autonomously. Revalidate source paths and assumptions;
  correct a factual reference when the contract is unchanged and report the correction.
- Resolve uncertain facts through inspection. Ask only when missing information changes a product,
  architecture, persistence, platform, or public contract, or requires a user-reserved decision.
  Pause the dependent work and continue useful work within the agreed boundary.
- If a reviewer is assigned, provide the diff, verification evidence, and unresolved issues for
  independent acceptance. Otherwise the current agent owns verification; do not assume a later
  model will catch mistakes or claim self-review is independent review.
- Respect the user's model and budget choices. These rules do not require delegation. A model's
  capability does not expand its authority, and a smaller model does not get weaker quality gates.

## Required Context

Before changing code, read this entry, the relevant parts of `docs/architecture/CODEBASE_REALITY.md`,
the module architecture docs, `docs/engineering/agent-coding-guidelines.md`, and applicable entries
in `docs/engineering/project-coding-overrides.md`. Read the current task or plan and inspect the
affected source, tests, and build wiring. Reuse context already read in this task unless it changed.
For documentation changes, read `docs/README.md` and the sources needed to verify the edited claims;
unrelated implementation documents are not prerequisites.

For architecture, lifecycle, persistence, and workflow changes, state the real end-to-end entry
path, owner, relevant states and invariants before implementation. Follow Non-Negotiable Rule 5
for closure. For a small change inside an established contract, explain the affected behavior and
verification briefly; do not invent a state machine or a full architecture report.

## Command Execution Rules

This repo is developed on Windows (PowerShell) and Linux (Bash). Before running any command,
match the command syntax to the actual active shell shown by the tool/environment.

- In PowerShell, use PowerShell cmdlets and syntax: `Get-ChildItem`, `Select-Object`,
  `Where-Object`, `.\tools\script.ps1`, `$env:NAME`.
- In Bash, use POSIX/GNU commands and syntax: `find`, `ls`, `grep`, `sed`, `./tools/script.sh`,
  `NAME=value`.
- Never paste PowerShell pipelines into Bash, or Bash pipelines into PowerShell.
- If a command fails with `command not found`, stop and translate the command to the active shell
  instead of retrying the same syntax.
- Prefer cross-shell tools already used in this repo: `rg`, `cmake`, `ctest`, and `tools/` scripts.
- Prefer CodeGraph for indexed code exploration and call-chain analysis. Use scoped `rg`/file
  reads for docs/configs, unavailable indexes, or details the graph does not cover.

## Tool Calling Rules

- Follow the actual tool schema, including types and paired-parameter requirements. Omit unused
  optional arguments; pass paths and IDs as raw values. Fix the reported cause before retrying a
  validation error. Examples in project documents do not override a tool's current schema.
- Prefer the available tool whose purpose matches the task. Use shell commands when no suitable
  dedicated tool exists or repository scripts are the relevant interface.

## Build & Test Commands

The scope contract in `docs/engineering/code-maintenance.md` §2 is required before running
verification: name the affected targets, tests, reusable evidence, and escalation conditions.
A commit does not trigger a full build or full CTest run. Reference commands below are not a
per-task checklist.

Select verification by changed behavior and affected contracts. Code changes need the affected
build targets and relevant tests; expand to broader suites when shared foundations, integration
paths, a failure, or an explicit gate require it. Documentation-only changes need content/link
checks and `git diff --check`, not an engine build. Required GPU, platform, archmap, and manual UI
gates remain binding when applicable. Once relevant checks pass, repeat only for new changes or
unresolved risk. These commands are a reference, not a checklist to run for every task.

Windows has one daily path. Editors, agents, and shells must use it. Do not configure a second
Debug tree because an IDE default, a missing preset name, or a one-off command looks convenient.

1. **Daily Windows:** `debug-msvc-vcpkg-ninja` → `build/debug-msvc-ninja`. CTest:
   `debug-msvc-ninja-no-benchmark`. Product exe:
   `build/debug-msvc-ninja/editor-app/duct_editor.exe`.
2. **GPU gate only:** `debug-msvc-vcpkg-ninja-gpu` → `build/debug-msvc-ninja-gpu`. Do not use as
   the daily editor/test tree. Delete it when the gate is done unless the next task still needs it.
3. **Compiler fallback only:** `debug-clangcl-vcpkg` if MSVC+Ninja fails or a tool-call stalls with
   no output. Do not keep it as a second daily tree.
4. **Linux/WSL:** `linux-gcc-vcpkg-env` / `linux-clang-vcpkg-env` for portability gates only. Delete
   those trees after the gate unless actively iterating.
5. **Shared vcpkg install:** `build/debug/vcpkg_installed`. That directory is the package root, not
   a build tree. Do not recreate `build/debug` as a compile tree, and do not install a second copy
   at repo-root `vcpkg_installed/`.
6. **Do not use** `debug`, `debug-vcpkg`, NMake, or an ad-hoc `-B build/<new-name>` tree for local
   Windows work. If a command needs a throwaway tree, delete it before the task closes.

There is no `debug-vcpkg` preset. IDE defaults that name it will silently fall through to
`build/debug` and duplicate the canonical tree.
```powershell
# 1) Default — MSVC + Ninja (parallel, fastest)
.\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja

# 2) Fallback — clang-cl + Ninja (parallel), if MSVC+Ninja doesn't work
.\tools\with_msvc_env.ps1 cmake --preset debug-clangcl-vcpkg
.\tools\with_msvc_env.ps1 cmake --build --preset debug-clangcl-vcpkg

# Run all tests for the default MSVC+Ninja tree (benchmark excluded; use debug-benchmark /
# release-benchmark to opt in)
.\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure

# Run a single CTest test by target/name filter
ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R duct_test_vec3

# Run tests filtered by label
ctest --preset debug-msvc-ninja-no-benchmark -L unit --output-on-failure

# Linux portability check from Windows via WSL
.\tools\run_wsl_linux_verification.ps1 -Compiler both

# Strict GPU rendering gate (MSVC + Ninja, real assets, zero skips)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja-gpu-assets
.\tools\run_with_watchdog.ps1 -IdleTimeoutSeconds 600 -TimeoutSeconds 1800 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu --target duct_fetch_gltf_samples
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja-gpu
python tools\ci\run_gpu_rendering_gate.py --preset debug-gpu --manifest tools\ci\rendering_gpu_gate_manifest.json --strict-no-skips

# Benchmark (opt-in, excluded from default test flow)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-benchmark --output-on-failure
# Performance gate (local baseline machine, Release MSVC+Ninja)
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset release-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset release-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset release-benchmark --output-on-failure

# Build/test diagnostics and tool tests
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -PlanOnly
python tools\build_test\audit_build_graph.py --root .
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
python tools\check_naming_budget.py --root . --advisory
python -m pytest tools\tests tools\build_test\tests -q
```

Wrap long-running local build/test commands with `tools/run_with_watchdog.ps1` so a silent process
emits heartbeat output and is stopped after the configured no-output timeout. If a command cannot be
run, state exactly why.

## Build Variants & Defines

| CMake Preset | Config | Macro | Optimization |
|-------------|--------|-------|-------------|
| `debug-msvc-vcpkg-ninja` | Debug | `DUCT_DEBUG` | -O0, asserts enabled |
| `development` | RelWithDebInfo | `DUCT_DEVELOPMENT` | -O2, asserts enabled |
| `release` / `release-msvc-vcpkg-ninja` | Release | `DUCT_RELEASE` | -O3, asserts compiled out |

Platform macros: `DUCT_PLATFORM_WINDOWS` / `DUCT_PLATFORM_LINUX` (set automatically).

## Core Philosophy: Industrial-Grade Engine

Duct Engine is built to industrial, production-quality standards — not prototype or demo quality.
Every subsystem, interface, and data model must be engineered to last: correct by construction,
explicit in ownership, versioned where persistent, and replaceable without full rewrites. When in
doubt, build the real thing.

## Non-Negotiable Rules

1. Keep changes minimal and task-focused; do not refactor unrelated code.
2. Respect layer dependencies; never introduce reverse dependencies.
3. Use unified error handling (`Result<T>` / explicit errors); do not hide failures with silent fallback.
4. Do not use shortcut architecture to hit a local milestone. If a standard engine concept is
   required (stable GUID/UID identity, asset database ownership, scene entity identity, explicit
   lifetime ownership, a real subsystem boundary), implement the proper foundation, plan the missing
   prerequisite first, or stop and report the gap. Do not substitute path hashes, runtime handles,
   magic constants, silent fallbacks, or temporary local conventions as if they were final design.
5. Architecture closure is mandatory. For any feature, editor workflow, runtime system,
   persistence path, or platform capability, verify the real entry path, owner boundaries, state
   transitions, and observable failure behavior before treating local implementation work as
   complete. Do not accept "the module exists", "the target builds", "the doc says it is wired", or
   "a helper API exists" as proof of a closed architecture. If the real path bypasses the intended
   owner, keeps invalid optional state alive, requires users to manually assemble the product
   surface, or hides errors behind fallback behavior, stop and fix the architecture boundary first.
   Before marking architecture work complete, check: contract, entry path, ownership, invalid
   states, failure behavior, and evidence from a test, executable scenario, or manual gate.
6. Root-cause correction must replace the wrong model at its owning boundary with the correct
   model. Do not preserve a rejected design as patches, compatibility-shaped glue, special cases,
   renamed leftovers, or explanatory residue. Remove its current footprint from implementation,
   tests, CMake, names, comments, docs, fixtures, and product-facing descriptions; Git history is
   the record of what was removed. Names, comments, docs, commit/PR titles, and change descriptions
   must state the current contract and intent directly, not advertise the absence of a rejected
   alternative (for example, "without X", "non-legacy X", or a long explanation of why X is not
   used). Preserve historical context only when it is required for compatibility, data migration,
   incident diagnosis, or an irreversible architecture decision, and place it in the dedicated
   migration record, incident record, or ADR. This rule applies to the entire repository, including
   `editor-ui-preview`: correct the actual visual/interaction model and remove rejected UI residue
   instead of turning the rejected attempt into new labels, comments, docs, or exception paths.
   Root-cause scope ends when the correct owning path and its dependent contract are restored; it
   does not authorize unrelated cleanup or feature expansion.
7. Stop and ask when a decision cannot be made safely from repo evidence. Autonomy is expected for
   routine implementation details, local refactors, and verifiable fixes; it is not permission to
   invent product behavior, architecture boundaries, persistence semantics, platform contracts, or
   user workflow. When two plausible directions would create different long-term contracts, pause
   and ask a concise question instead of quietly choosing one to keep moving.
8. Keep naming/style aligned with project conventions and `.clang-format`.
9. Update docs when public APIs, dependencies, or workflows change.
10. Verify with build/test commands before claiming completion whenever feasible.
11. Do not add thin wrappers around standard library or existing project APIs unless the wrapper
   enforces a real domain invariant, error policy, lifetime boundary, or removes meaningful
   duplication.

## Convergence Period (CV batches)

The repository is in the convergence period defined by `docs/engineering/project-coding-overrides.md`.
New facilities must have a current consumer on the default product path; modules, tests, or docs
alone do not prove closure. Do not duplicate those freeze and admission rules here.

## Mechanical Batch Delegation

Rename batches and other pattern-driven migrations follow `docs/engineering/naming-contract.md` §6:
a decider produces the mapping table, the executor applies it without making decisions, and
acceptance is `tools/check_rename_only_diff.py` plus the build, test, and check commands listed
there. An executor that hits a stop condition reports and waits; it does not improvise.

Editor UI expression-layer work is gated by `docs/engineering/ui-language-contract.md`.
It does not replace DGUI/ImGui and does not unfreeze Dock. Do not start UL-1+
implementation until the contract status is `approved`. Production artifacts must follow the
durable product vocabulary rules below.

## labs/ Sandbox Rules

`labs/` is a top-level directory for **isolated experimental executables** (each one an `add_executable` with its own `main()`/window/frame loop), used to get a subsystem right and tested before it enters the product surface. Conceptually it is a sibling of `editor-app`/`runtime-app` (both are apps), but its purpose is experimentation, not shipping. See `labs/README.md` for the full description.

When writing any code under `labs/`, or deciding between "lab vs product", follow these rules:

1. **labs may only depend downward on `engine/`.** No includes of `editor-app/` or `runtime-app/`. A lab validates engine libraries, not product glue.
2. **No production code may depend on labs.** `engine/`, `editor-app/`, `runtime-app/`, `tests/` are all forbidden from including `labs/**`. This guarantees every lab is a deletable leaf.
3. **Components destined for production must first "graduate" into `engine/`** — moved into the appropriate engine library (e.g., `engine/ui/editor_widgets`) with unit tests, then consumed by the product surface. The implementation inside a lab is not a deliverable; product code does not consume it directly.
4. **The sandbox relaxes "completeness", not "hygiene."** Labs may use hardcoded constants, provisional layouts, and demo code; but they still follow `duct::` naming, `Result<T>` error handling, no reverse dependencies, and `.clang-format`.

Rules 1–2 are enforced by `tools/check_include_boundaries.py` (scans the entire repo, independent of the `DUCT_BUILD_LABS` flag); violations turn CI red.

Labs are not built by default; explicitly enable them with `cmake ... -DDUCT_BUILD_LABS=ON`.

## Code Conventions (Non-Negotiable)

- **Namespace**: `duct::<module>` (e.g., `duct::math`, `duct::log`, `duct::memory`)
- **Naming**: types/functions `PascalCase` except math primitives such as `float3`/`float4x4`;
  private/protected class state `camelCase_`; public pure-data fields `camelCase`; constants
  `kPascalCase`; macros `ALL_CAPS`; files `snake_case.h/.cpp`
- **Naming review**: Names must be accurate and readable at their actual call sites. Word counts,
  namespace repetition, and suffix scans are review hints, not automatic rename criteria.
  Do not abbreviate or delete meaningful words to satisfy a scanner. Decisions must include
  the actual responsibility, before/after usage, and reason; preserve an existing name when
  no better name is established. See `docs/engineering/naming-contract.md`.
- **Error propagation**: Prefer `DUCT_TRY` / `DUCT_TRY_ASSIGN` for direct propagation; a manual
  `IsErr()` + `TakeError()` block is allowed when it adds context, converts or aggregates errors,
  performs required cleanup, or updates state. Preserve these effects; use propagation macros
  for otherwise direct early returns.
- **Formatting**: `.clang-format` (BasedOnStyle: LLVM, 4-space indent, 100-col limit, PointerAlignment: Left)
- **Error handling**: All fallible operations return `duct::Result<T>` / `Result<void>`. Never use
  bool/nullptr to signal errors. No silent fallbacks.
- **Layer discipline**: Upper layers depend on lower layers ONLY. Never introduce reverse
  dependencies. Same-layer modules communicate through interfaces.
- **Components are pure data**: No logic in ECS components.
- **Public headers must be self-contained**: No implicit includes.

### Durable Product Vocabulary (Non-Negotiable)

- Production artifacts must describe the current domain contract, owner, action, or state. This
  applies to identifiers, namespaces, type and file names, comments, test suites and cases,
  fixtures, runtime diagnostics, logs, configuration keys, and user-visible text.
- Do not encode development chronology or task bookkeeping into production artifacts. Prohibited
  generation labels include `V1` / `V2` / `V3`, `New` / `Old`, `Legacy`, `Compat`, `Temporary`,
  phase or stage names, batch or ticket identifiers, and replacement or remediation labels.
- Name a concept by what it is, not by the rejected alternative it excludes. Do not introduce
  negative migration names such as `WithoutX`, `NonLegacyX`, `NoOldX`, or comments and diagnostics
  that explain obsolete implementations. Git history, plans, ADRs, migration records, and incident
  records carry that historical context.
- Version words and numbers are allowed only when version identity is part of a real external
  contract, such as a persisted schema, network protocol, file format, ABI, or standards-defined
  algorithm. The name must identify that contract rather than an implementation generation.
- Tests must name durable behavior or an invariant from the same domain viewpoint as the code under
  test. Comments and diagnostics must state the active owner and contract directly.
- Durable does not mean exhaustive. A name states what a thing is within its namespace; the
  conditions, ownership rules, and contract detail belong in a one-line comment, an enum
  parameter, or the architecture doc — not in the identifier (naming contract N1–N4).
- Before handoff, search all touched production and test files for process vocabulary and either
  replace it with domain vocabulary or document the external-contract exception. Compatibility
  aliases are not allowed unless an approved compatibility or data-migration contract requires
  them.

## Architecture Doc Changes (archmap)

Architecture front-matter is the source of truth for module status, layer, dependencies, CMake
target ownership, and standards declarations. When changing `docs/architecture/**/*.md` front-matter,
dependency/status markers, standards declarations, or architecture-visible CMake targets:

- update the relevant front-matter instead of only changing prose
- do not hand-edit generated outputs (`MAP.md`, `architecture.json`, `module-registry.md`) as source; regenerate them
- run `archmap check`, `archmap generate`, `archmap check --generated`, `pytest tools/archmap/tests`, `git diff --check`
- if `archmap` is not installed as a console script, use `python -m archmap.cli ...`

For `status: planned` / future-line docs, treat the document as design intent, not an executable
implementation spec. Before coding from it, revalidate current code, generated ArchMap outputs, and
foundation contracts, and update the doc/plan if they disagree.

## Commit Convention

Conventional Commits: `type(scope): subject` (subject in English). Types: `feat`, `fix`, `refactor`,
`docs`, `test`, `build`, `ci`, `chore`.

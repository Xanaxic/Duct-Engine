# Duct Engine — Copilot Instructions

## Mandatory Read Order

Before implementing any code change, always follow this order:

1. Relevant module docs under `docs/architecture/`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md` (if non-empty)
4. `README.md` and current task context

## Non-Negotiable Rules

1. Keep changes minimal and task-focused; do not refactor unrelated code.
2. Respect layer dependencies; never introduce reverse dependencies.
3. Use unified error handling (`Result<T>` / explicit errors), do not hide failures with silent fallback.
4. Keep naming/style aligned with project conventions and `.clang-format`.
5. Update docs when public APIs, dependencies, or workflows change.
6. Verify with build/test commands before claiming completion whenever feasible.

## Build/Test Baseline

Use repository presets by default:

- `cmake --preset debug-vcpkg`
- `cmake --build --preset debug-vcpkg`
- `ctest --preset debug --output-on-failure`

If a command cannot be run, state exactly why.

## Commit Message Convention

Use Conventional Commits: `type(scope): subject` (subject in English).

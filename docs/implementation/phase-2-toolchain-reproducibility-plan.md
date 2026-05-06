# Phase 2 Stability — Toolchain/Dependency Reproducibility Plan

> Created: 2026-05-06
> Scope: Windows-first local development reproducibility for two machines.
> Baseline: `main` after Batch 10BC importer/resource work and build/runtime dependency fixes.
> Goal: make configure/build/test/importer smoke reproducible across machines without relying on
> one-off local DLL copies or hidden environment state.

## 0. Goal

Today's task is not a new engine feature. The goal is to close the environment gap that showed up
while running the asset importer:

```text
duct_asset_importer.exe -> missing assimp-vc145-mtd.dll
extern/vcpkg -> directory exists but may be empty or incomplete on another machine
two PCs -> same repo, slightly different local dependency/toolchain state
```

After this plan is complete, a developer should be able to move between the two machines and run one
documented setup/build path that restores dependencies, configures CMake, builds the importer/tests,
copies runtime DLLs, and proves the CLI starts without missing-DLL popups.

## 1. Non-Goals

- Do not start the next asset/rendering feature batch.
- Do not commit third-party package build outputs or copied DLLs.
- Do not vendor large dependency source trees unless we explicitly choose a submodule strategy.
- Do not hide missing dependency state with broad fallback logic that silently picks arbitrary system
  installs.
- Do not change runtime engine APIs unless a build-system correctness issue proves it is necessary.
- Do not make the main source tree depend on one developer's absolute paths, Visual Studio install
  directory, or PATH order.
- Do not require manually copying DLLs into `System32`, the repo root, or source-controlled folders.
- Do not treat "it works on one machine" as sufficient validation. This plan is complete only when
  the workflow is reproducible on both local machines or the remaining machine-specific blocker is
  written down with exact evidence.

## 2. Current Repo Facts

| Area | Current reality |
|------|-----------------|
| Dependency manifest | `vcpkg.json` lists `sdl3`, `vulkan-*`, `fmt`, `doctest`, `tracy`, `zstd`, `entt`, `assimp`, and `stb`. |
| vcpkg configuration | `vcpkg-configuration.json` currently has no pinned registry/baseline. |
| Local vcpkg folder | `extern/vcpkg/` exists but can be empty, so scripts must not assume it has `vcpkg.exe` or `scripts/buildsystems/vcpkg.cmake`. |
| Toolchain wrapper | `cmake/duct_vcpkg_toolchain.cmake` prefers `extern/vcpkg/scripts/buildsystems/vcpkg.cmake` only when `extern/vcpkg/vcpkg.exe` also exists, then falls back to `VCPKG_INSTALLED_DIR/VCPKG_TARGET_TRIPLET` as a CMake package prefix. |
| Presets | `debug-vcpkg` / `debug-vcpkg-nmake` use the local debug installed tree under `build/debug/vcpkg_installed`. |
| Runtime DLL copying | `tools/asset_importer/CMakeLists.txt` copies target runtime DLLs and scans the vcpkg bin directory for resolved runtime dependencies. |
| MSVC env wrapper | `tools/with_msvc_env.ps1` initializes MSVC and injects local vcpkg tool paths only when the local vcpkg checkout is complete enough to provide `vcpkg.exe`. |
| Actual failure seen | Direct importer launch failed due to missing `assimp-vc145-mtd.dll`. |

## 2.1 Desired End State

The first-time setup flow on a fresh machine should look like this:

```powershell
git pull
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

The daily flow after `extern/vcpkg` is already a valid checkout should look like this:

```powershell
git pull
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

There should be no manual steps between these commands. On a fresh machine, `-AllowClone` is the
explicit approval to fetch vcpkg into `extern/vcpkg`. Without `-AllowClone`, an empty
`extern/vcpkg` must fail with a message that points to the first-time setup command. If any command
fails, its message should tell the developer which dependency, path, or tool is missing and what
command to run next.

## 2.2 Directory Contract

Keep generated state under the repo-local build/extern locations so both machines can be cleaned and
rebuilt predictably.

| Path | Tracked? | Purpose | Notes |
|------|----------|---------|-------|
| `extern/vcpkg/` | directory placeholder only, or script-managed checkout | vcpkg source/binary location | Must be valid or empty; ambiguous partial contents should stop bootstrap. |
| `build/debug/vcpkg_installed/` | no | manifest install root for local debug presets | Default install root for both machines. |
| `build/debug-nmake/` | no | NMake build tree | Recommended Windows local build tree. |
| `build/debug/` | no | existing debug build/dependency tree | May remain for current presets; plan should avoid accidental split-brain. |
| `tools/*.ps1` | yes | project-owned setup/diagnostic wrappers | Must avoid hard-coded machine paths. |
| `cmake/*.cmake` | yes | project-owned toolchain/runtime helper logic | Must print explicit status when falling back. |

If implementation discovers that `debug-vcpkg-nmake` writes build files to a different binary dir
than expected, update this table and the docs together.

## 3. Mandatory Pre-Read

Before editing implementation files for this plan, read:

1. `.github/copilot-instructions.md`
2. `docs/engineering/agent-coding-guidelines.md`
3. `docs/engineering/project-coding-overrides.md`
4. `docs/architecture/05-infrastructure/15-build-system.md`
5. `docs/architecture/05-infrastructure/29-tools-cli.md`
6. `CMakeLists.txt`, `CMakePresets.json`
7. `tools/with_msvc_env.ps1`
8. `tools/asset_importer/CMakeLists.txt`
9. `cmake/duct_vcpkg_toolchain.cmake`
10. `cmake/copy_vcpkg_runtime_dlls.cmake`

## 4. Design Decisions

### 4.1 One Explicit Dependency Restore Path

There must be one project-owned command that prepares dependencies for a local Windows machine.
Preferred shape:

```powershell
.\tools\bootstrap_vcpkg.ps1
```

Responsibilities:

- Detect whether `extern/vcpkg/vcpkg.exe` exists.
- If `extern/vcpkg` is empty, clearly bootstrap or clone vcpkg according to the chosen strategy.
- Install manifest dependencies into the project-local installed tree:

```text
build/debug/vcpkg_installed/<triplet>/
```

- Use the same triplet as the presets, normally `x64-windows`.
- Print exact versions/paths used by the two machines.
- Fail loudly if it cannot restore dependencies.

The script may be split into smaller helpers, but the user-facing entrypoint should stay singular.

Detailed interface:

```powershell
.\tools\bootstrap_vcpkg.ps1 `
    [-Triplet x64-windows] `
    [-InstallRoot build\debug\vcpkg_installed] `
    [-VcpkgRoot extern\vcpkg] `
    [-PinnedCommit <sha>] `
    [-AllowClone] `
    [-ForceBootstrap]
```

Required defaults:

- `Triplet`: `x64-windows`
- `InstallRoot`: `build/debug/vcpkg_installed`
- `VcpkgRoot`: `extern/vcpkg`
- manifest file: repo-root `vcpkg.json`
- configuration file: repo-root `vcpkg-configuration.json`

Required output:

```text
[vcpkg-bootstrap] repo root: ...
[vcpkg-bootstrap] vcpkg root: ...
[vcpkg-bootstrap] vcpkg exe: ...
[vcpkg-bootstrap] triplet: x64-windows
[vcpkg-bootstrap] install root: ...
[vcpkg-bootstrap] manifest: ...
[vcpkg-bootstrap] vcpkg version: ...
[vcpkg-bootstrap] install complete
```

The script should return non-zero on any failed precondition. It should not fall through to CMake
configure if restore failed.

### 4.2 vcpkg Source and Pinning Strategy

Use **Option B** for this task: `extern/vcpkg` is script-managed and pinned by a tracked commit file.
Do not leave the pinning mechanism to implementation judgment.

| Option | Meaning | Pros | Risks |
|--------|---------|------|-------|
| A. `extern/vcpkg` as submodule | Pin vcpkg source by git submodule. | Most reproducible across two PCs. | Requires submodule setup discipline. |
| B. `extern/vcpkg` bootstrapped by script | Script clones/checks out a pinned vcpkg commit. | No submodule workflow required. | Needs network on first setup unless cached. |
| C. System vcpkg only | Use a preinstalled `VCPKG_ROOT`. | Less repo state. | Highest drift risk between machines. |

Chosen strategy: **B now, A later only if drift continues**. The repo already has `extern/vcpkg/`
as the expected location, but keeping it script-managed avoids committing a large third-party tree.
The script must pin vcpkg source with a tracked file, for example:

```text
cmake/vcpkg-version.txt
```

The file should contain one exact vcpkg git commit SHA and no generated state. The bootstrap script
must read this file by default. A `-PinnedCommit` override may exist for emergency local diagnosis,
but it must print that the run is using an override and must not update the tracked pin implicitly.

Implementation detail for Option B:

- Add `cmake/vcpkg-version.txt` with the pinned vcpkg commit.
- Read the pinned commit from `cmake/vcpkg-version.txt` in `tools/bootstrap_vcpkg.ps1`.
- If `extern/vcpkg/.git` exists, verify it is at the pinned commit or print both current and expected
  commits with a clear remediation command.
- If `extern/vcpkg` is empty and `-AllowClone` is not provided, fail with a message that asks the
  developer to rerun with `-AllowClone`.
- If `extern/vcpkg` contains files but is not a valid vcpkg checkout, stop. Do not delete or overwrite
  it automatically.
- If network is unavailable, the failure should say whether the machine can still proceed using an
  existing valid `vcpkg.exe` or existing `build/debug/vcpkg_installed` prefix.

Recommended command shape for first setup:

```powershell
.\tools\bootstrap_vcpkg.ps1 -AllowClone
```

Recommended command shape for normal daily use:

```powershell
.\tools\bootstrap_vcpkg.ps1
```

### 4.3 No Silent Dependency Fallback

The toolchain wrapper may support fallback package-prefix mode, but it must not make a broken machine
look healthy by accidentally using stale packages. If local vcpkg is missing and fallback is used,
configure output should state:

- which vcpkg source is missing,
- which installed prefix is being used,
- which triplet is expected,
- how to run the bootstrap command.

### 4.4 Runtime DLLs Are Build Artifacts

Runtime DLLs should be copied next to executables as post-build artifacts. They must not be committed.

Importer acceptance specifically requires:

- `duct_asset_importer.exe` starts from a plain shell.
- `assimp-vc145-mtd.dll` is present beside the executable, or the executable's DLL search path can
  find it through a documented build-local location.
- The same rule applies to any transitive non-system DLLs resolved from vcpkg.

Runtime-copy behavior should be testable without reading CMake internals. After build:

```powershell
Get-ChildItem .\build\debug-nmake\tools\asset_importer -Filter *.dll
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

Expected outcome:

- `duct_asset_importer.exe --help` exits `0`.
- no Windows modal "system error" dialog appears.
- `assimp-vc145-mtd.dll` or the correct local triplet/config variant is present next to the exe.
- if DLLs are absent, the build log should show whether `copy_vcpkg_runtime_dlls.cmake` ran and what
  search directory it used.

### 4.5 Two-Machine Contract

Both machines should use the same contract:

1. Pull repo.
2. Run dependency bootstrap.
3. Configure with the same preset.
4. Build with the same preset.
5. Run the same CTest preset.
6. Run direct CLI smoke.

Any machine-specific path must be either auto-detected or provided through documented environment
variables. No absolute local path should be committed to CMake files or docs as a required default.

Machine-local differences that are allowed:

- Visual Studio install directory.
- Windows SDK minor version.
- user profile path.
- drive letter for the repo checkout.
- whether `extern/vcpkg` was freshly cloned or already present.

Machine-local differences that are not allowed to affect build results:

- PATH order for CMake package discovery.
- previously copied DLLs in random directories.
- stale vcpkg installed trees from old triplets.
- a system-wide `VCPKG_ROOT` shadowing the repo-local setup without an explicit log line.

### 4.6 Preset Policy

Use this order for Windows local work:

1. `debug-vcpkg-nmake`: primary local preset for Codex/PowerShell stability.
2. `debug-vcpkg`: legacy compatibility alias for local vcpkg debug builds until preset naming is
   cleaned up. It currently also uses NMake and should not be treated as a separate dependency
   contract.
3. `debug-clangcl-vcpkg`: optional compiler-variant check, not the primary acceptance gate today.

Required cleanup decision for this plan:

- Keep `debug-vcpkg-nmake` as the documented primary Windows local preset.
- Either make `debug-vcpkg` inherit/alias the same NMake contract intentionally, or restore it to a
  distinct Ninja preset with clear docs. Do not leave two NMake presets with different binary dirs
  and unclear ownership.
- If preserving `debug-vcpkg` as a legacy alias, document that `debug-vcpkg-nmake` is the canonical
  preset and `debug-vcpkg` is kept only for existing user muscle memory.

Do not remove existing presets unless they are demonstrably broken and no longer documented, but do
remove ambiguity in their descriptions and binary directory ownership.

### 4.7 CI Boundary

This plan is about local two-machine reproducibility. If CI is touched, keep it limited to reflecting
the same dependency contract. Do not expand CI scope to GPU/window tests or new feature tests in this
task.

## 5. Work Plan

### Step 1 — Capture Environment Baseline

Add or use a diagnostic command that prints:

- current git commit,
- OS and architecture,
- Visual Studio/MSVC location and version,
- CMake version,
- Ninja/NMake availability,
- `VCPKG_ROOT`,
- whether `extern/vcpkg/vcpkg.exe` exists,
- `VCPKG_INSTALLED_DIR`,
- `VCPKG_TARGET_TRIPLET`,
- relevant preset names.

This can be a new script such as:

```powershell
.\tools\print_env_report.ps1
```

Do not make it modify the machine; it should be read-only.

Suggested script behavior:

```powershell
param(
    [string]$Triplet = "x64-windows",
    [string]$InstallRoot = "build\debug\vcpkg_installed"
)
```

Information to collect:

- `git rev-parse --short HEAD`
- `git status --short`
- `$PSVersionTable.PSVersion`
- `[System.Environment]::OSVersion.VersionString`
- `cmake --version`
- `ninja --version` if available
- `where nmake` after MSVC env is initialized, if practical
- `where cl` after MSVC env is initialized, if practical
- `cl` version line, if practical
- `extern/vcpkg/vcpkg.exe version`, if present
- presence of `extern/vcpkg/scripts/buildsystems/vcpkg.cmake`
- existence of `build/debug/vcpkg_installed/<triplet>`
- value of process `VCPKG_ROOT`, `VCPKG_INSTALLED_DIR`, `VCPKG_TARGET_TRIPLET`

The script should print a compact report to stdout. It may optionally write a timestamped report
under an ignored directory such as `build/env_reports/`, but it must not create tracked files.

Example failure interpretation:

| Symptom | Likely cause | Next action |
|---------|--------------|-------------|
| `extern/vcpkg` empty | fresh checkout or missing bootstrap | run `tools/bootstrap_vcpkg.ps1 -AllowClone` |
| `vcpkg.exe` exists but toolchain file missing | partial/corrupt vcpkg checkout | stop and inspect `extern/vcpkg` |
| installed prefix missing | dependencies not installed for this triplet | run bootstrap |
| `cl` missing | MSVC env not initialized | use `tools/with_msvc_env.ps1` wrapper |

### Step 2 — Implement Dependency Bootstrap

Create the project-owned restore path.

Minimum behavior:

```powershell
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
```

Expected operations:

1. Verify or prepare `extern/vcpkg`.
2. Bootstrap `vcpkg.exe` if needed.
3. Run manifest install using `vcpkg.json`.
4. Install into `build/debug/vcpkg_installed`.
5. Print the resolved installed prefix.

Stop if:

- the script would need to download without user approval in an environment where network is blocked,
- a local `extern/vcpkg` exists but is neither empty nor a valid vcpkg checkout,
- installed dependencies would land outside the repo/build tree by default.

Detailed algorithm:

1. Resolve repo root from the script location, not from current working directory.
2. Resolve `VcpkgRoot`, `InstallRoot`, and manifest paths to absolute paths.
3. Inspect `VcpkgRoot`:
   - If missing, create the directory only when `-AllowClone` is supplied.
   - If empty and `-AllowClone` is supplied, clone vcpkg to this path.
   - If empty and `-AllowClone` is not supplied, fail with a clear message.
   - If non-empty and missing `bootstrap-vcpkg.bat` or `scripts/buildsystems/vcpkg.cmake`, fail.
4. If a pinned commit is configured, verify or checkout that commit. Do not discard local changes.
5. If `vcpkg.exe` is missing, run `bootstrap-vcpkg.bat`.
6. Run vcpkg install with explicit repo manifest and absolute install root. The command must not
   depend on the current working directory:

```powershell
$repoRoot = "D:\project\Duct Engine" # resolved by script, shown here as an example
$installRoot = "$repoRoot\build\debug\vcpkg_installed"
.\extern\vcpkg\vcpkg.exe install `
    --triplet x64-windows `
    --x-manifest-root="$repoRoot" `
    --x-install-root="$installRoot"
```

7. Verify the following exist after install:
   - `build/debug/vcpkg_installed/x64-windows/share/assimp`
   - `build/debug/vcpkg_installed/x64-windows/share/stb`
   - `build/debug/vcpkg_installed/x64-windows/bin` or `debug/bin` as appropriate
8. Print success summary.

Potential extra options:

| Option | Purpose |
|--------|---------|
| `-NoInstall` | only prepare/bootstrap vcpkg source |
| `-CleanInstalled` | optional explicit cleanup of installed tree before reinstall |
| `-DryRun` | print actions without mutating |

Only add extra options if they reduce real ambiguity. The minimal script is better than a broad
wrapper that nobody trusts.

### Step 3 — Tighten Preset/Toolchain Behavior

Review and adjust:

- `CMakePresets.json`
- `CMakeLists.txt`
- `cmake/duct_vcpkg_toolchain.cmake`

Acceptance:

- `debug-vcpkg-nmake` is the recommended local Windows preset.
- `debug-vcpkg` is explicitly resolved as either a documented legacy alias for the same NMake local
  flow or a restored Ninja preset. The implementation must choose one and make the preset
  `displayName`, `generator`, `binaryDir`, and docs match.
- both presets point at the same dependency contract unless a deliberate difference is documented.
- configure messages explain whether local vcpkg toolchain or fallback package-prefix mode is used.
- no stale `CMAKE_CXX_COMPILER_WORKS` / forced compiler hacks are introduced.

Specific checks:

- `debug-vcpkg-nmake` should set the generator intentionally if it is the recommended path.
- `debug-vcpkg-nmake` and `debug-vcpkg` should agree on:
  - `CMAKE_TOOLCHAIN_FILE`
  - `VCPKG_INSTALLED_DIR`
  - `VCPKG_TARGET_TRIPLET`
  - `VCPKG_MANIFEST_INSTALL` policy
- `duct_vcpkg_toolchain.cmake` should print one of:
  - using complete local vcpkg toolchain: `<toolchain path>` + `<vcpkg.exe path>`
  - using fallback installed prefix: `<path>`
- local source checkout without `vcpkg.exe` must not be treated as a complete toolchain; this is a
  partial bootstrap state and should use fallback prefix or fail with a clear bootstrap message.
- fallback mode should fail if the expected package prefix does not exist.
- fallback mode should not add broad paths like `C:/vcpkg/installed` unless explicitly requested.
- `debug-vcpkg` must be explicitly classified as either a legacy alias for the same NMake local flow
  or a restored Ninja flow. Its `displayName`, `binaryDir`, and docs must match that classification.

Potential issue to resolve:

The current repo uses `build/debug/vcpkg_installed` as the installed root, while the recommended
binary tree is `build/debug-nmake`. That can be acceptable if documented, but it must be intentional:
one dependency install tree shared by local debug presets. If implementation chooses to move the
install root to `build/debug-nmake/vcpkg_installed`, update all presets and docs consistently.

### Step 4 — Verify Runtime DLL Closure

Review and adjust:

- `tools/asset_importer/CMakeLists.txt`
- `cmake/copy_vcpkg_runtime_dlls.cmake`

Acceptance:

- after building `duct_asset_importer`, the executable directory contains all required non-system
  vcpkg DLLs for direct launch.
- system DLLs are not copied.
- unresolved runtime dependencies are surfaced as warnings or errors with enough path context.
- the copy logic works with both single-config and multi-config generators.

Add a direct smoke command or CTest entry if practical. The smoke should execute the importer with
`--help` or a minimal known input and must fail if the process cannot start due to missing DLLs.

Detailed DLL checks:

1. Build `duct_asset_importer`.
2. Inspect the output directory:

```powershell
$out = ".\build\debug-nmake\tools\asset_importer"
Get-ChildItem $out -Filter "*.dll" | Select-Object Name,Length
```

3. Launch from a plain shell:

```powershell
& "$out\duct_asset_importer.exe" --help
echo $LASTEXITCODE
```

4. Optionally run dependency inspection:

```powershell
dumpbin /DEPENDENTS "$out\duct_asset_importer.exe"
```

Expected dependency classes:

- OK to depend on Windows system DLLs.
- OK to depend on MSVC runtime DLLs if the machine has the runtime installed; if not, decide whether
  app-local runtime copying is in scope.
- vcpkg DLLs must be copied beside the exe or otherwise handled by a documented build-local path.

CTest smoke option:

Add a small CTest that runs:

```cmake
add_test(NAME duct_test_asset_importer_launch
    COMMAND $<TARGET_FILE:duct_asset_importer> --help)
```

This test should be labeled `integration;tools` or `smoke;tools`. It should not require GPU/window.

### Step 5 — Full Local Verification

Run the primary local path:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

Then run direct importer smoke from the built output directory, for example:

```powershell
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

If the full build/test is too slow for the current session, run the targeted importer/resource tests
first and explicitly record the full command as pending.

Minimum targeted validation before full test:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_asset_importer duct_test_importer_textured_material
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure -R "duct_test_asset_importer_launch|duct_test_importer_textured_material"
```

Full validation must include non-GPU default tests. GPU/window tests remain out of scope unless a
change accidentally touches their presets.

Record validation in the final handoff:

```text
Machine:
Commit:
Bootstrap:
Configure:
Build:
CTest:
Importer --help:
Notes:
```

### Step 6 — Document the Workflow

Update user-facing docs only after the command path works.

Likely docs:

- `README.md` or a dedicated local setup doc under `docs/engineering/`
- `.github/copilot-instructions.md` only if the mandatory build/test command changes
- root `AGENTS.md` only if the canonical command list changes

The documentation must answer:

- fresh clone setup,
- what to do when `extern/vcpkg` is empty,
- where dependencies are installed,
- what files are intentionally untracked,
- how to diagnose missing DLLs.

Recommended doc shape:

```text
docs/engineering/local-windows-setup.md
```

Suggested sections:

1. Prerequisites
2. First-time setup
3. Daily build/test
4. Dependency restore details
5. Troubleshooting
6. Cleaning generated state

Only update `README.md` with a short pointer if the detailed workflow lives under
`docs/engineering/`.

### Step 7 — Cross-Machine Confirmation

After Machine A works, repeat the same command sequence on Machine B. Do not change implementation
between machines unless a real portability issue appears.

For each machine, record:

- `tools/print_env_report.ps1` output summary,
- bootstrap result,
- configure/build/CTest result,
- importer direct launch result,
- any machine-local difference that did not affect the result.

If Machine B fails, classify the failure:

| Class | Example | Fix location |
|-------|---------|--------------|
| Missing prerequisite | no Visual Studio Build Tools | docs/setup prerequisite |
| Script detection bug | valid vcpkg not found | `tools/bootstrap_vcpkg.ps1` |
| Toolchain bug | CMake cannot find assimp/stb after install | `cmake/duct_vcpkg_toolchain.cmake` / presets |
| Runtime copy bug | build succeeds but exe misses DLL | `cmake/copy_vcpkg_runtime_dlls.cmake` / target CMake |
| Test-only issue | launch works, CTest path wrong | test registration |

### Step 8 — Implementation Checklist

Use this as the working checklist while implementing:

- [ ] Read mandatory pre-read docs.
- [ ] Add or update environment report script.
- [ ] Add or update dependency bootstrap script.
- [ ] Decide and document vcpkg source strategy.
- [ ] Ensure `extern/vcpkg` empty state has a clear error/remediation path.
- [ ] Ensure bootstrap installs to the preset's expected `VCPKG_INSTALLED_DIR`.
- [ ] Make CMake configure logs explicit about dependency mode.
- [ ] Verify asset importer DLL copy behavior.
- [ ] Add direct importer launch smoke if practical.
- [ ] Update local setup docs.
- [ ] Run targeted importer/resource tests.
- [ ] Run full non-GPU CTest, or record why it was not run.
- [ ] Repeat on the second machine or leave an explicit second-machine validation slot.

## 6. Validation Matrix

| Check | Machine A | Machine B | Required result |
|-------|-----------|-----------|-----------------|
| `git status --short` before work | yes | yes | clean or known local-only files |
| env report | yes | yes | paths/versions recorded |
| bootstrap vcpkg | yes | yes | dependencies installed into repo-local build tree |
| configure `debug-vcpkg-nmake` | yes | yes | succeeds without manual DLL/path edits |
| build `debug-vcpkg-nmake` | yes | yes | succeeds |
| non-GPU CTest | yes | yes | passes |
| direct importer `--help` | yes | yes | no missing-DLL popup |
| importer textured-material test | yes | yes | passes |

More detailed validation commands:

| Stage | Command | Expected |
|-------|---------|----------|
| Env report | `.\tools\print_env_report.ps1` | prints paths/versions, no mutation |
| Bootstrap | `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows` | installs manifest deps |
| Configure | `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake` | configure succeeds |
| Build importer | `.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake --target duct_asset_importer` | exe and DLLs produced |
| Importer launch | `.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help` | exit 0, no modal error |
| Targeted CTest | `ctest --preset debug-nmake --output-on-failure -R duct_test_importer_textured_material` | pass |
| Full CTest | `ctest --preset debug-nmake --output-on-failure` | pass except explicitly documented unrelated failures |

## 6.1 Troubleshooting Guide

| Symptom | Likely root cause | Evidence to collect | Preferred fix |
|---------|-------------------|---------------------|---------------|
| `extern/vcpkg` is empty | first setup or uninitialized dependency folder | `Get-ChildItem extern/vcpkg -Force` | run bootstrap with clone enabled |
| CMake cannot find `Stb` | dependencies not installed into expected prefix | CMake configure log, installed tree listing | rerun bootstrap; check `VCPKG_INSTALLED_DIR` |
| CMake cannot find `assimp` | same as above or wrong triplet | `build/debug/vcpkg_installed/<triplet>/share/assimp` | install correct triplet |
| importer exe starts in CTest but not Explorer/plain shell | PATH-dependent DLL discovery | exe directory DLL listing | copy vcpkg runtime DLLs beside exe |
| missing `assimp-vc145-mtd.dll` | debug assimp DLL not copied | post-build log and output dir listing | fix runtime copy script/search dir |
| build uses unexpected system package | broad CMake prefix/PATH leakage | CMake package path messages | make toolchain source explicit |
| one PC passes, another fails configure | Visual Studio/vcpkg drift | env reports from both PCs | align bootstrap/toolset or document prerequisite |
| stale build tree keeps bad cache | old `CMAKE_TOOLCHAIN_FILE`/prefix cached | `CMakeCache.txt` values | delete/reconfigure build tree after documenting |

## 6.2 Clean/Reset Rules

Allowed cleanup targets:

- `build/debug-nmake/`
- `build/debug/vcpkg_installed/`
- generated CMake cache/build directories
- generated exe-adjacent DLL copies inside build output directories

Do not delete automatically without explicit user action:

- `extern/vcpkg/` if it contains files,
- source files,
- user-created local reports,
- unrelated build trees.

If a cleanup command is added, prefer an explicit script option such as `-CleanInstalled`, not an
automatic destructive step.

## 7. Stop Conditions

Stop and discuss before continuing if:

- vcpkg must be fetched from the network but the current machine cannot access it.
- the two machines have incompatible Visual Studio/MSVC toolsets and the fix would require changing
  supported compiler policy.
- runtime DLL closure requires copying DLLs into source-controlled directories.
- fixing one preset breaks another documented preset.
- the work starts drifting into new asset pipeline features rather than reproducibility.
- bootstrap would need to overwrite a non-empty `extern/vcpkg` whose provenance is unclear.
- the only way to pass is to depend on a machine-global PATH entry that is not documented.

## 8. Definition of Done

The task is done when:

- one documented bootstrap command prepares dependencies on both machines,
- `extern/vcpkg` being empty is no longer confusing; the next action is explicit,
- CMake configure/build/test use the same local dependency contract,
- direct `duct_asset_importer.exe --help` starts without missing DLLs,
- non-GPU tests pass or any remaining failures are unrelated and documented,
- docs explain the workflow for both machines,
- no generated DLLs, vcpkg build trees, or machine-local caches are committed.

Detailed done checklist:

- [ ] Fresh or empty `extern/vcpkg` path produces a clear bootstrap path.
- [ ] Existing valid `extern/vcpkg` path is reused.
- [ ] Existing invalid `extern/vcpkg` path stops with a clear message.
- [ ] Dependencies install to the intended repo-local prefix.
- [ ] CMake configure log identifies dependency mode and prefix.
- [ ] `duct_asset_importer.exe --help` works outside CTest.
- [ ] Missing-DLL failure mode is covered by smoke test or documented manual check.
- [ ] Full non-GPU tests pass on the primary machine.
- [ ] Second machine validation is complete or blocked by a documented external prerequisite.
- [ ] Documentation matches the commands actually run.

## 9. Suggested Commit Split

1. `docs(build): document local dependency workflow`
2. `build(vcpkg): add reproducible dependency bootstrap`
3. `fix(build): make vcpkg toolchain selection explicit`
4. `test(tools): add asset importer launch smoke`

Keep commits smaller if validation finds separate issues.

Suggested file ownership per commit:

| Commit | Files |
|--------|-------|
| docs workflow | `docs/engineering/local-windows-setup.md`, optional `README.md` pointer |
| bootstrap | `tools/bootstrap_vcpkg.ps1`, optional `tools/print_env_report.ps1` |
| toolchain | `CMakePresets.json`, `CMakeLists.txt`, `cmake/duct_vcpkg_toolchain.cmake` |
| runtime smoke | `tools/asset_importer/CMakeLists.txt`, `cmake/copy_vcpkg_runtime_dlls.cmake`, tool integration CMake/tests |

## 10. Resolved And Deferred Questions

Resolved for this implementation:

1. Pin vcpkg source by `cmake/vcpkg-version.txt`.
2. Keep `build/debug/vcpkg_installed` as the shared local debug dependency prefix for now.
3. Treat missing runtime dependencies as a launch-smoke coverage issue first; promote to hard
   post-build failure only if DLL drift persists.
4. Keep `debug-vcpkg` as a legacy NMake alias using its existing `build/debug` build tree.
5. Use `debug-vcpkg-nmake` as the canonical local Windows validation preset.

Deferred until there is evidence from both machines:

1. Add a `vcpkg-configuration.json` builtin baseline if the pinned vcpkg source commit is not enough
   to prevent package-version drift in practice.
2. State a minimum exact MSVC toolset version after comparing `tools/print_env_report.ps1` output on
   both PCs.

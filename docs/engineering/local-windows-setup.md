# Local Windows Setup

This workflow is the supported local setup path for Windows machines. It is designed for the common
case where the same repository is used on two PCs and `extern/vcpkg` may be empty or stale on one of
them.

## Prerequisites

- Windows with PowerShell.
- For project files beyond the Win32 `MAX_PATH` limit, Windows long paths must be enabled
  (`HKLM\SYSTEM\CurrentControlSet\Control\FileSystem\LongPathsEnabled = 1`). Editor, runtime and
  GoogleTest executables embed `resources/windows/file_io.manifest` to opt in; neither the product
  nor the build changes this machine setting. This covers ordinary reads, atomic sibling-temp
  writes and transaction recovery without changing persisted asset paths.
- Visual Studio Build Tools or Visual Studio with the MSVC C++ workload.
- CMake available on `PATH`.
- Git available on `PATH`.
- clang-format 22.1.4 on `PATH`, matching `tools/clang-format-version.txt`. If `PATH` has
  another version, install the pin with
  `python -m pip install "clang-format==22.1.4"` and put that binary first, then run
  `python tools/check_clang_format.py --root . --version-only`.
- Optional: WSL with a Linux distro for GCC/Clang portability verification.
- Network access is needed only the first time `extern/vcpkg` is cloned or when the pinned vcpkg
  commit is not present locally.

## First-Time Setup

Run this on a fresh machine or when `extern/vcpkg` is empty:

```powershell
git pull
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
.\build\debug-msvc-ninja\tools\asset_importer\duct_asset_importer.exe --help
```

`-AllowClone` is the explicit approval for the script to clone vcpkg into `extern/vcpkg`.

## Daily Build/Test

After `extern/vcpkg` is already valid:

```powershell
git pull
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

The watchdog runs its child command in the current PowerShell directory. Relative `-LogDirectory`
paths are also resolved there, even when the shell's process working directory differs.

The direct importer smoke is useful after dependency or CMake changes:

```powershell
.\build\debug-msvc-ninja\tools\asset_importer\duct_asset_importer.exe --help
```

## Canonical MSVC Ninja Path

`debug-msvc-vcpkg-ninja` is the canonical Windows path. It uses MSVC `cl`, Ninja, and the shared
repo-local vcpkg installed tree:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-msvc-vcpkg-ninja
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure
```

NMake presets have been removed. If MSVC+Ninja fails, diagnose that failure or use the existing
clang-cl+Ninja compiler fallback; do not create an ad-hoc serial generator path.

Windows editors and shells must use this same daily tree. Do not configure `debug`, `debug-vcpkg`,
or any other Debug binaryDir for local work. GPU, clang-cl, and WSL trees are opt-in gates, not
second daily workspaces.

`tools/with_msvc_env.ps1` creates `DeveloperCache\Duct\Temp` on the repository's drive and sets
`TEMP` and `TMP` for its child command. For a checkout under `D:\Projects\Duct-Engine`, this is
`D:\DeveloperCache\Duct\Temp`. Compiler and test temporary files therefore use the repository's
drive instead of the inherited user Temp directory. System and user environment settings are not
changed. Direct commands that bypass this wrapper retain their inherited temporary paths.

Launch the editor by double-clicking `build/debug-msvc-ninja/editor-app/duct_editor.exe` or by
running that executable from any working directory. The editor uses build-configured absolute
paths for its default `config/engine.toml` and `config/project_manager.toml`; launching from the
repository root is not required. Opening a project still uses that project's engine config.
Relative resource paths in a config resolve against the config file's directory.

## DirectXTex in Debug builds

`vcpkg-configuration.json` registers `cmake/vcpkg-triplets/`. Its `x64-windows` and `x64-linux`
triplets include the pinned built-in triplets and customize only `PORT=directxtex` through
[`VCPKG_CMAKE_CONFIGURE_OPTIONS_DEBUG`](https://learn.microsoft.com/en-us/vcpkg/users/triplets#vcpkg_cmake_configure_options).
Triplet names, linkage, package versions/features, and `build/debug/vcpkg_installed` stay unchanged.
There is no DirectXTex overlay port or change to Duct's compiler flags. `.gitattributes` keeps these
triplet files LF-only so checkout line-ending conversion does not invalidate their package ABIs.

- Windows DirectXTex Debug replaces `/MDd /Z7 /Ob0 /Od /RTC1` with `/MDd /Z7 /O2 /Ob2`.
  Replacing the Debug flag string removes `/RTC1`, which cannot be combined with `/O2`, rather
  than appending an optimization flag to incompatible defaults. `/MDd`, Debug configuration,
  `_DEBUG`, and `_ITERATOR_DEBUG_LEVEL=2` remain; do not link the Release library into Debug.
- Linux DirectXTex Debug uses `-g -O2`, without defining `NDEBUG`. Other ports and Release flags
  keep their built-in settings. CPU encoding still uses Duct shared jobs, not
  `TEX_COMPRESS_PARALLEL`.

Install through the existing bootstrap command above so vcpkg sees the registered overlay triplets,
then rebuild the importer and editor in the canonical tree. A triplet change invalidates package
ABIs even for ports whose flags are unchanged; allow vcpkg to rebuild them. Do not delete the
shared installed directory, create another dependency tree, or copy Release DLLs into Debug.

If Windows and Linux packages coexist in that shared directory, inspect `vcpkg install --dry-run`
before a manifest install: manifest mode removes packages outside the requested dependency set.
For a host-only rebuild that must preserve the other host's packages, use vcpkg's classic
remove/install commands with the recorded package/feature set, the same pinned checkout,
`--x-install-root=build/debug/vcpkg_installed`, `--overlay-triplets=cmake/vcpkg-triplets`, and
`--overlay-ports=cmake/vcpkg-overlays`. Run Windows and WSL package operations serially.

## Optional Build Profiling

Use `tools/build_test/profile_build.ps1` when clean or incremental build time needs evidence before
changing CMake, test topology, PCH, compiler cache, or generator presets. `-PlanOnly` writes the
planned phase JSON without running configure/build/CTest:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -PlanOnly
```

Run a normal no-clean baseline:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -NoClean
```

Run a targeted target baseline when investigating one expensive or stale target:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -BuildTarget duct_test_math -NoClean
```

Run a clean build-tree baseline only when you intentionally want to remove the preset binary
directory under `build/`:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -CleanBuildTree
```

Profiles are written under `build\build-profile\` by default. They are generated diagnostics and
should not be committed.

## Runtime DLL Policy

Windows product/tool executables copy runtime DLLs beside the executable through Duct's explicit
`duct_copy_runtime_dlls()` CMake helper. GoogleTest executables normally avoid copying DLLs; CTest
uses a launcher that prepends the test output directory and the active vcpkg runtime bin directory to
`PATH` during discovery and execution.

D3D12 Agility and DXC are explicit deployment exceptions for product and test executables. The
manifest-pinned `directx-dxc` package supplies `dxcompiler.dll` and `dxil.dll` beside each exe;
DXIL reflection loads the compiler by its full exe-relative path and caches the load result for
the process lifetime. External DXC installations on `PATH` are not used. Missing bundled DXC
fails reflection tests rather than skipping them.

Run tests through CTest:

```powershell
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-msvc-ninja-no-benchmark --output-on-failure -R "^duct_test_math"
```

Only configure with `-DDUCT_COPY_TEST_RUNTIME_DLLS=ON` when a local workflow must run test
executables directly outside CTest.

## Test Topology Report

Use the topology report before merging many small unit test executables into module-level bundles:

```powershell
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
```

The text output lists current test target counts and unit directories that are reasonable bundle
candidates. Use JSON output when comparing reports or attaching build-profile evidence:

```powershell
python tools\build_test\report_test_topology.py --root . --format json --min-bundle-targets 4
```

Do not bundle GPU/window/integration/benchmark tests as a default build-speed shortcut. Their
process isolation is part of the gate contract.

## Incremental Failure Capture

Treat "incremental build/test fails, clean build fixes it" as a build graph or stale-runtime-state
sample until proven otherwise. Capture one sample before changing broad CMake dependencies or
asking developers to clean by habit.

Record:

- Git branch and commit, plus `git status --short`.
- Preset, build preset, test preset, and exact target or test filter.
- Changed files since the last known-good build.
- Failing command, exit code, crash dialog text, and the first failing test name.
- Whether `ctest -N` can discover the test before the failure.
- Whether `.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -BuildTarget <target> -NoClean`
  reproduces the failure.
- Whether `.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -BuildTarget <target> -CleanBuildTree`
  clears it.

Run the build graph audit before adding dependency workarounds:

```powershell
python tools\build_test\audit_build_graph.py --root .
```

If the failure is caused by undefined behavior or a product/runtime bug rather than stale build
state, move it back to ordinary debugging and add a focused regression test there. Do not compensate
for code bugs with broad CMake rebuild triggers.

## Optional WSL Linux Portability Verification

Use this when a Windows machine needs to prove the code is not only MSVC/clang-cl clean. The script
runs the Linux GCC and/or Clang presets inside WSL, then runs the include-boundary checker plus
unit and non-GPU integration tests.

Every phase reports independently: configure, build, shader validation, include boundaries,
build-graph audit, unit tests, and non-GPU integration tests each prints `[wsl-linux] stage
start/pass/FAIL`, and the closing `[wsl-linux] stage summary` block lists every result. A failed
stage no longer stops later stages, but the run exits non-zero if any stage failed; unit and
integration both keep `--no-tests=error`, so an empty selection fails instead of passing.

Sanitizer runs (`-Sanitizer asan-ubsan` or `-Sanitizer tsan`) are headless: the script exports
`SDL_VIDEODRIVER=dummy` so the SDL3 X11 backend's third-party libX11 globals are not reported as
first-party LSan leaks (C2). No SDL X11 suppressions are added, and ordinary portability runs keep
the normal video driver.

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler both
```

The script preserves CMake caches and defaults to two concurrent build/test jobs and one linker.
For memory-limited WSL machines, run one compiler at a time and place build outputs on the distro's
ext4 filesystem. `-BuildRoot` takes an absolute Linux path and creates a separate directory per
compiler; the source checkout stays in place. A new build root needs an initial build, then reruns
are incremental. A GCC-only run is not evidence that Clang passed.
Before using ext4, check free space on the Windows volume containing the distro VHDX as well as
inside Linux. A large virtual capacity does not reserve host space: growing Debug build outputs
can fill the host volume and leave ext4 read-only. Confirm the distro storage location first;
stop on disk-full or read-only errors instead of retrying or clearing caches.

```powershell
.\tools\run_wsl_linux_verification.ps1 -Compiler gcc -Parallel 2 -LinkParallel 1 -BuildRoot /home/your-user/duct-verification
```

Replace `your-user` with the Linux account name. Libraries, objects, and executables in that build
root avoid linking through `/mnt` file sharing. Use the same root on subsequent runs; do not delete
the cache to recover from a failed compile. CTest runs directly against that build directory.
After an OOM, identify any damaged artifact before
rebuilding it; do not reuse a corrupt archive as verification evidence.

If WSL is present but no distro is installed, install one first:

```powershell
wsl.exe --install Ubuntu
```

Inside the WSL distro, install the expected toolchain packages and provide a Linux vcpkg checkout:

```bash
sudo apt-get update
sudo apt-get install -y cmake ninja-build gcc g++ clang python3 git curl zip unzip tar pkg-config \
  libvulkan-dev \
  libx11-dev libxrandr-dev libwayland-dev libxkbcommon-dev \
  libxcursor-dev libxft-dev libxfixes-dev libxi-dev libxinerama-dev \
  libxss-dev libxtst-dev libegl1-mesa-dev libgl-dev
export VCPKG_ROOT=/usr/local/share/vcpkg
```

If you point `VCPKG_ROOT` at the repo-local `extern/vcpkg` checkout from WSL, bootstrap the Linux
binary once with `./bootstrap-vcpkg.sh`.

## Dependency Layout

| Path | Purpose |
|------|---------|
| `extern/vcpkg/` | Script-managed vcpkg checkout pinned by `cmake/vcpkg-version.txt`. |
| `build/debug/vcpkg_installed/` | Manifest dependency install root shared by local debug presets. |
| `build/debug-msvc-ninja/` | Canonical Windows MSVC+Ninja build tree. |
| `build/debug-msvc-ninja-gpu/` | Canonical Windows strict GPU build tree. |

Generated dependencies and copied DLLs are build artifacts and must not be committed.

## Presets

- `debug-msvc-vcpkg-ninja` is the canonical Windows local validation preset.
- `debug-msvc-vcpkg-ninja-gpu` is the canonical Windows GPU validation preset.
- `debug-vcpkg-env` uses an externally provided `VCPKG_ROOT` and is primarily useful for CI or
  explicitly managed external environments.
- `linux-gcc-vcpkg-env` and `linux-clang-vcpkg-env` are WSL/Linux portability presets using
  `VCPKG_ROOT` and `x64-linux`.

## Troubleshooting

| Symptom | Action |
|---------|--------|
| `extern/vcpkg` is empty | Run `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone`. |
| `extern/vcpkg` is non-empty but invalid | Inspect it manually; the bootstrap script will not delete it. |
| `extern/vcpkg` has sources but no `vcpkg.exe` | Bootstrap was interrupted; rerun `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows`. |
| CMake cannot find `assimp` or `stb` | Run `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows` and check `build/debug/vcpkg_installed/x64-windows/share`. |
| Product/tool exe reports a missing DLL | Rebuild that target and check its exe directory for vcpkg DLLs copied by `duct_copy_runtime_dlls()`. |
| Test exe reports a missing DLL when launched directly | Run it through CTest, or reconfigure with `-DDUCT_COPY_TEST_RUNTIME_DLLS=ON` for direct exe launch. |
| CMake keeps using stale paths | Reconfigure or delete the affected build tree after checking `CMakeCache.txt`. |
| WSL script says no Linux distro can run | Install a distro, for example `wsl.exe --install Ubuntu`. |
| WSL script says Linux `vcpkg` is missing | Run `./bootstrap-vcpkg.sh` inside the WSL vcpkg checkout or set `VCPKG_ROOT` to a Linux vcpkg install. |

## Cleaning Generated State

Keep the daily Windows tree and the shared vcpkg install:

- Keep `build/debug-msvc-ninja/`
- Keep `build/debug/vcpkg_installed/`
- Keep `extern/vcpkg/` unless it is empty or you are intentionally re-bootstrapping

Safe to delete after the corresponding gate, or when they are leftover duplicates:

```powershell
# Duplicate / leftover Windows trees (not the daily path)
Remove-Item -Recurse -Force .\build\debug-clangcl
Remove-Item -Recurse -Force .\vcpkg_installed

# Opt-in gate trees
Remove-Item -Recurse -Force .\build\debug-msvc-ninja-gpu
Remove-Item -Recurse -Force .\build\linux-gcc
Remove-Item -Recurse -Force .\build\linux-clang
Remove-Item -Recurse -Force .\build\verification

# Stale compile outputs under the shared vcpkg parent; keep vcpkg_installed
Get-ChildItem .\build\debug -Force | Where-Object { $_.Name -ne 'vcpkg_installed' } | Remove-Item -Recurse -Force
```

Do not delete a non-empty `extern/vcpkg` automatically. If it is invalid, inspect it first.
Do not delete all of `build/debug/`; that folder still owns the shared `vcpkg_installed` tree.

# Local Windows Setup

This workflow is the supported local setup path for Windows machines. It is designed for the common
case where the same repository is used on two PCs and `extern/vcpkg` may be empty or stale on one of
them.

## Prerequisites

- Windows with PowerShell.
- Visual Studio Build Tools or Visual Studio with the MSVC C++ workload.
- CMake available on `PATH`.
- Git available on `PATH`.
- Network access is needed only the first time `extern/vcpkg` is cloned or when the pinned vcpkg
  commit is not present locally.

## First-Time Setup

Run this on a fresh machine or when `extern/vcpkg` is empty:

```powershell
git pull
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

`-AllowClone` is the explicit approval for the script to clone vcpkg into `extern/vcpkg`.

## Daily Build/Test

After `extern/vcpkg` is already valid:

```powershell
git pull
.\tools\print_env_report.ps1
.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 cmake --build --preset debug-vcpkg-nmake
.\tools\run_with_watchdog.ps1 -- .\tools\with_msvc_env.ps1 ctest --preset debug-nmake --output-on-failure
```

The direct importer smoke is useful after dependency or CMake changes:

```powershell
.\build\debug-nmake\tools\asset_importer\duct_asset_importer.exe --help
```

## Dependency Layout

| Path | Purpose |
|------|---------|
| `extern/vcpkg/` | Script-managed vcpkg checkout pinned by `cmake/vcpkg-version.txt`. |
| `build/debug/vcpkg_installed/` | Manifest dependency install root shared by local debug presets. |
| `build/debug-nmake/` | Recommended Windows local build tree. |

Generated dependencies and copied DLLs are build artifacts and must not be committed.

## Presets

- `debug-vcpkg-nmake` is the canonical Windows local validation preset.
- `debug-vcpkg` is kept as a legacy local-vcpkg debug preset for existing workflows.
- `debug-vcpkg-env` uses an externally provided `VCPKG_ROOT` and is primarily useful for CI or
  explicitly managed external environments.

## Troubleshooting

| Symptom | Action |
|---------|--------|
| `extern/vcpkg` is empty | Run `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows -AllowClone`. |
| `extern/vcpkg` is non-empty but invalid | Inspect it manually; the bootstrap script will not delete it. |
| `extern/vcpkg` has sources but no `vcpkg.exe` | Bootstrap was interrupted; rerun `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows`. |
| CMake cannot find `assimp` or `stb` | Run `.\tools\bootstrap_vcpkg.ps1 -Triplet x64-windows` and check `build/debug/vcpkg_installed/x64-windows/share`. |
| `duct_asset_importer.exe` reports a missing DLL | Rebuild `duct_asset_importer` and check the exe directory for vcpkg DLLs. |
| CMake keeps using stale paths | Reconfigure or delete the affected build tree after checking `CMakeCache.txt`. |

## Cleaning Generated State

Safe cleanup targets are build outputs and installed dependencies:

```powershell
Remove-Item -Recurse -Force .\build\debug-nmake
Remove-Item -Recurse -Force .\build\debug\vcpkg_installed
```

Do not delete a non-empty `extern/vcpkg` automatically. If it is invalid, inspect it first.

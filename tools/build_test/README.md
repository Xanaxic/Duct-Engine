# Build/Test Tools

This directory owns local build and test diagnostics that should not be scattered in `tools/`.

Current tools:

- `profile_build.ps1`: profile configure/build/CTest phases and write JSON diagnostics.
- `audit_build_graph.py`: audit conservative build graph policy signals and CMake dependency
  allowlists before adding broad rebuild workarounds or product links.
- `report_test_topology.py`: report CTest/GoogleTest executable topology and bundle candidates.

Tool tests live in `tools/build_test/tests` and are included in the CTest-registered
`duct_py_tools_tests` gate:

```powershell
python -m pytest tools\tests tools\build_test\tests -q
```

Common diagnostics:

```powershell
.\tools\build_test\profile_build.ps1 -Preset debug-msvc-vcpkg-ninja -PlanOnly
python tools\build_test\audit_build_graph.py --root .
python tools\build_test\report_test_topology.py --root . --min-bundle-targets 4
```

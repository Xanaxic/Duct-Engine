# ImGuizmo Vendor Snapshot

This directory contains the ImGuizmo source files used by `duct_editor_widgets`.

- Upstream: https://github.com/CedricGuillemet/ImGuizmo
- Commit: `be8aa4aeab86b402701c8c1df011bd8cd776760b`
- Version marker in source: `v1.92.5 WIP`
- License: MIT, copied as `LICENSE`
- Vendored files: `ImGuizmo.h`, `ImGuizmo.cpp`

The include path is private to `duct_editor_widgets`; public Duct headers must not expose ImGuizmo
types.

## Duct integration contract

`Manipulate` requires an explicit `activationAllowed` argument. The Duct viewport router owns
pointer arbitration and matching button releases, so `Manipulate` does not request ImGui global
mouse capture while a handle is hovered or active. Handle hit-testing, hover, activation, and
matrix manipulation remain inside ImGuizmo. `ViewManipulate` retains the upstream ImGui capture
behavior because it is an interactive native widget rather than a product-routed viewport gizmo.

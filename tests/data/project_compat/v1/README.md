# Project persistence v1 compatibility fixtures

These files are immutable reader inputs for the PM4-R15 compatibility gate. Tests copy fixtures to
temporary directories before invoking production readers or Project Manager operations. No test may
write directly to this directory.

## Provenance

- `project_index/historical-valid-186e6cac.toml` follows the exact field set and writer order from
  `186e6cacbccf54fb88eeabded7527c5258c0203c` (`feat(editor): add project index storage`).
- `project_index/invalid-duplicate-project-id-186e6cac.toml` is the persisted duplicate-ID input
  committed with the original ProjectIndex v1 tests at the same revision.
- `manifest/historical-valid-9df3ccd6.ductproj` follows the exact writer field set and order from
  `9df3ccd64baa79ceb32cc5e3b162aad13ce9c7fc` (`feat(core): PR 6a - project manifest writer
  (.ductproj v1)`).
- Files named `contract-*` are valid v1 grammar variants used to lock supported field ordering,
  UTF-8 paths, and recent-project states. They are not claimed to be historical writer output.
- Files named `invalid-*` are fail-closed reader inputs. They are not claimed to be writer output.

All fixtures are checked out with LF line endings through the repository `.gitattributes`. Tests
lock their SHA-256 values, semantic results, and the invariant that read-only operations leave copied
fixture bytes unchanged.

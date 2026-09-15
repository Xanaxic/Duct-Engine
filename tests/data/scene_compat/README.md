# Scene persistence compatibility fixtures

Immutable reader inputs for scene format version gating. Tests read these files directly; no test
may write to this directory.

## Provenance

- `v5/empty-scene-v5.scene` is a synthetic outer-format fixture: a v5 `SCN0` header (version 5, no
  entity ids) wrapping four empty binary sections whose embedded document bytes use the v1 inner
  format. It is not the output of any revision's writer; it only locks the outer scene version
  gate.

## Contract

The current reader supports only the current format version and reports
`ErrorCode::SchemaVersionMismatch` for older versions at the read entry (no migration, no
cross-version field skipping). Loading `empty-scene-v5.scene` must fail with that code and leave
the target world empty. Tests lock the fixture SHA-256 so silent edits cannot weaken the gate.

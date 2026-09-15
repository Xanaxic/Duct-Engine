# Binary serialization compatibility fixtures

Immutable reader inputs for binary format version gating. Tests read these files directly; no test
may write to this directory.

## Provenance

- `v1/empty-document-v1.bin` is a genuine v1 binary document as defined before
  `582fd98f4` (`chore: harden serialization and vulkan foundations`): `DUCT` header with version 1,
  empty type table, empty object list, and the v1 additive byte-sum checksum (zero for an empty
  document). It is not a corrupted file.

## Contract

The reader accepts only the current format version. v1 used an additive checksum that cannot detect
reordering, so a v1 file must never be silently validated as if it carried a CRC; the reader reports
`ErrorCode::SchemaVersionMismatch` from `BeginDocument`. Tests lock the fixture SHA-256 so silent
edits cannot weaken the gate.

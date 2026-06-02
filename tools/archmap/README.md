# ArchMap

ArchMap turns architecture document front-matter into a validated dependency map and generated indexes.

## Commands

```powershell
pip install -e tools/archmap[test]
archmap check
archmap generate
archmap check --generated
archmap validate-fixtures
pytest tools/archmap/tests
```

## Source Of Truth

- Module metadata lives in `docs/architecture/**/*.md` YAML front-matter.
- Standards live in `docs/standards/*.md`.
- `MAP.md`, `architecture.json`, and `05-infrastructure/module-registry.md` are generated outputs.
- After changing front-matter, dependencies, CMake targets, standards declarations, or status
  markers, run `archmap generate` and use `archmap check --generated` before commit.

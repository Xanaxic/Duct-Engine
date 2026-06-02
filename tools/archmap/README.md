# ArchMap

ArchMap turns architecture document front-matter into a validated dependency map and generated indexes.

## Commands

```powershell
pip install -e tools/archmap[test]
archmap check
archmap generate
archmap validate-fixtures
pytest tools/archmap/tests
```

## Source Of Truth

- Module metadata lives in `docs/architecture/**/*.md` YAML front-matter.
- Standards live in `docs/standards/*.md`.
- `MAP.md`, `architecture.json`, and `05-infrastructure/module-registry.md` are generated outputs.

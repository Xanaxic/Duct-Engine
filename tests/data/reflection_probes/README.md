# Analytic reflection cubes

Regenerate with `python tests/data/reflection_probes/generate_fixtures.py` (Python standard library).
All four files are 4x4 RGBA16F, six faces, three full mips, face-major, DRFL format 2
with explicit FP16 format ID 2 and a 108-byte header.

- `roughness.ductreflection`: mip 0 red, mip 1 green, mip 2 blue, on every face.
- `red.ductreflection`: red on every face and mip.
- `green.ductreflection`: green on every face and mip.
- `directions.ductreflection`: +X red, -X cyan, +Y green, -Y magenta, +Z blue, -Z yellow.

Every RGB channel is exactly 0 or 1; alpha is 1. Capture is at the origin, world box
[-1,1] meters, priority 0, transition 0.5 meters. The originating stable probe ID is
00000000-0000-0051-0000-000000000001 (hi=0x51, lo=1). Source dependencies are empty
because these fixtures are analytic, not baked from a scene. Total payload is 1008 bytes per cube.

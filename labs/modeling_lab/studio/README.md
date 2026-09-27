# Duct Modeling Studio

The modeling prototype for the Duct editor: Hammer-style level blocking plus Blender-style mesh editing, in one viewport.
It was rebuilt from scratch on 2026-09-27 and replaces `../r3/`, which is kept for reference only.

```powershell
cd labs/modeling_lab/studio
npm install          # first time only
node serve.cjs       # http://127.0.0.1:4391
```

Add `?empty` to the URL to start with an empty scene. Press `?` in the app for the full shortcut list.

## Getting started (60 seconds)

1. Press `B` and drag a rectangle on the grid. Release, move the mouse up to set the height, then click. You can also type `3.2` and press `Enter`.
2. Press `H` and move the mouse to set the wall thickness, then click. The block is now a room.
3. Press `O`, hover over a wall, and drag a rectangle that starts near the floor. That makes a door. Click to cut it.
4. Press `Tab` to enter Edit mode. Press `3` for faces and click the roof. Press `E`, move the mouse up, then click to extrude.
5. Press `2` for edges. Hold `Alt` and hover over an edge to preview its loop, then click. Press `Ctrl+R` over a wall for a loop cut: scroll to add cuts, click, move to slide, click.
6. Drag a material from the bottom bar onto any face.

## Controls

| | |
|---|---|
| Orbit / Pan / Zoom | Middle-drag / `Shift` + middle-drag / wheel. `Alt` + left-drag also orbits in Object mode |
| Fly | Hold right mouse button, then `W A S D Q E` (`Shift` = faster, wheel = speed) |
| Frame / Isolate / X-Ray / Wire / Player | `F` / `/` / `Alt+Z` / `Shift+Z` / `P` (1.80 m capsule for scale) |
| Object ↔ Edit | `Tab` |
| Gizmo tools | `Q` select, `W` move, `E` rotate, `T` scale |
| Free transform | `G` move, `R` rotate, `S` scale. Then `X Y Z` locks an axis (press twice for local), `Shift+X` locks a plane, and you can type a value. `Ctrl` toggles snapping. Click or `Enter` to confirm, `Esc` or right-click to cancel |
| Object | `B` Block, `H` Hollow, `O` Opening, `Ctrl+D` duplicate (then move), `Ctrl+J` join, `Ctrl+A` apply transform, `X` / `Del` delete. Toolbox: Ramp, Stairs, Arch, Cylinder, Pipe, Sphere, Mirror, To Floor, Origin |
| Edit | `1 2 3` vertex / edge / face, `Alt+Click` loop, `Ctrl+Alt+Click` ring, `L` linked, `Ctrl` `+` / `-` grow / shrink, `A` all |
| Edit tools | `E` extrude, `I` inset, `Ctrl+B` bevel, `Ctrl+R` loop cut, `M` merge, `J` connect, `Shift+F` fill, `Ctrl+T` triangulate, `Shift+D` duplicate faces, `P` separate, `X` delete / dissolve menu. Toolbox: Subdivide, Bridge, Weld, Flip |
| View | `Ctrl+Shift+T` triangles, `Shift+Z` wireframe, `Alt+Z` X-Ray, `P` player capsule (Object mode) |
| Undo / Redo | `Ctrl+Z` / `Ctrl+Y` |

All shortcuts use physical keys, so they still work with a Chinese IME switched on.

After an operation finishes, its panel stays open in the bottom-right corner of the viewport. Changing a value there re-runs the operation, still as a single undo step, until you do something else.

## Design choices

- **One keymap.** Every key does one thing in both modes. The only exception is `E`, which is Extrude in Edit mode, as in Blender.
- **One lifecycle.** Every tool goes start → live preview → adjust (mouse, typed value, or wheel) → click or `Enter` to confirm, `Esc` or right-click to cancel.
- **See what you edit.** Edit mode always shows the full wireframe. Hover previews exactly what a click will select, including whole loops while `Alt` is held.
- **Object selection** is a single silhouette outline, not every edge lit up.
- **Viewport**:
  - Lights follow the camera, like Blender's Solid view.
  - GTAO adds contact shadows.
  - The grid adapts to zoom and never turns into a moiré carpet.
  - Textures are quiet 1 m dev tiles with world-aligned UVs.
- **Look**: Duct's real editor color tokens (`engine/ui/ui_theme`), Inter and JetBrains Mono, and Duct's own icon set. Modeling verbs have no Duct icon yet, so they are drawn in the same style.

## Code map

| | |
|---|---|
| `src/geo/` | Pure mesh kernel: `mesh.js` (data, clean, validate), `ops.js` (extrude / inset / bevel / loop cut / merge / delete / dissolve), `level.js` (hollow, opening), `triangulate.js` |
| `src/doc.js` | Document state, object transforms, snapshot undo history |
| `src/view/` | Renderer (lights, AO, outline, grid), camera rig, picking, scene drawing, gizmo |
| `src/tools/` | Tool lifecycle controller, creation tools, edit verbs, selection logic, modal transform |
| `src/input.js` | All keyboard and mouse routing, in one place |
| `src/ui/` | Panels (toolbox, outliner, inspector, materials) and chrome (tooltip, menus, status, op panel, help) |

## Tests

```powershell
node tests/kernel.mjs    # 19 geometry checks (validity, closed shells, face counts)
node tests/kernel2.mjs   # 19 checks for bevel / subdivide / bridge / fill / connect / weld / dissolve
node tests/prims.mjs     # 7 primitives: closed, and every face wound outward (ray parity)
node tests/accept.cjs    # 28 end-to-end checks with real mouse + keyboard (server must be running)
```

## Known limits

- Bevel works on edges that are shared by exactly two faces. It supports n-gons, corners where several bevelled edges meet, and any number of segments. If a bevel would leave a hole, it refuses and says why.
- Hollow works on axis-aligned blocks. Opening works on walls that have a back face (a hollowed block or a wall slab).
- Not built yet: Clip, Spin, Sew, knife, UV tools and a real save/load.

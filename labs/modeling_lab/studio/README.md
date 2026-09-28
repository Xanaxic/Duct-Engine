# Duct Modeling Studio

A modeling prototype for the Duct editor. It combines Hammer-style level blocking, Blender-style mesh editing and Hammer-style terrain displacement in one viewport. The priority is the UI, the interaction and the overall product feel. The algorithms only need to be good enough; they get redone properly in the engine.

```powershell
cd labs/modeling_lab/studio
npm install          # first time only
node serve.cjs       # http://127.0.0.1:4391
```

Add `?empty` to the URL to start with an empty scene, or `?fresh` to skip the "restore last session" prompt.

Right-click anything for its context menu. Press `?` to see every shortcut.

## Five-minute tour

1. **Block out a room**
   - Press `B`, drag a footprint on the grid, raise the height, click.
   - Press `H` and move the mouse to set the wall thickness. The room is shown as a section while you adjust it.
   - Press `O` and drag on a wall near the floor to cut a door.
2. **Arrange**
   - `G`, `R`, `S` move, rotate and scale. Press `X`, `Y` or `Z` to lock an axis, or type a number.
   - `Ctrl+D` duplicates. `Ctrl+J` joins, and `Ctrl+Shift+J` splits the result apart again.
   - `Ctrl+M` mirrors. Choose the axis and flip or copy in the panel at the bottom right.
   - `D` edits the pivot. It moves only the origin; the geometry stays where it is.
3. **Edit the mesh**
   - Press `Tab`, then `1`, `2` or `3` for vertex, edge or face mode. Right-click shows the tools for that mode.
   - Hold `Alt` over an edge to preview its loop.
   - `Ctrl+R` loop cut, `Ctrl+B` bevel, `E` extrude, `K` knife.
   - Press `O` to turn on soft selection, then `G`. The mouse wheel changes the falloff radius.
4. **Terrain**
   - Create one from Blockout › Terrain, then press `Shift+S` to sculpt.
   - `1` to `5` pick the brush: raise, lower, smooth, flatten, noise.
   - `F` sizes the brush in the viewport: move the mouse, click to set, `Esc` to cancel. `Ctrl+F` sizes the inner ring, `Shift+F` the strength.
   - `Ctrl+wheel` changes the radius, `Shift+wheel` the inner ring. `[` and `]` still work.
   - Right-click opens the brush menu (brushes and sliders). `Ctrl+Z` undoes the last stroke.
   - The inner ring is a share of the radius, so resizing keeps the brush shape. Brush settings are remembered.
   - Hold `Shift` to smooth, `Ctrl` to invert.
5. **Hotspot (Source 2)**
   - Select an object and press `Shift+U`, or in Edit face mode select faces and press `Shift+U`.
   - Every face gets the trim-sheet rectangle that fits its size: large panels on walls, the door panel on door-shaped faces, trim strips on jambs and ledges.
   - Strips repeat along their length at a constant texel density, so nothing stretches.
   - The inspector's Texture section shows which rectangle each face picked.
6. **Textures**
   - Drag a material from the bottom bar onto a face.
   - In Edit face mode, the inspector's **Texture** section offers World, Face and Fit mapping, plus Adjust (`U`) for scale, offset and rotation.
7. **Save**
   - `Ctrl+S` saves a `.duct.json` file to disk. `Ctrl+O` opens one, or drop the file onto the window.
   - Work is also autosaved in the browser, and the app offers to restore it on the next start.
   - File › Export OBJ exports the scene as OBJ.

## Layout

| Area | What it is for |
|---|---|
| Header | Mode and component, transform orientation, pivot point, snap (grid or vertex, and size), soft selection, shading (wire, solid, material), X-Ray, and the Overlays menu (grid, edges, triangles, statistics, player scale) |
| Left rail | Gizmo tools (`Q` `W` `E` `T`), Edit Pivot, Frame, Isolate |
| Toolbox | Every tool for the current mode, in groups. Hovering a disabled tool tells you why it is disabled. The card at the bottom lists what you can do next |
| Viewport HUD | Mode, shading and statistics: selection counts and size in meters, like Blender's statistics overlay |
| Op panel (bottom right) | Parameters of the running or last operation. Changing a value re-runs the operation as the same undo step |
| Inspector | Transform, origin (pivot position, Edit, Set), selection, texture mapping with a UV preview, materials, mesh health |

## Rules the whole app follows

- **One command table.** `src/commands/registry.js` feeds the toolbox, the right-click menus, the main menu bar and the keyboard shortcuts, so labels, shortcuts and disabled reasons always agree.
- **One tool lifecycle.** Start, live preview, adjust (mouse, typed value, wheel or panel), then click or `Enter` to confirm and `Esc` or right-click to cancel.
- **Right mouse button.** A click opens the context menu, or cancels a running tool. A drag flies the camera, as in Unreal.
- **Physical keys.** Shortcuts are matched by physical key, so they still work with a Chinese IME on.

## Code map

| Folder / file | Contents |
|---|---|
| `src/geo/` | Mesh kernel: `mesh.js` (data, clean, validate); `ops.js`, `ops2.js`, `ops3.js`, `ops4.js` (edit operations, bevel, plane cut, spin, sew); `level.js` (hollow, opening); `prims.js`; `sculpt.js`; `uv.js`; `hotspot.js` (trim sheet + rect matching); `triangulate.js` |
| `src/commands/` | `registry.js` (every command), `actions.js` (what they do), `menus.js` (context menus) |
| `src/tools/` | Tool lifecycle (`controller.js`), shapes, line tools and sculpt (`draw-tools.js`), edit verbs, object actions, selection, the modal transform with soft selection |
| `src/view/` | Renderer (lights, GTAO, outline, grid), camera, picking, drawing, gizmo |
| `src/ui/` | Panels, header dropdowns and main menus, files, chrome (tooltip, menus, op panel, help) |
| `src/io.js` | Save, open, validate, autosave, OBJ export |

## Tests

```powershell
node tests/kernel.mjs; node tests/kernel2.mjs; node tests/kernel3.mjs; node tests/kernel4.mjs
node tests/prims.mjs; node tests/sculpt.mjs; node tests/io.mjs; node tests/hotspot.mjs
node tests/accept.cjs    # 28 end-to-end checks with real mouse and keyboard (server must be running)
node tests/accept3.cjs   # 20 end-to-end checks: menus, header, pivot, split, mirror, clip, knife, spin, UV, soft selection, sculpt, vertex snap, hotspot, files
```

## Known limits

The algorithms are deliberately simple and will be redone properly in the engine.

- Bevel only works on edges shared by exactly two faces.
- Sew needs two open borders with the same number of vertices.
- Clip and Knife cut with a flat plane taken from the line you draw.
- UV editing is limited to per-face mapping, scale, offset and rotation. There is no unwrap and no UV island editor.
- Hollow only works on axis-aligned blocks. Opening only works on walls that have a back face.
- Save uses the File System Access API, which Chrome and Edge support. Other browsers fall back to a download.

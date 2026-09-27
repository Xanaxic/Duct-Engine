# Studio v3 — work list (2026-09-28, user asleep; deliver a finished prototype)

User focus: UI, interaction, product feel. Algorithms only need to be good enough.

1. [ ] Command registry (`src/commands/`): every action defined once, used by toolbox, right-click menu, main menus, keys
2. [ ] Right-click context menu (object + edit, per component mode). RMB click = menu, RMB drag = fly, RMB in a tool = cancel
3. [ ] Header like Blender: mode, components, orientation, pivot point, snap (+target), soft selection, shading (Wire/Solid/Material), X-ray, overlays menu
4. [ ] Selection stats move into the viewport HUD (Blender statistics overlay)
5. [ ] Origin is visible and editable: pivot marker, Origin menu (bottom / center / selection / world), Edit Pivot mode (Ctrl+.)
6. [ ] Arrange works visibly: Mirror (axis, flip/copy, op panel), Drop to surface below, Split loose parts (undo Join), Apply
7. [ ] Clip (C): drag a line, keep front/back/both, cap
8. [ ] Knife (K): drag a line across faces
9. [ ] Spin: selected edges around origin, angle/steps/axis
10. [ ] Sew: close the gap between two selected borders (also across objects)
11. [ ] Soft selection (proportional editing) for G/R/S, wheel = radius, circle shown
12. [ ] Terrain primitive + Sculpt brushes: Raise, Lower, Smooth, Flatten, Noise; inner/outer radius, strength; visible brush rings
13. [ ] UV: per-face mapping (world / face / fit), scale, offset, rotation; inspector UV panel with mini UV view; toolbox UV group
14. [ ] Save / Open (`.duct.json`), Save As, autosave + restore, Export OBJ, drag-drop a file onto the viewport
15. [ ] Vertex snapping target
16. [ ] Tests for all of the above, README, help overlay, screenshots reviewed

All items landed 2026-09-28. Tests: kernel 19, kernel2 19, kernel3 9, kernel4 5, prims 14, sculpt 7, io 6, accept 28, accept3 19.
Vertex snapping (Snap dropdown > Snap to Vertex): G snaps the grabbed point onto the nearest vertex of another object, with a blue target marker.

import { edgesOf } from "./mesh_data.js";

// The map is authoritative. `elements` is a derived active-object view for
// local topology algorithms and existing single-object fixtures, never a copy.
export function bindSelection(state) {
  const initial = state.elements || [];
  state.componentOrder ||= [];
  state.components ||=
    state.active && initial.length ? { [state.active]: initial } : {};
  Object.defineProperty(state, "elements", {
    enumerable: true,
    configurable: true,
    get() {
      return this.components[this.active] || [];
    },
    set(value) {
      if (this.active && value.length) this.components[this.active] = value;
      else delete this.components[this.active];
    },
  });
  return state;
}

export function elementsFor(state, objectId) {
  if (state.components) return state.components[objectId] || [];
  return objectId === state.active ? state.elements || [] : [];
}

export function componentGroups(state) {
  const ids = state.components ? Object.keys(state.components) : [state.active];
  return ids
    .map((id) => state.objects.find((o) => o.id === id))
    .filter((o) => o?.visible && elementsFor(state, o.id).length)
    .map((object) => ({ object, elements: elementsFor(state, object.id) }));
}

export function verticesFor(object, domain, elements) {
  if (domain === "vertex") return [...elements];
  const source = domain === "edge" ? edgesOf(object) : object.faces;
  return [...new Set(elements.flatMap((i) => source[i] || []))];
}

export function convertSelection(state, domain) {
  const converted = {};
  for (const { object, elements } of componentGroups(state)) {
    const vertices = new Set(verticesFor(object, state.domain, elements));
    let indices;
    if (domain === "vertex") indices = [...vertices];
    else if (domain === "edge" && state.domain === "face") {
      const keys = new Set(
        elements.flatMap((i) =>
          object.faces[i].map((a, j, f) =>
            [a, f[(j + 1) % f.length]].sort((a, b) => a - b).join(":"),
          ),
        ),
      );
      indices = edgesOf(object).flatMap(([a, b], i) =>
        keys.has([a, b].sort((a, b) => a - b).join(":")) ? [i] : [],
      );
    } else {
      const source = domain === "edge" ? edgesOf(object) : object.faces;
      const selectedEdges =
        state.domain === "edge"
          ? new Set(
              elements.map((i) =>
                edgesOf(object)
                  [i].slice()
                  .sort((a, b) => a - b)
                  .join(":"),
              ),
            )
          : null;
      indices = source.flatMap((face, i) =>
        face.every((v) => vertices.has(v)) &&
        (!selectedEdges ||
          face.every((a, j) =>
            selectedEdges.has(
              [a, face[(j + 1) % face.length]].sort((a, b) => a - b).join(":"),
            ),
          ))
          ? [i]
          : [],
      );
    }
    if (indices.length) converted[object.id] = indices;
  }
  state.components = converted;
  state.componentOrder = [];
  state.domain = domain;
}

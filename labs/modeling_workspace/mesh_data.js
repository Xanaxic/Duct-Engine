// Mesh data shared by document commands and geometry tools. Edges not used by
// polygons are explicit; polygon edges remain derived from their vertex loops.
export const edgeKey = (a, b) => a < b ? `${a}:${b}` : `${b}:${a}`;
export function edgesOf(object) {
  const edges = new Map();
  for (const face of object.faces)
    face.forEach((a, i) => {
      const b = face[(i + 1) % face.length];
      edges.set(edgeKey(a, b), [a, b].sort((x, y) => x - y));
    });
  for (const [a, b] of object.looseEdges || [])
    edges.set(edgeKey(a, b), [a, b].sort((x, y) => x - y));
  return [...edges.values()];
}

export function materialSlots(object) {
  return object.materials?.length ? object.materials :
    [{ id: `color:${object.color}`, name: 'Surface', color: object.color }];
}
export const faceMaterialIndex = (object, face) => object.faceMaterials?.[face] ?? 0;
export const faceMaterial = (object, face) => materialSlots(object)[faceMaterialIndex(object, face)];

// Face lineage also carries material and corner UV data when topology changes.
export function remapFaceAttributes(source, result, parents) {
  result.materials = structuredClone(materialSlots(source));
  result.faceMaterials = parents.map(i => faceMaterialIndex(source, i));
  if (source.faceUVs) result.faceUVs = result.faces.map((face, i) => {
    const original = source.faces[parents[i]], uv = source.faceUVs[parents[i]];
    if (!uv) return null;
    return face.map(vertex => {
      const point = result.vertices[vertex];
      const exact = original.findIndex(v => source.vertices[v].every((x, axis) => Math.abs(x - point[axis]) < 1e-10));
      if (exact >= 0) return [...uv[exact]];
      const a = source.vertices[original[0]];
      for (let j = 1; j < original.length - 1; j++) {
        const b = source.vertices[original[j]], c = source.vertices[original[j+1]];
        const u = b.map((x,k)=>x-a[k]), v = c.map((x,k)=>x-a[k]), w = point.map((x,k)=>x-a[k]);
        const dot = (x,y)=>x.reduce((sum,n,k)=>sum+n*y[k],0);
        const uu=dot(u,u), vv=dot(v,v), uvDot=dot(u,v), denominator=uu*vv-uvDot*uvDot;
        if (Math.abs(denominator)<1e-18) continue;
        const s=(dot(w,u)*vv-dot(w,v)*uvDot)/denominator;
        const t=(dot(w,v)*uu-dot(w,u)*uvDot)/denominator;
        if (s>=-1e-7 && t>=-1e-7 && s+t<=1+1e-7 || j===original.length-2)
          return uv[0].map((value,k)=>value+s*(uv[j][k]-value)+t*(uv[j+1][k]-value));
      }
      return [...uv[0]];
    });
  });
}

export function assignMaterial(object, material, selectedFaces = null) {
  if (!selectedFaces) {
    object.materials = [structuredClone(material)];
    object.faceMaterials = object.faces.map(() => 0);
    object.color = material.color;
    return;
  }
  const slots = structuredClone(materialSlots(object));
  let index = slots.findIndex(slot => slot.id === material.id);
  if (index < 0) { index = slots.length; slots.push(structuredClone(material)); }
  const selected = new Set(selectedFaces);
  object.faceMaterials = object.faces.map((_, i) => selected.has(i) ? index : faceMaterialIndex(object, i));
  object.materials = slots;
}

export function appendMesh(target, source, mapVertex = vertex => [...vertex], reflected = false) {
  target.materials ||= structuredClone(materialSlots(target));
  target.faceMaterials ||= target.faces.map(() => 0);
  target.looseEdges ||= [];
  if ((target.faceUVs || source.faceUVs) && !target.faceUVs)
    target.faceUVs = target.faces.map(() => null);
  const slots = materialSlots(source).map(material => {
    let index = target.materials.findIndex(slot => slot.id === material.id);
    if (index < 0) { index = target.materials.length; target.materials.push(structuredClone(material)); }
    return index;
  });
  const offset = target.vertices.length;
  target.vertices.push(...source.vertices.map(mapVertex));
  for (const [i, face] of source.faces.entries()) {
    const mapped = face.map(index => index + offset);
    target.faces.push(reflected ? mapped.reverse() : mapped);
    target.faceMaterials.push(slots[faceMaterialIndex(source, i)]);
    if (target.faceUVs) {
      const uv = structuredClone(source.faceUVs?.[i] ?? null);
      target.faceUVs.push(reflected && uv ? uv.reverse() : uv);
    }
  }
  target.looseEdges.push(...(source.looseEdges || []).map(edge => edge.map(i => i + offset)));
}

export function meshPart(object, faceIndices, vertexIndices = [], edges = []) {
  const used = [...new Set([...vertexIndices, ...faceIndices.flatMap(i => object.faces[i]), ...edges.flat()])];
  const remap = new Map(used.map((vertex, i) => [vertex, i]));
  const faces = faceIndices.map(i => object.faces[i].map(v => remap.get(v)));
  const faceEdges = new Set(faces.flatMap(face => face.map((a, i) => edgeKey(a, face[(i + 1) % face.length]))));
  const looseEdges = edges.map(edge => edge.map(v => remap.get(v)))
    .filter(([a, b]) => !faceEdges.has(edgeKey(a, b)));
  const slots = materialSlots(object), indices = [...new Set(faceIndices.map(i => faceMaterialIndex(object, i)))];
  const materials = indices.length ? indices.map(i => structuredClone(slots[i])) : [structuredClone(slots[0])];
  const result = {
    vertices: used.map(i => [...object.vertices[i]]), faces, looseEdges, materials,
    faceMaterials: faceIndices.map(i => indices.indexOf(faceMaterialIndex(object, i))),
    color: materials[0].color,
  };
  if (object.faceUVs) result.faceUVs = faceIndices.map(i => structuredClone(object.faceUVs[i]));
  return result;
}

export function looseParts(object) {
  const parent = object.vertices.map((_, i) => i);
  const root = vertex => {
    while (parent[vertex] !== vertex) {
      parent[vertex] = parent[parent[vertex]];
      vertex = parent[vertex];
    }
    return vertex;
  };
  const edges = edgesOf(object);
  for (const [a, b] of edges) parent[root(a)] = root(b);
  const groups = new Map();
  object.vertices.forEach((_, i) => {
    const key = root(i);
    if (!groups.has(key)) groups.set(key, { vertices: [], faces: [], edges: [] });
    groups.get(key).vertices.push(i);
  });
  object.faces.forEach((face, i) => groups.get(root(face[0])).faces.push(i));
  edges.forEach(edge => groups.get(root(edge[0])).edges.push(edge));
  return [...groups.values()];
}

export function materialParts(object) {
  const groups = new Map();
  object.faces.forEach((face, i) => {
    const material = faceMaterial(object, i);
    if (!groups.has(material.id)) groups.set(material.id, []);
    groups.get(material.id).push(i);
  });
  const parts = [...groups.values()].map(faces => meshPart(object, faces));
  const surfaceVertices = new Set(object.faces.flat());
  const looseVertices = object.vertices.flatMap((_, i) => surfaceVertices.has(i) ? [] : [i]);
  if (looseVertices.length || object.looseEdges?.length)
    parts.push(meshPart(object, [], looseVertices, object.looseEdges || []));
  return parts;
}

export function selectionParts(object, domain, elements) {
  const selected = new Set(elements), edges = edgesOf(object);
  let chosenFaces, chosenEdges, chosenVertices;
  if (domain === 'face') {
    chosenFaces = object.faces.flatMap((_, i) => selected.has(i) ? [i] : []);
    chosenVertices = new Set(chosenFaces.flatMap(i => object.faces[i]));
    chosenEdges = new Set(chosenFaces.flatMap(i => object.faces[i].map((a, j) =>
      edgeKey(a, object.faces[i][(j + 1) % object.faces[i].length]))));
  } else {
    chosenVertices = domain === 'vertex' ? selected :
      new Set(edges.flatMap((edge, i) => selected.has(i) ? edge : []));
    chosenEdges = new Set(edges.flatMap(([a, b], i) =>
      (domain === 'vertex' ? selected.has(a) && selected.has(b) : selected.has(i)) ? [edgeKey(a,b)] : []));
    chosenFaces = object.faces.flatMap((face, i) => face.every((a, j) =>
      domain === 'vertex' ? selected.has(a) : chosenEdges.has(edgeKey(a, face[(j+1)%face.length]))) ? [i] : []);
  }
  if (!chosenVertices.size) return [];
  const remainingFaces = object.faces.flatMap((face, i) => {
    const removed = domain === 'face' ? selected.has(i) : domain === 'vertex'
      ? face.some(v => selected.has(v))
      : face.some((a, j) => chosenEdges.has(edgeKey(a, face[(j+1)%face.length])));
    return removed ? [] : [i];
  });
  const remainingEdges = domain === 'face' ? (object.looseEdges || []) :
    edges.filter(([a, b]) => domain === 'vertex' ? !selected.has(a) && !selected.has(b) : !chosenEdges.has(edgeKey(a,b)));
  const remainingVertices = object.vertices.flatMap((_, i) => chosenVertices.has(i) ? [] : [i]);
  const remaining = meshPart(object, remainingFaces, remainingVertices, remainingEdges);
  const extracted = meshPart(object, chosenFaces, [...chosenVertices], edges.filter(([a,b]) => chosenEdges.has(edgeKey(a,b))));
  return remaining.vertices.length ? [remaining, extracted] : [];
}

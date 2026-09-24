import assert from "node:assert/strict";
import { editMesh, boundaryPaths, meshTopology } from "./mesh_operations.js";
import { edgesOf } from "./mesh_data.js";
import {
  ModelingDocument,
  extrudeMesh,
  loopCutPath,
  loopCutMesh,
} from "./document.js";
import { bevelMesh } from "./bevel.js";
import { OperationSession } from "./operation_session.js";
const make = (vertices, faces = [], looseEdges = []) => ({
  id: "mesh",
  name: "Fixture",
  visible: true,
  position: [0, 0, 0],
  rotation: [0, 0, 0],
  scale: [1, 1, 1],
  color: "#aaaaaa",
  vertices,
  faces,
  looseEdges,
});
const rings = (a = 4, b = 4) =>
  make(
    [...Array(a)]
      .map((_, i) => [
        Math.cos((i * 2 * Math.PI) / a),
        Math.sin((i * 2 * Math.PI) / a),
        0,
      ])
      .concat(
        [...Array(b)].map((_, i) => [
          Math.cos((i * 2 * Math.PI) / b),
          Math.sin((i * 2 * Math.PI) / b),
          2,
        ]),
      ),
    [],
    [...Array(a)]
      .map((_, i) => [i, (i + 1) % a])
      .concat([...Array(b)].map((_, i) => [a + i, a + ((i + 1) % b)])),
  );
let checks = 0;
const check = (name, fn) => {
  fn();
  checks++;
  console.log("PASS " + name);
};
const apply = (mesh, type, domain, elements, options = {}) => {
  const defaults = {
    bridge: {
      cuts: 0,
      connect: "pairs",
      reverse: false,
      twist: 0,
      curve: "linear",
      profile: 0,
      material: 0,
    },
    fill: { output: "polygon", material: 0 },
    gridFill: { span: 0, offset: 0, material: 0 },
    merge: {
      method: "center",
      threshold: 0.001,
      factor: 0.5,
      reverse: false,
      twist: 0,
    },
    dissolve: {
      planar: false,
      angle: 1,
      clean: true,
      preserveMaterial: true,
      preserveUV: true,
      material: 0,
    },
  };
  return editMesh(mesh, {
    type,
    domain,
    elements,
    ...defaults[type],
    ...options,
  });
};
const success = (r) => {
  assert.ok(!r.error, r.error);
  return r;
};
check("Equal loops bridge with cuts and retain boundary vertices", () => {
  const m = rings(),
    before = JSON.stringify(m),
    r = success(
      apply(
        m,
        "bridge",
        "edge",
        edgesOf(m).map((_, i) => i),
        { cuts: 2 },
      ),
    );
  assert.equal(r.object.faces.length, 12);
  assert.equal(JSON.stringify(m), before);
  assert.deepEqual(r.object.vertices.slice(0, 8), m.vertices);
  assert.ok(meshTopology(r.object).uses.every((u) => u.length <= 2));
});
check("Unequal loops resample without T junctions", () => {
  const m = rings(4, 7),
    r = success(
      apply(
        m,
        "bridge",
        "edge",
        edgesOf(m).map((_, i) => i),
        { cuts: 1 },
      ),
    );
  assert.ok(r.object.faces.length >= 14);
  assert.ok(r.object.faces.every((f) => f.length === 4));
});
check("Open edges bridge into a quad", () => {
  const m = make(
    [
      [0, 0, 0],
      [1, 0, 0],
      [0, 1, 0],
      [1, 1, 0],
    ],
    [],
    [
      [0, 1],
      [2, 3],
    ],
  );
  assert.equal(
    success(apply(m, "bridge", "edge", [0, 1])).object.faces.length,
    1,
  );
});
check("Coincident boundaries do not create invisible zero-area faces", () => {
  const m = rings();
  m.vertices.slice(4).forEach((v) => (v[2] = 0));
  assert.match(
    apply(
      m,
      "bridge",
      "edge",
      edgesOf(m).map((_, i) => i),
    ).error,
    /coincide/,
  );
});
check("Branching boundary is rejected atomically", () => {
  const m = make(
    [
      [0, 0, 0],
      [1, 0, 0],
      [0, 1, 0],
      [-1, 0, 0],
    ],
    [],
    [
      [0, 1],
      [0, 2],
      [0, 3],
    ],
  );
  assert.match(apply(m, "fill", "edge", [0, 1, 2]).error, /branches/);
});
check("Concave loop fills as a polygon", () => {
  const m = make(
    [
      [0, 0, 0],
      [3, 0, 0],
      [1, 1, 0],
      [3, 3, 0],
      [0, 3, 0],
    ],
    [],
    [
      [0, 1],
      [1, 2],
      [2, 3],
      [3, 4],
      [4, 0],
    ],
  );
  assert.equal(
    success(apply(m, "fill", "edge", [0, 1, 2, 3, 4])).object.faces[0].length,
    5,
  );
});
check("Fill preserves a nested hole", () => {
  const m = make(
    [
      [-2, -2, 0],
      [2, -2, 0],
      [2, 2, 0],
      [-2, 2, 0],
      [-1, -1, 0],
      [1, -1, 0],
      [1, 1, 0],
      [-1, 1, 0],
    ],
    [],
    [
      [0, 1],
      [1, 2],
      [2, 3],
      [3, 0],
      [4, 5],
      [5, 6],
      [6, 7],
      [7, 4],
    ],
  );
  const r = success(
    apply(
      m,
      "fill",
      "edge",
      edgesOf(m).map((_, i) => i),
    ),
  );
  assert.equal(r.object.faces.length, 8);
  let area = 0;
  for (const f of r.object.faces) {
    const [a, b, c] = f.map((i) => r.object.vertices[i]);
    area +=
      Math.abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) /
      2;
  }
  assert.equal(area, 12);
});
check("Nonplanar fill triangulates", () => {
  const m = rings();
  m.looseEdges = m.looseEdges.slice(0, 4);
  m.vertices[0][2] = 1;
  assert.equal(
    success(apply(m, "fill", "edge", [0, 1, 2, 3])).object.faces.length,
    2,
  );
});
check("Grid fill exposes span and keeps boundary", () => {
  const m = rings(8, 8);
  m.looseEdges = m.looseEdges.slice(0, 8);
  const r = success(
    apply(
      m,
      "gridFill",
      "edge",
      edgesOf(m).map((_, i) => i),
    ),
  );
  assert.equal(r.object.faces.length, 4);
  assert.ok(r.object.faces.every((f) => f.length === 4));
});
check("Merge at last honors explicit order", () => {
  const m = make(
      [
        [0, 0, 0],
        [2, 0, 0],
        [3, 0, 0],
      ],
      [],
      [
        [0, 1],
        [1, 2],
      ],
    ),
    r = success(
      apply(m, "merge", "vertex", [0, 1], { method: "last", order: [0, 1] }),
    );
  assert.deepEqual(r.object.vertices[0], [2, 0, 0]);
  assert.equal(r.object.vertices.length, 2);
});
check("Unordered selection cannot invent an active target", () => {
  const m = rings();
  assert.match(
    apply(m, "merge", "vertex", [0, 1], { method: "last" }).error,
    /ordered target/,
  );
});
check("Distance welding uses world units and leaves unselected points", () => {
  const m = make([
    [0, 0, 0],
    [0.01, 0, 0],
    [0.011, 0, 0],
  ]);
  m.scale = [100, 1, 1];
  assert.equal(
    success(
      apply(m, "merge", "vertex", [0, 1], {
        method: "distance",
        threshold: 0.1,
      }),
    ).object.vertices.length,
    3,
  );
  assert.equal(
    success(
      apply(m, "merge", "vertex", [0, 1], { method: "distance", threshold: 2 }),
    ).object.vertices.length,
    2,
  );
});
check("Seam welding keeps a whole loop instead of collapsing it", () => {
  const m = rings(4, 7);
  m.vertices.slice(4).forEach((v) => (v[2] = 0.1));
  const r = success(
    apply(
      m,
      "merge",
      "edge",
      edgesOf(m).map((_, i) => i),
      { method: "seams" },
    ),
  );
  assert.ok(r.object.vertices.length >= 7);
  assert.equal(
    boundaryPaths(
      r.object,
      edgesOf(r.object).map((_, i) => i),
    ).length,
    1,
  );
});
const strip = () =>
  make(
    [
      [0, 0, 0],
      [1, 0, 0],
      [2, 0, 0],
      [0, 1, 0],
      [1, 1, 0],
      [2, 1, 0],
    ],
    [
      [0, 1, 4, 3],
      [1, 2, 5, 4],
    ],
  );
check("Dissolve removes shared edge and collinear vertices", () => {
  const m = strip(),
    r = success(apply(m, "dissolve", "face", [0, 1]));
  assert.equal(r.object.faces.length, 1);
  assert.equal(r.object.vertices.length, 4);
});
check("Dissolve keeps material boundaries", () => {
  const m = strip();
  m.materials = [
    { id: "a", name: "A", color: "#aaa" },
    { id: "b", name: "B", color: "#bbb" },
  ];
  m.faceMaterials = [0, 1];
  assert.equal(
    success(apply(m, "dissolve", "face", [0, 1])).object.faces.length,
    2,
  );
  const r = success(
    apply(m, "dissolve", "face", [0, 1], {
      preserveMaterial: false,
      material: 1,
    }),
  );
  assert.equal(r.object.faces.length, 1);
  assert.equal(r.object.faceMaterials[0], 1);
});
check("Dissolve keeps UV seams", () => {
  const m = strip();
  m.faceUVs = [
    [
      [0, 0],
      [1, 0],
      [1, 1],
      [0, 1],
    ],
    [
      [0, 0],
      [1, 0],
      [1, 1],
      [0, 1],
    ],
  ];
  assert.equal(
    success(apply(m, "dissolve", "face", [0, 1])).object.faces.length,
    2,
  );
});
check(
  "Session previews, revises, cancels and restores one history step",
  () => {
    const m = rings(),
      doc = new ModelingDocument();
    doc.state = {
      objects: [m],
      active: m.id,
      selection: [m.id],
      mode: "modeling",
      domain: "edge",
      elements: edgesOf(m).map((_, i) => i),
    };
    const source = doc.snapshot(),
      session = new OperationSession(doc);
    session.arm("bridge");
    assert.ok(session.begin("bridge"));
    assert.ok(session.preview({ cuts: 1 }), session.error);
    session.commit();
    assert.equal(doc.past.length, 1);
    const committed = doc.snapshot();
    assert.ok(session.changeParameter("cuts", 3, true));
    session.cancel();
    assert.deepEqual(doc.snapshot(), committed);
    assert.ok(session.changeParameter("cuts", 2, true));
    session.commit();
    assert.equal(doc.past.length, 1);
    doc.undo();
    assert.deepEqual(doc.state.objects, source.objects);
    doc.redo();
    assert.equal(doc.active.faces.length, 12);
  },
);

check(
  "Multiple unequal loops connect sequentially without stale boundary indices",
  () => {
    const m = rings(4, 6),
      offset = m.vertices.length,
      n = 8;
    m.vertices.push(
      ...Array.from({ length: n }, (_, i) => [
        Math.cos((i * 2 * Math.PI) / n),
        Math.sin((i * 2 * Math.PI) / n),
        4,
      ]),
    );
    m.looseEdges.push(
      ...Array.from({ length: n }, (_, i) => [
        offset + i,
        offset + ((i + 1) % n),
      ]),
    );
    const r = success(
      apply(
        m,
        "bridge",
        "edge",
        edgesOf(m).map((_, i) => i),
        { connect: "sequence" },
      ),
    );
    assert.ok(meshTopology(r.object).uses.every((u) => u.length <= 2));
    assert.equal(
      boundaryPaths(
        r.object,
        meshTopology(r.object).uses.flatMap((u, i) =>
          u.length === 1 ? [i] : [],
        ),
      ).length,
      2,
    );
  },
);
check(
  "Point dissolve removes a valence-two wire point without touching another wire",
  () => {
    const m = make(
      [
        [0, 0, 0],
        [1, 0, 0],
        [2, 0, 0],
        [0, 2, 0],
        [1, 2, 0],
        [2, 2, 0],
      ],
      [],
      [
        [0, 1],
        [1, 2],
        [3, 4],
        [4, 5],
      ],
    );
    const r = success(apply(m, "dissolve", "vertex", [1]));
    assert.equal(r.object.vertices.length, 5);
    assert.equal(r.object.looseEdges.length, 3);
  },
);
check("No-op dissolve does not create an undo entry", () => {
  const m = strip(),
    doc = new ModelingDocument();
  doc.state = {
    objects: [m],
    active: m.id,
    selection: [m.id],
    mode: "modeling",
    domain: "edge",
    elements: [0],
  };
  const session = new OperationSession(doc);
  session.arm("dissolve");
  assert.ok(session.begin("dissolve"));
  assert.ok(session.preview({}));
  session.commit();
  assert.equal(doc.past.length, 0);
});
check(
  "Mirrored scaled bridge retains transform and original UV boundaries",
  () => {
    const m = rings();
    m.scale = [-2, 3, 0.5];
    m.rotation = [10, 20, 30];
    m.faceUVs = [];
    const r = success(
      apply(
        m,
        "bridge",
        "edge",
        edgesOf(m).map((_, i) => i),
        { cuts: 2 },
      ),
    );
    assert.deepEqual(r.object.scale, m.scale);
    assert.deepEqual(r.object.rotation, m.rotation);
    assert.equal(r.object.faceUVs.length, r.object.faces.length);
    assert.ok(
      r.object.faceUVs.every((uv, i) => uv.length === r.object.faces[i].length),
    );
  },
);
check(
  "Arch scaffold bridges feet, fills concave ends and stays manifold",
  () => {
    const n = 8,
      section = [
        [-2, 0],
        [2, 0],
        [2, 3],
        [-2, 3],
        ...Array.from({ length: n + 1 }, (_, i) => [
          1.5 * Math.cos(Math.PI - (i * Math.PI) / n),
          1.5 * Math.sin(Math.PI - (i * Math.PI) / n),
        ]),
      ];
    const count = section.length,
      vertices = section
        .flatMap(([x, z]) => [[x, -0.5, z]])
        .concat(section.map(([x, z]) => [x, 0.5, z]));
    const wall = (a, b) => [a, b, b + count, a + count];
    const m = make(vertices, [
      wall(0, 3),
      wall(3, 2),
      wall(2, 1),
      ...Array.from({ length: n }, (_, i) => wall(5 + i, 4 + i)),
    ]);
    let t = meshTopology(m),
      left = [t.byKey.get("0:" + count), t.byKey.get("4:" + (4 + count))];
    let r = success(apply(m, "bridge", "edge", left));
    t = meshTopology(r.object);
    const right = [
      t.byKey.get("1:" + (1 + count)),
      t.byKey.get(4 + n + ":" + (4 + n + count)),
    ];
    r = success(apply(r.object, "bridge", "edge", right));
    t = meshTopology(r.object);
    const boundary = t.uses.flatMap((u, i) => (u.length === 1 ? [i] : []));
    assert.equal(boundaryPaths(r.object, boundary).length, 2);
    r = success(apply(r.object, "fill", "edge", boundary));
    t = meshTopology(r.object);
    assert.ok(t.uses.every((u) => u.length === 2));
    assert.ok(t.uses.every(([a, b]) => a.a === b.b && a.b === b.a));
    assert.ok(r.object.faces.some((f) => f.length > 8));
  },
);
check("Fill rejects crossing boundary regions without changing input", () => {
  const m = make(
    [
      [0, 0, 0],
      [2, 0, 0],
      [2, 2, 0],
      [0, 2, 0],
      [1, -1, 0],
      [3, -1, 0],
      [3, 1, 0],
      [1, 1, 0],
    ],
    [],
    [
      [0, 1],
      [1, 2],
      [2, 3],
      [3, 0],
      [4, 5],
      [5, 6],
      [6, 7],
      [7, 4],
    ],
  );
  const before = JSON.stringify(m);
  assert.ok(
    apply(
      m,
      "fill",
      "edge",
      edgesOf(m).map((_, i) => i),
    ).error,
  );
  assert.equal(JSON.stringify(m), before);
});
check(
  "Unequal bridge splits adjacent faces and interpolates their UV corners",
  () => {
    const m = rings(4, 7),
      boundary = [...m.looseEdges];
    m.faces = boundary.map(([a, b], i) => {
      const v = m.vertices.length,
        p = m.vertices[a],
        q = m.vertices[b];
      m.vertices.push([
        (p[0] + q[0]) / 2,
        (p[1] + q[1]) / 2,
        p[2] + (i < 4 ? -1 : 1),
      ]);
      return i < 4 ? [b, a, v] : [a, b, v];
    });
    m.looseEdges = [];
    m.faceUVs = m.faces.map((f) => f.map((v) => m.vertices[v].slice(0, 2)));
    const before = JSON.stringify(m),
      t = meshTopology(m);
    const selected = boundary.map(([a, b]) =>
      t.byKey.get([a, b].sort((x, y) => x - y).join(":")),
    );
    const r = success(apply(m, "bridge", "edge", selected));
    assert.equal(JSON.stringify(m), before);
    assert.ok(
      r.object.faces.slice(0, boundary.length).some((f) => f.length > 3),
    );
    r.object.faces.slice(0, boundary.length).forEach((f, i) =>
      f.forEach((v, j) => {
        const uv = r.object.faceUVs[i][j];
        assert.ok(
          uv.every((x, k) => Math.abs(x - r.object.vertices[v][k]) < 1e-7),
        );
      }),
    );
    assert.ok(meshTopology(r.object).uses.every((u) => u.length <= 2));
  },
);
check(
  "Bridge and fill produce geometry usable by extrude, bevel and loop cut",
  () => {
    const source = rings();
    let r = success(
      apply(
        source,
        "bridge",
        "edge",
        edgesOf(source).map((_, i) => i),
      ),
    );
    const topology = meshTopology(r.object);
    r = success(
      apply(
        r.object,
        "fill",
        "edge",
        topology.uses.flatMap((u, i) => (u.length === 1 ? [i] : [])),
      ),
    );
    const filled = r.object,
      face = r.elements[0];
    const extruded = success(extrudeMesh(filled, [face], 0.25));
    assert.ok(meshTopology(extruded.object).uses.every((u) => u.length === 2));
    const bevel = success(bevelMesh(filled, [0], 0.05, 2));
    assert.ok(meshTopology(bevel.object).uses.every((u) => u.length === 2));
    const seed = edgesOf(filled).findIndex(
      ([a, b]) => Math.abs(filled.vertices[a][2] - filled.vertices[b][2]) > 1,
    );
    const path = loopCutPath(filled, seed);
    assert.ok(path && !path.error);
    const cut = success(loopCutMesh(filled, path, 0.5, 2));
    assert.ok(meshTopology(cut.object).uses.every((u) => u.length === 2));
  },
);
console.log(`${checks} mesh operation checks passed`);

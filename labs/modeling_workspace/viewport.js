import { elementsFor } from "./component_selection.js";
import * as THREE from "three";
import { OrbitControls } from "./vendor/OrbitControls.js";
import { faceMaterial } from "./mesh_data.js";
import {
  edgesOf,
  box,
  plane,
  cylinder,
  topologySelection,
  loopCutPath,
  loopCutFactorRange,
  loopCutPositions,
  extrusionRegion,
  extrusionStyleForSelection,
  objectMatrix,
  orientation,
  worldPoint,
} from "./document.js";

const axisVectors = [
  new THREE.Vector3(1, 0, 0),
  new THREE.Vector3(0, 1, 0),
  new THREE.Vector3(0, 0, 1),
];
const axisColors = ["#e77e7c", "#91c793", "#77b4fa"];
const vector = (values) => new THREE.Vector3(...values);

export function geometryFor(
  object,
  faceIndices = object.faces.map((_, i) => i),
) {
  const positions = [];
  const colors = [],
    uvs = [];
  const faceMap = [];
  for (const index of faceIndices) {
    const face = object.faces[index];
    const normal = new THREE.Vector3();
    for (let i = 0; i < face.length; i++) {
      const a = object.vertices[face[i]];
      const b = object.vertices[face[(i + 1) % face.length]];
      normal.x += (a[1] - b[1]) * (a[2] + b[2]);
      normal.y += (a[2] - b[2]) * (a[0] + b[0]);
      normal.z += (a[0] - b[0]) * (a[1] + b[1]);
    }
    const drop = [normal.x, normal.y, normal.z]
      .map(Math.abs)
      .indexOf(
        Math.max(Math.abs(normal.x), Math.abs(normal.y), Math.abs(normal.z)),
      );
    const contour = face.map((v) => {
      const p = object.vertices[v];
      return new THREE.Vector2(p[(drop + 1) % 3], p[(drop + 2) % 3]);
    });
    const triangles = THREE.ShapeUtils.triangulateShape(contour, []);
    for (const triangle of triangles) {
      // ShapeUtils chooses polygon winding; restore the source face winding.
      const [a, b, c] = triangle.map((i) => face[i]);
      const cross = vector(object.vertices[b])
        .sub(vector(object.vertices[a]))
        .cross(vector(object.vertices[c]).sub(vector(object.vertices[a])));
      const oriented = cross.dot(normal) < 0 ? [a, c, b] : [a, b, c];
      const color = new THREE.Color(faceMaterial(object, index).color);
      for (const v of oriented) {
        positions.push(...object.vertices[v]);
        colors.push(color.r, color.g, color.b);
        uvs.push(...(object.faceUVs?.[index]?.[face.indexOf(v)] || [0, 0]));
      }
      faceMap.push(index);
    }
  }
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute(
    "position",
    new THREE.Float32BufferAttribute(positions, 3),
  );
  geometry.computeVertexNormals();
  geometry.setAttribute("color", new THREE.Float32BufferAttribute(colors, 3));
  geometry.setAttribute("uv", new THREE.Float32BufferAttribute(uvs, 2));
  geometry.userData.faceMap = faceMap;
  return geometry;
}

function lineGeometry(object, edges) {
  return new THREE.BufferGeometry().setFromPoints(
    edges.flatMap((edge) => edge.map((i) => vector(object.vertices[i]))),
  );
}

function disposeGroup(group) {
  for (const child of [...group.children]) {
    child.geometry?.dispose();
    if (Array.isArray(child.material))
      child.material.forEach((m) => m.dispose());
    else child.material?.dispose();
    group.remove(child);
  }
}

function segmentDistance(point, a, b) {
  const dx = b.x - a.x,
    dy = b.y - a.y;
  const t = Math.max(
    0,
    Math.min(
      1,
      ((point.x - a.x) * dx + (point.y - a.y) * dy) / (dx * dx + dy * dy || 1),
    ),
  );
  return Math.hypot(point.x - a.x - t * dx, point.y - a.y - t * dy);
}

export class ModelingViewport {
  constructor(element, document, operations, callbacks) {
    this.element = element;
    this.document = document;
    this.callbacks = callbacks;
    this.operations = operations;
    this.tool = "move";
    this.editOrigins = false;
    this.xray = false;
    this.showEdges = true;
    this.showGrid = true;
    this.snap = false;
    this.orthographic = false;
    this.hover = null;
    this.hoverAxis = null;
    this.gesture = null;
    this.bevelModal = null;
    this.rightPress = null;
    this.pointer = { x: 0, y: 0 };
    this.pointerInside = false;
    this.creationSize = [2, 2, 2];
    this.creationSegments = 16;
    this.primitive = "box";
    this.selectionAction = null;
    this.selectionPreview = [];
    this.lastPickedEdge = null;
    this.loopCutHover = null;
    this.cutPositionPinned = false;
    this.creationSnap = true;
    this.ghostPosition = null;
    this.focusSession = null;
    this.flight = null;
    this.flyKeys = new Set();
    this.flySpeed = 5;
    this.lastFrameTime = performance.now();
    this.scene = new THREE.Scene();
    this.scene.background = new THREE.Color("#38424a");
    this.scene.fog = new THREE.Fog("#38424a", 18, 55);
    this.camera = new THREE.PerspectiveCamera(39, 1, 0.05, 160);
    this.camera.up.set(0, 0, 1);
    this.renderer = new THREE.WebGLRenderer({
      canvas: element.querySelector("#scene-canvas"),
      antialias: true,
      alpha: false,
    });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.renderer.shadowMap.enabled = true;
    this.renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    this.renderer.outputColorSpace = THREE.SRGBColorSpace;
    this.renderer.toneMapping = THREE.ACESFilmicToneMapping;
    this.renderer.toneMappingExposure = 1.05;
    this.canvas = this.renderer.domElement;
    this.overlay = element.querySelector("#overlay-canvas");
    this.ctx = this.overlay.getContext("2d");
    this.controls = this.makeControls(new THREE.Vector3(-0.55, 0.45, 1));
    this.home();
    const sky = new THREE.HemisphereLight("#dae7f4", "#626361", 1.75);
    sky.position.set(0, 0, 20);
    this.scene.add(sky);
    const sun = new THREE.DirectionalLight("#fff2dc", 2.65);
    sun.position.set(-5, -6, 12);
    sun.castShadow = true;
    sun.shadow.mapSize.set(2048, 2048);
    Object.assign(sun.shadow.camera, {
      left: -14,
      right: 14,
      top: 14,
      bottom: -14,
      near: 0.1,
      far: 40,
    });
    sun.shadow.bias = -0.0004;
    sun.shadow.normalBias = 0.018;
    sun.shadow.radius = 4;
    this.scene.add(sun);
    const fill = new THREE.DirectionalLight("#aac9e9", 0.7);
    fill.position.set(6, 3, 5);
    this.scene.add(fill);
    const floor = new THREE.Mesh(
      new THREE.PlaneGeometry(160, 160),
      new THREE.MeshStandardMaterial({ color: "#48525a", roughness: 1 }),
    );
    floor.position.z = -0.022;
    floor.receiveShadow = true;
    this.scene.add(floor);
    this.grid = new THREE.GridHelper(100, 200, "#7b8992", "#7b8992");
    this.grid.rotation.x = Math.PI / 2;
    this.grid.position.z = -0.012;
    this.grid.material.transparent = true;
    this.grid.material.opacity = 0.13;
    this.scene.add(this.grid);
    this.meshGroup = new THREE.Group();
    this.feedbackGroup = new THREE.Group();
    this.ghostGroup = new THREE.Group();
    this.scene.add(this.meshGroup, this.feedbackGroup, this.ghostGroup);
    this.raycaster = new THREE.Raycaster();
    this.meshes = [];
    this.document.addEventListener("change", () => this.sync());
    this.bindEvents();
    this.sync();
    new ResizeObserver(() => this.resize()).observe(element);
    this.resize();
    this.renderer.setAnimationLoop(() => {
      const now = performance.now();
      this.updateFlight(Math.min((now - this.lastFrameTime) / 1000, 0.05));
      this.lastFrameTime = now;
      this.controls.update();
      this.renderer.render(this.scene, this.camera);
      this.drawOverlay();
    });
  }

  makeControls(target) {
    const controls = new OrbitControls(this.camera, this.canvas);
    controls.target.copy(target);
    controls.mouseButtons = {
      LEFT: null,
      MIDDLE: this.focusSession ? THREE.MOUSE.ROTATE : THREE.MOUSE.PAN,
      RIGHT: this.focusSession ? THREE.MOUSE.PAN : null,
    };
    controls.touches = { ONE: THREE.TOUCH.ROTATE, TWO: THREE.TOUCH.DOLLY_PAN };
    controls.enableDamping = false;
    controls.dampingFactor = 0.15;
    controls.minDistance = 0.7;
    controls.maxDistance = 75;
    controls.maxPolarAngle = Math.PI * 0.995;
    controls.addEventListener("start", () => {
      this.hover = null;
      this.feedback();
    });
    return controls;
  }

  home() {
    if (this.focusSession) return this.frame();
    this.camera.position.set(7.5, -10.5, 7.9);
    this.controls.target.set(-0.6, 0.45, 1.35);
    this.controls.update();
  }

  resize() {
    this.width = this.element.clientWidth;
    this.height = this.element.clientHeight;
    if (!this.width || !this.height) return;
    this.renderer.setSize(this.width, this.height, false);
    this.overlay.width = this.width * devicePixelRatio;
    this.overlay.height = this.height * devicePixelRatio;
    if (this.orthographic) {
      const half = (this.camera.top - this.camera.bottom) / 2;
      this.camera.left = (-half * this.width) / this.height;
      this.camera.right = (half * this.width) / this.height;
    } else this.camera.aspect = this.width / this.height;
    this.camera.updateProjectionMatrix();
  }

  toggleProjection() {
    this.cancel();
    const target = this.controls.target.clone();
    const position = this.camera.position.clone();
    const distance = position.distanceTo(target);
    this.controls.dispose();
    this.orthographic = !this.orthographic;
    if (this.orthographic) {
      const half = distance * Math.tan(THREE.MathUtils.degToRad(39 / 2));
      this.camera = new THREE.OrthographicCamera(
        (-half * this.width) / this.height,
        (half * this.width) / this.height,
        half,
        -half,
        0.05,
        160,
      );
    } else
      this.camera = new THREE.PerspectiveCamera(
        39,
        this.width / this.height,
        0.05,
        160,
      );
    this.camera.up.set(0, 0, 1);
    this.camera.position.copy(position);
    this.controls = this.makeControls(target);
    this.controls.update();
    this.camera.updateMatrixWorld(true);
  }

  project(point) {
    const p = point.clone().project(this.camera);
    return {
      x: ((p.x + 1) * this.width) / 2,
      y: ((1 - p.y) * this.height) / 2,
      z: p.z,
    };
  }
  worldVertex(object, index) {
    return worldPoint(object, object.vertices[index]);
  }
  applyObjectTransform(node, object) {
    node.position.fromArray(object.position);
    node.quaternion.copy(orientation(object));
    node.scale.fromArray(object.scale);
  }
  objectVisible(object) {
    return (
      object.visible &&
      (!this.focusSession || this.focusSession.ids.includes(object.id))
    );
  }
  rayAt(point) {
    this.raycaster.setFromCamera(
      { x: (point.x / this.width) * 2 - 1, y: 1 - (point.y / this.height) * 2 },
      this.camera,
    );
    return this.raycaster;
  }
  get xrayEnabled() {
    return this.document.state.mode === "modeling" && this.xray;
  }

  isVisible(point) {
    if (this.xrayEnabled) return true;
    const ray = this.rayAt(this.project(point));
    const hits = ray.intersectObjects(this.meshes);
    return (
      !hits.length ||
      hits[0].distance >= ray.ray.origin.distanceTo(point) - 0.035
    );
  }

  sync() {
    disposeGroup(this.meshGroup);
    this.meshes = [];
    const { state } = this.document;
    if (this.selectionAction && state.mode !== "modeling") {
      this.selectionAction = null;
      this.selectionPreview = [];
    }
    if (
      this.focusSession &&
      ((state.active && !this.focusSession.ids.includes(state.active)) ||
        !state.objects.some((o) => this.objectVisible(o)))
    )
      this.exitFocus();
    this.grid.visible = state.mode === "object" || this.showGrid;
    for (const object of state.objects) {
      if (!this.objectVisible(object)) continue;
      const material = new THREE.MeshStandardMaterial({
        color: "#ffffff",
        vertexColors: true,
        roughness: 0.9,
        metalness: 0.02,
        side: THREE.DoubleSide,
        transparent: this.xrayEnabled,
        opacity: this.xrayEnabled ? 0.27 : 1,
        depthWrite: !this.xrayEnabled,
        polygonOffset: true,
        polygonOffsetFactor: 1,
        polygonOffsetUnits: 1,
      });
      const mesh = new THREE.Mesh(geometryFor(object), material);
      this.applyObjectTransform(mesh, object);
      mesh.castShadow = !this.xrayEnabled;
      mesh.receiveShadow = true;
      mesh.userData.id = object.id;
      this.meshes.push(mesh);
      this.meshGroup.add(mesh);
      const selected = state.selection.includes(object.id);
      const color =
        selected && state.mode === "object"
          ? "#eca650"
          : selected
            ? "#87969e"
            : "#353f45";
      const used = new Set(edgesOf(object).flat());
      const isolated = object.vertices.filter((_, i) => !used.has(i));
      if (isolated.length) {
        const points = new THREE.Points(
          new THREE.BufferGeometry().setFromPoints(isolated.map(vector)),
          new THREE.PointsMaterial({
            color: selected ? "#eca650" : "#b4c1ca",
            size: 6,
            sizeAttenuation: false,
          }),
        );
        this.applyObjectTransform(points, object);
        this.meshGroup.add(points);
      }
      const visibleEdges =
        state.mode === "object"
          ? selected
            ? edgesOf(object)
            : object.looseEdges || []
          : this.showEdges
            ? edgesOf(object)
            : object.looseEdges || [];
      if (!visibleEdges.length) continue;
      const edges = new THREE.LineSegments(
        lineGeometry(object, visibleEdges),
        new THREE.LineBasicMaterial({
          color: !selected && !object.faces.length ? "#aabac4" : color,
          transparent: true,
          opacity: selected || !object.faces.length ? 0.9 : 0.35,
          depthTest: !this.xrayEnabled,
        }),
      );
      this.applyObjectTransform(edges, object);
      this.meshGroup.add(edges);
    }
    this.scene.updateMatrixWorld(true);
    this.feedback();
  }

  feedback() {
    if (!this.feedbackGroup) return;
    disposeGroup(this.feedbackGroup);
    const { state, active } = this.document;
    if (!active || !this.objectVisible(active)) return;
    const highlightFaces = (object, indices, color, opacity) => {
      if (!indices.length) return;
      const mesh = new THREE.Mesh(
        geometryFor(object, indices),
        new THREE.MeshBasicMaterial({
          color,
          opacity,
          transparent: true,
          side: THREE.DoubleSide,
          depthWrite: false,
          polygonOffset: true,
          polygonOffsetFactor: -2,
          polygonOffsetUnits: -2,
          depthTest: !this.xrayEnabled,
        }),
      );
      this.applyObjectTransform(mesh, object);
      this.feedbackGroup.add(mesh);
      const lines = indices.flatMap((i) =>
        object.faces[i].map((v, j, face) => [v, face[(j + 1) % face.length]]),
      );
      this.highlightEdges(object, lines, color);
    };
    if (state.mode === "modeling") {
      for (const object of state.objects.filter((o) => this.objectVisible(o))) {
        const elements = elementsFor(state, object.id);
        const hover = this.hover?.objectId === object.id ? this.hover : null;
        if (state.domain === "face") {
          highlightFaces(object, elements, "#ffa83f", 0.3);
          if (hover?.domain === "face" && !elements.includes(hover.index))
            highlightFaces(object, [hover.index], "#e1ecf2", 0.13);
          if (
            object.id === (this.selectionPreviewObjectId || active.id) &&
            this.selectionPreview.length
          )
            highlightFaces(object, this.selectionPreview, "#f4e4c7", 0.23);
        } else if (state.domain === "edge") {
          const edges = edgesOf(object);
          this.highlightEdges(
            object,
            elements.map((i) => edges[i]).filter(Boolean),
            "#ffb054",
          );
          if (hover?.domain === "edge")
            this.highlightEdges(object, [edges[hover.index]], "#f4e4c7");
        }
      }
    } else if (this.hover?.id && !state.selection.includes(this.hover.id)) {
      const object = state.objects.find((o) => o.id === this.hover.id);
      if (object) this.highlightEdges(object, edgesOf(object), "#cfdee8");
    }
  }

  highlightEdges(object, edges, color) {
    if (!edges.length) return;
    const lines = new THREE.LineSegments(
      lineGeometry(object, edges),
      new THREE.LineBasicMaterial({
        color,
        depthTest: !this.xrayEnabled,
        transparent: true,
        opacity: 0.95,
      }),
    );
    this.applyObjectTransform(lines, object);
    lines.renderOrder = 2;
    this.feedbackGroup.add(lines);
  }

  pick(point, domain = this.document.state.domain) {
    const { state, active } = this.document;
    const hits = this.rayAt(point).intersectObjects(this.meshes);
    const objectHit =
      this.pickLooseObject(point) ||
      (hits.length ? { id: hits[0].object.userData.id } : null);
    if (state.mode === "object") return objectHit;
    if (domain === "face") {
      const hit = hits.find((h) =>
        this.objectVisible(
          state.objects.find((o) => o.id === h.object.userData.id),
        ),
      );
      return hit
        ? {
            objectId: hit.object.userData.id,
            domain: "face",
            index: hit.object.geometry.userData.faceMap[hit.faceIndex],
          }
        : null;
    }
    let best = null,
      closest = domain === "vertex" ? 12 : 9;
    for (const object of state.objects.filter((o) => this.objectVisible(o))) {
      const candidates =
        domain === "vertex"
          ? object.vertices.map((_, i) => [i])
          : edgesOf(object);
      candidates.forEach((indices, index) => {
        const world = indices.map((i) => this.worldVertex(object, i));
        const center = world
          .reduce((a, b) => a.add(b), new THREE.Vector3())
          .divideScalar(world.length);
        if (!this.isVisible(center)) return;
        const projected = world.map((v) => this.project(v));
        const distance =
          indices.length === 1
            ? Math.hypot(point.x - projected[0].x, point.y - projected[0].y)
            : segmentDistance(point, ...projected);
        if (distance < closest) {
          closest = distance;
          const surface = hits.find(
            (hit) => hit.object.userData.id === object.id,
          );
          best = {
            objectId: object.id,
            domain,
            index,
            faceIndex:
              surface?.object.geometry.userData.faceMap[surface.faceIndex] ??
              null,
          };
        }
      });
    }
    if (best) return best;
    return objectHit && objectHit.id !== active.id
      ? { ...objectHit, activate: true }
      : null;
  }

  selectRectangle(start, end, additive) {
    this.callbacks.selectionChanged();
    const state = this.document.state;
    const inside = (world) => {
      const p = this.project(world);
      return (
        p.z >= -1 &&
        p.z <= 1 &&
        p.x >= Math.min(start.x, end.x) &&
        p.x <= Math.max(start.x, end.x) &&
        p.y >= Math.min(start.y, end.y) &&
        p.y <= Math.max(start.y, end.y) &&
        this.isVisible(world)
      );
    };
    if (!additive) {
      this.document.clearComponents();
      if (state.mode === "object") state.selection = [];
    }
    for (const object of state.objects.filter((o) => this.objectVisible(o))) {
      if (state.mode === "object") {
        if (object.vertices.some((_, i) => inside(this.worldVertex(object, i))))
          state.selection = [...new Set([...state.selection, object.id])];
        continue;
      }
      const components =
        state.domain === "vertex"
          ? object.vertices.map((_, i) => [i])
          : state.domain === "edge"
            ? edgesOf(object)
            : object.faces;
      const indices = components.flatMap((vertices, i) => {
        const center = vertices
          .reduce(
            (sum, v) => sum.add(this.worldVertex(object, v)),
            new THREE.Vector3(),
          )
          .divideScalar(vertices.length);
        return inside(center) ? [i] : [];
      });
      if (indices.length)
        state.components[object.id] = [
          ...new Set([...elementsFor(state, object.id), ...indices]),
        ];
    }
    if (state.mode === "modeling")
      state.selection = this.document.componentGroups.map((g) => g.object.id);
    state.active = state.selection.at(-1) || state.active;
    state.componentOrder = [];
    this.document.changed();
  }

  pickLooseObject(point) {
    let best = null,
      closest = 9;
    for (const object of this.document.state.objects) {
      if (!this.objectVisible(object)) continue;
      const used = new Set(edgesOf(object).flat());
      const candidates = [
        ...(object.looseEdges || []),
        ...object.vertices.flatMap((_, i) => (used.has(i) ? [] : [[i]])),
      ];
      for (const indices of candidates) {
        const world = indices.map((i) => this.worldVertex(object, i));
        const middle = world
          .reduce((sum, v) => sum.add(v), new THREE.Vector3())
          .divideScalar(world.length);
        if (!this.isVisible(middle)) continue;
        const projected = world.map((v) => this.project(v));
        const distance =
          projected.length === 1
            ? Math.hypot(point.x - projected[0].x, point.y - projected[0].y)
            : segmentDistance(point, ...projected);
        if (distance < closest) {
          closest = distance;
          best = { id: object.id };
        }
      }
    }
    return best;
  }

  selectionCenter() {
    const { state, active } = this.document;
    let points = [];
    if (state.mode === "object") {
      points = state.objects
        .filter((o) => state.selection.includes(o.id) && this.objectVisible(o))
        .map((o) => vector(o.position));
    } else
      points = this.document.componentGroups.flatMap(({ object }) =>
        this.objectVisible(object)
          ? this.document
              .selectedVertices(object)
              .map((i) => this.worldVertex(object, i))
          : [],
      );
    if (!points.length) return null;
    return points
      .reduce((a, b) => a.add(b), new THREE.Vector3())
      .divideScalar(points.length);
  }

  bevelScale() {
    const transaction = this.document.transaction;
    if (
      this.tool !== "bevel" ||
      transaction?.operation?.type !== "bevel" ||
      this.flight
    )
      return null;
    const source = transaction.source.objects.find(
      (object) => object.id === transaction.operation.objectId,
    );
    if (!source) return null;
    const edges = edgesOf(source);
    const points = transaction.operation.edges.flatMap((index) =>
      (edges[index] || []).map((vertex) => this.worldVertex(source, vertex)),
    );
    if (!points.length) return null;
    const center = points
      .reduce((sum, point) => sum.add(point), new THREE.Vector3())
      .divideScalar(points.length);
    const origin = this.project(center);
    if (origin.z < -1 || origin.z > 1) return null;
    const right = new THREE.Vector3().setFromMatrixColumn(
      this.camera.matrixWorld,
      0,
    );
    const projected = this.project(center.clone().add(right));
    return {
      pixelsPerUnit: Math.max(
        1,
        Math.hypot(projected.x - origin.x, projected.y - origin.y),
      ),
    };
  }

  startBevelModal(point = null) {
    if (this.document.transaction?.operation?.type !== "bevel") return;
    this.bevelModal = {
      anchor: point ? { ...point } : null,
      pixelsPerUnit: Math.max(
        120,
        (this.bevelScale()?.pixelsPerUnit || 100) * 2.5,
      ),
      numeric: "",
    };
    this.controls.enabled = false;
    this.canvas.style.cursor = "crosshair";
    this.bevelFeedback();
  }

  bevelFeedback(error = "") {
    const operation = this.document.transaction?.operation;
    if (!this.bevelModal || operation?.type !== "bevel") return;
    this.callbacks.gesture(
      "bevel",
      [operation.width],
      error ||
        `${operation.segments} segments${operation.clamped ? " · limit" : ""}`,
    );
  }

  updateBevelModal(point, precise = false) {
    const modal = this.bevelModal;
    if (!modal || modal.numeric) return;
    if (!modal.anchor) {
      const transaction = this.document.transaction;
      const object = transaction.source.objects.find(
        (item) => item.id === transaction.operation.objectId,
      );
      const edges = edgesOf(object);
      const nearSelection = transaction.operation.edges.some((index) => {
        const [a, b] = edges[index];
        return (
          segmentDistance(
            point,
            this.project(this.worldVertex(object, a)),
            this.project(this.worldVertex(object, b)),
          ) < 18
        );
      });
      if (!nearSelection) return;
      modal.anchor = { ...point };
      return;
    }
    const distance = Math.hypot(
      point.x - modal.anchor.x,
      point.y - modal.anchor.y,
    );
    const width = distance / modal.pixelsPerUnit / (precise ? 10 : 1);
    const operation = this.document.transaction.operation;
    const error = this.operations.preview({ width })
      ? ""
      : this.operations.error;
    this.bevelFeedback(error || "");
  }

  changeBevelSegments(delta) {
    if (!delta) return;
    const recent = this.operations.recent()?.operation;
    const current = this.bevelModal
      ? this.document.transaction.operation.segments
      : recent?.type === "bevel"
        ? recent.segments
        : this.operations.value("bevel", "segments");
    const segments = Math.max(1, Math.min(8, current + delta));
    if (this.bevelModal) {
      const error = this.operations.preview({ segments })
        ? ""
        : this.operations.error;
      this.bevelFeedback(error || "");
    } else if (recent?.type === "bevel") {
      if (this.operations.changeParameter("segments", segments, true))
        this.operations.commit();
    } else this.operations.configure({ segments });
  }

  typeBevel(key) {
    const modal = this.bevelModal;
    if (!modal) return false;
    if (key === "Backspace") modal.numeric = modal.numeric.slice(0, -1);
    else if (/^[0-9]$/.test(key)) modal.numeric += key;
    else if (key === "." && !modal.numeric.includes("."))
      modal.numeric = (modal.numeric || "0") + ".";
    else return false;
    const width = modal.numeric ? Number(modal.numeric) : 0;
    const operation = this.document.transaction.operation;
    const error = this.operations.preview({ width })
      ? ""
      : this.operations.error;
    this.bevelFeedback(error || "");
    return true;
  }

  finishBevelModal() {
    if (!this.bevelModal) return false;
    if (!this.document.transaction.operation.width) {
      this.cancelBevelModal();
      return true;
    }
    return this.finishOperation();
  }

  cancelBevelModal() {
    if (!this.bevelModal) return false;
    this.cancel();
    return true;
  }

  gizmo() {
    const center = this.selectionCenter();
    if (
      !center ||
      !["move", "rotate", "scale", "extrude"].includes(this.tool) ||
      this.flight
    )
      return null;
    const origin = this.project(center);
    if (origin.z < -1 || origin.z > 1) return null;
    const unit = this.orthographic
      ? (this.camera.top - this.camera.bottom) / this.camera.zoom / this.height
      : (2 *
          center.distanceTo(this.camera.position) *
          Math.tan(THREE.MathUtils.degToRad(this.camera.fov / 2))) /
        this.height;
    const length = unit * 83;
    const basis =
      this.tool === "scale" && this.document.active
        ? orientation(this.document.active)
        : new THREE.Quaternion();
    let directions = axisVectors.map((v) => v.clone().applyQuaternion(basis));
    let centers = directions.map(() => center);
    if (this.tool === "extrude") {
      if (
        this.document.state.mode !== "modeling" ||
        this.document.state.domain !== "face"
      )
        return null;
      const style = this.operations.value("extrude", "style");
      const region = extrusionRegion(
        this.document.active,
        this.document.state.elements,
        this.operations.active ? style
          : extrusionStyleForSelection(this.document.componentGroups, style),
      );
      if (region.error) return null;
      directions = region.groups.map((group, i) =>
        vector(
          this.gesture?.kind === "extrude"
            ? this.gesture.gizmo.axes[i]?.direction || group.normal
            : group.normal,
        ),
      );
      centers = region.groups.map((group) => vector(group.center));
    }
    let representative = 0;
    if (this.tool === "extrude" && directions.length > 4) {
      const scores = centers.map((point, i) => {
        const p = this.project(point);
        const onScreen =
          p.x > 40 &&
          p.x < this.width - 40 &&
          p.y > 40 &&
          p.y < this.height - 40;
        const towardCamera = this.camera.position
          .clone()
          .sub(point)
          .normalize();
        return directions[i].dot(towardCamera) + (onScreen ? 2 : 0);
      });
      representative = scores.indexOf(Math.max(...scores));
      if (this.gesture?.kind === "extrude") representative = this.gesture.axis;
    }
    return {
      center,
      origin,
      rings:
        this.tool === "rotate"
          ? axisVectors.map((_, axis) =>
              Array.from({ length: 65 }, (_, i) => {
                const angle = (i / 64) * Math.PI * 2;
                const point = center
                  .clone()
                  .addScaledVector(
                    axisVectors[(axis + 1) % 3],
                    Math.cos(angle) * length * 0.8,
                  )
                  .addScaledVector(
                    axisVectors[(axis + 2) % 3],
                    Math.sin(angle) * length * 0.8,
                  );
                return this.project(point);
              }),
            )
          : [],
      axes: directions.map((v, i) => {
        const axisCenter = centers[i],
          axisOrigin = this.project(axisCenter);
        const end = this.project(axisCenter.clone().addScaledVector(v, length));
        // A normal viewed end-on still needs a usable, screen-space drag handle.
        if (
          this.tool === "extrude" &&
          Math.hypot(end.x - axisOrigin.x, end.y - axisOrigin.y) < 18
        ) {
          end.x = axisOrigin.x;
          end.y = axisOrigin.y - 83;
        }
        return {
          visible:
            this.tool !== "extrude" ||
            directions.length <= 4 ||
            i === representative,
          origin: axisOrigin,
          end,
          direction: v.toArray(),
          screen: {
            x: (end.x - axisOrigin.x) / length,
            y: (end.y - axisOrigin.y) / length,
          },
        };
      }),
    };
  }

  gizmoHit(point) {
    const gizmo = this.gizmo();
    if (!gizmo) return null;
    if (this.tool === "rotate") {
      let closest = 8,
        result = null;
      gizmo.rings.forEach((ring, axis) => {
        for (let i = 1; i < ring.length; i++) {
          const distance = segmentDistance(point, ring[i - 1], ring[i]);
          if (distance < closest) {
            closest = distance;
            result = axis;
          }
        }
      });
      return result;
    }
    if (
      this.tool !== "extrude" &&
      Math.hypot(point.x - gizmo.origin.x, point.y - gizmo.origin.y) < 9
    )
      return "free";
    for (let i = gizmo.axes.length - 1; i >= 0; i--) {
      const { end, origin, visible } = gizmo.axes[i];
      if (!visible) continue;
      if (
        this.tool === "extrude" &&
        Math.hypot(point.x - origin.x, point.y - origin.y) < 9
      )
        return i;
      const start = {
        x: origin.x + (end.x - origin.x) * 0.18,
        y: origin.y + (end.y - origin.y) * 0.18,
      };
      if (segmentDistance(point, start, end) < 8) return i;
    }
    return null;
  }

  drawOverlay() {
    const ctx = this.ctx;
    ctx.setTransform(devicePixelRatio, 0, 0, devicePixelRatio, 0, 0);
    ctx.clearRect(0, 0, this.width, this.height);
    if (this.selectionBox) {
      const { start, end } = this.selectionBox;
      ctx.fillStyle = "#edaa4820";
      ctx.strokeStyle = "#edaa48";
      ctx.lineWidth = 1;
      ctx.fillRect(start.x, start.y, end.x - start.x, end.y - start.y);
      ctx.strokeRect(start.x, start.y, end.x - start.x, end.y - start.y);
    }
    const { state, active } = this.document;
    if (state.mode === "modeling" && active && this.selectionPreview.length) {
      const object =
        state.objects.find((o) => o.id === this.selectionPreviewObjectId) ||
        active;
      const edges = edgesOf(object);
      const previewEdges =
        state.domain === "face"
          ? this.selectionPreview.flatMap((i) =>
              object.faces[i].map((v, j, face) => [
                v,
                face[(j + 1) % face.length],
              ]),
            )
          : state.domain === "vertex"
            ? edges.filter(
                ([a, b]) =>
                  this.selectionPreview.includes(a) &&
                  this.selectionPreview.includes(b),
              )
            : this.selectionPreview.map((i) => edges[i]);
      const segments = previewEdges
        .filter(Boolean)
        .map(([a, b]) => [
          this.worldVertex(object, a),
          this.worldVertex(object, b),
        ])
        .filter(([a, b]) =>
          this.isVisible(a.clone().add(b).multiplyScalar(0.5)),
        )
        .map(([a, b]) => [this.project(a), this.project(b)]);
      ctx.beginPath();
      for (const [a, b] of segments) {
        ctx.moveTo(a.x, a.y);
        ctx.lineTo(b.x, b.y);
      }
      ctx.lineCap = "round";
      ctx.lineWidth = 4.5;
      ctx.strokeStyle = "#1c2b31c9";
      ctx.stroke();
      ctx.lineWidth = 2.4;
      ctx.setLineDash([7, 5]);
      ctx.strokeStyle = "#ffc078";
      ctx.stroke();
      ctx.setLineDash([]);
    }
    if (this.tool === "loopCut" && active && this.loopCutHover) {
      const { path, factor } = this.loopCutHover;
      const object =
        state.objects.find((o) => o.id === this.loopCutHover.objectId) ||
        active;
      const count =
        this.document.transaction?.operation?.count ||
        this.operations.value("loopCut", "count");
      const positions = loopCutPositions(count, factor) || [];
      ctx.beginPath();
      for (const position of positions) {
        for (const [first, second] of path.segments) {
          if ([first, second].some((index) =>
            !path.directions[index]?.every((vertex) => object.vertices[vertex])))
            continue;
          const points = [first, second].map((index) => {
            const [a, b] = path.directions[index];
            const local = object.vertices[a].map(
              (value, axis) =>
                value + (object.vertices[b][axis] - value) * position,
            );
            return worldPoint(object, local);
          });
          if (
            !this.isVisible(
              points[0].clone().add(points[1]).multiplyScalar(0.5),
            )
          )
            continue;
          const [a, b] = points.map((point) => this.project(point));
          ctx.moveTo(a.x, a.y);
          ctx.lineTo(b.x, b.y);
        }
      }
      ctx.lineWidth = 5;
      ctx.strokeStyle = "#182b30d9";
      ctx.stroke();
      ctx.lineWidth = 2.7;
      ctx.setLineDash([8, 5]);
      ctx.strokeStyle = "#f6bd74";
      ctx.stroke();
      ctx.setLineDash([]);
      const anchor = this.project(
        this.worldVertex(object, path.directions[path.seed][0]),
      );
      ctx.beginPath();
      ctx.arc(anchor.x, anchor.y, 3.5, 0, Math.PI * 2);
      ctx.fillStyle = "#f6bd74";
      ctx.fill();
    }
    if (
      state.mode === "modeling" &&
      active &&
      this.objectVisible(active) &&
      state.domain === "vertex"
    ) {
      for (const object of state.objects.filter((o) => this.objectVisible(o)))
        object.vertices.forEach((_, i) => {
          const world = this.worldVertex(object, i);
          if (!this.isVisible(world)) return;
          const p = this.project(world);
          const selected = elementsFor(state, object.id).includes(i),
            hovered =
              this.hover?.objectId === object.id && this.hover?.index === i;
          ctx.beginPath();
          ctx.arc(p.x, p.y, selected || hovered ? 4.5 : 3.2, 0, Math.PI * 2);
          ctx.fillStyle = selected
            ? "#ffb458"
            : hovered
              ? "#f4eee0"
              : "#b4c1ca";
          ctx.fill();
          ctx.strokeStyle = "#25353f";
          ctx.lineWidth = 1.3;
          ctx.stroke();
          if (
            object.id === active.id &&
            this.document.orderedElements.at(-1) === i
          ) {
            ctx.beginPath();
            ctx.arc(p.x, p.y, 7, 0, Math.PI * 2);
            ctx.strokeStyle = "#ffb458";
            ctx.lineWidth = 1.5;
            ctx.stroke();
          }
        });
    }
    if (active && this.document.transaction?.links?.length) {
      ctx.beginPath();
      for (const [a, b] of this.document.transaction.links) {
        const p = this.project(this.worldVertex(active, a)),
          q = this.project(this.worldVertex(active, b));
        ctx.moveTo(p.x, p.y);
        ctx.lineTo(q.x, q.y);
      }
      ctx.setLineDash([4, 5]);
      ctx.lineWidth = 1;
      ctx.strokeStyle = "#f6bd7480";
      ctx.stroke();
      ctx.setLineDash([]);
    }
    const gizmo = this.gizmo();
    if (!gizmo) return;
    const { origin, axes } = gizmo;
    if (this.tool === "rotate") {
      gizmo.rings.forEach((ring, axis) => {
        ctx.beginPath();
        ring.forEach((point, i) =>
          i ? ctx.lineTo(point.x, point.y) : ctx.moveTo(point.x, point.y),
        );
        ctx.lineWidth = 5;
        ctx.strokeStyle = "#17283360";
        ctx.stroke();
        ctx.lineWidth =
          this.gesture?.axis === axis || this.hoverAxis === axis ? 3 : 1.7;
        ctx.strokeStyle = axisColors[axis];
        ctx.stroke();
      });
      return;
    }
    axes.forEach(({ end, origin: axisOrigin, visible }, i) => {
      if (!visible) return;
      const color = this.tool === "extrude" ? "#f5b566" : axisColors[i];
      const dx = end.x - axisOrigin.x,
        dy = end.y - axisOrigin.y,
        angle = Math.atan2(dy, dx);
      if (Math.hypot(dx, dy) < 12) return;
      ctx.lineCap = "round";
      ctx.lineWidth = 4;
      ctx.strokeStyle = "#17283370";
      ctx.beginPath();
      ctx.moveTo(axisOrigin.x, axisOrigin.y);
      ctx.lineTo(end.x, end.y);
      ctx.stroke();
      ctx.lineWidth = this.gesture?.axis === i || this.hoverAxis === i ? 3 : 2;
      ctx.strokeStyle = color;
      ctx.stroke();
      ctx.save();
      ctx.translate(end.x, end.y);
      ctx.rotate(angle);
      ctx.beginPath();
      if (this.tool === "scale") ctx.rect(-5, -5, 10, 10);
      else {
        ctx.moveTo(1, 0);
        ctx.lineTo(-10, -4);
        ctx.lineTo(-10, 4);
      }
      ctx.closePath();
      ctx.fillStyle = color;
      ctx.fill();
      ctx.restore();
      ctx.font = "500 11px Segoe UI";
      ctx.fillStyle = color;
      ctx.fillText(
        this.tool === "extrude" ? "N" : "XYZ"[i],
        end.x + Math.cos(angle) * 10 - 3,
        end.y + Math.sin(angle) * 10 + 4,
      );
    });
    ctx.fillStyle = "#e9ded0";
    ctx.strokeStyle = "#35434b";
    ctx.lineWidth = 1;
    for (const point of this.tool === "extrude"
      ? axes.filter((axis) => axis.visible).map((axis) => axis.origin)
      : [origin]) {
      ctx.fillRect(point.x - 4, point.y - 4, 8, 8);
      ctx.strokeRect(point.x - 4, point.y - 4, 8, 8);
    }
  }

  previewSelection(hit, action = this.selectionAction) {
    const object = this.document.state.objects.find(
      (o) => o.id === hit?.objectId,
    );
    this.selectionPreviewObjectId = object?.id;
    if (!action || !object || hit?.domain !== "edge") return [];
    return topologySelection(
      object,
      this.document.state.domain,
      action,
      hit.index,
      hit.faceIndex,
    );
  }

  setSelectionAction(action) {
    this.selectionAction = action;
    this.selectionPreview = this.previewSelection(this.hover);
    this.feedback();
    this.callbacks.change();
  }

  clearSelectionAction() {
    if (!this.selectionAction && !this.selectionPreview.length) return;
    this.selectionAction = null;
    this.selectionPreview = [];
    this.feedback();
    this.callbacks.change();
  }

  cutFactor(seed, point, objectId = null) {
    const source =
      !objectId && this.document.transaction?.operation?.type === "loopCut"
        ? this.document.transaction.source
        : this.document.state;
    const object = source.objects.find(
      (item) =>
        item.id ===
        (objectId || this.document.transaction?.operation?.objectId || source.active),
    );
    const [a, b] = edgesOf(object)[seed];
    const start = this.project(this.worldVertex(object, a));
    const end = this.project(this.worldVertex(object, b));
    const dx = end.x - start.x,
      dy = end.y - start.y;
    const factor =
      ((point.x - start.x) * dx + (point.y - start.y) * dy) /
      (dx * dx + dy * dy || 1);
    const count =
      this.document.transaction?.operation?.count ||
      this.operations.value("loopCut", "count");
    const [minimum, maximum] = loopCutFactorRange(count);
    return THREE.MathUtils.clamp(factor, minimum, maximum);
  }

  pickLoopCut(point) {
    const surface = this.rayAt(point).intersectObjects(this.meshes)[0];
    const object = this.document.state.objects.find(
      (o) =>
        o.id === (surface?.object.userData.id || this.document.state.active),
    );
    if (!object || !this.objectVisible(object)) return null;
    const face =
      surface &&
      object.faces[surface.object.geometry.userData.faceMap[surface.faceIndex]];
    if (face && face.length !== 4) return null;
    const candidates = [];
    edgesOf(object).forEach(([a, b], seed) => {
      if (
        face &&
        !face.some(
          (vertex, i) =>
            (vertex === a && face[(i + 1) % 4] === b) ||
            (vertex === b && face[(i + 1) % 4] === a),
        )
      )
        return;
      const first = this.worldVertex(object, a),
        second = this.worldVertex(object, b);
      if (
        !face &&
        !this.isVisible(first.clone().add(second).multiplyScalar(0.5))
      )
        return;
      const distance = segmentDistance(
        point,
        this.project(first),
        this.project(second),
      );
      // Keep a small silhouette tolerance, but the entire hit quad is a target.
      if (!face && distance >= 12) return;
      const path = loopCutPath(object, seed);
      if (path) candidates.push({ path, distance });
    });
    candidates.sort((a, b) => a.distance - b.distance);
    let candidate = candidates[0];
    if (!candidate) return null;
    // Avoid direction flicker around the equal-distance line between face edges.
    const previous = candidates.find(
      (item) => item.path.seed === this.loopCutHover?.path.seed,
    );
    if (previous && previous.distance <= candidate.distance + 8)
      candidate = previous;
    return {
      objectId: object.id,
      path: candidate.path,
      factor: !this.cutPositionPinned
        ? this.cutFactor(candidate.path.seed, point, object.id)
        : THREE.MathUtils.clamp(
            this.operations.value("loopCut", "factor"),
            ...loopCutFactorRange(this.operations.value("loopCut", "count")),
          ),
    };
  }

  refreshLoopCutHover() {
    if (this.tool !== "loopCut") return;
    if (this.gesture?.kind === "loopCut") {
      this.callbacks.change();
      return;
    }
    if (this.pointerInside) this.loopCutHover = this.pickLoopCut(this.pointer);
    else if (this.loopCutHover && this.cutPositionPinned)
      this.loopCutHover.factor = this.operations.value("loopCut", "factor");
    if (this.loopCutHover && !this.cutPositionPinned)
      this.operations.configure({ factor: this.loopCutHover.factor });
    this.element.style.cursor = this.loopCutHover ? "crosshair" : "default";
    this.callbacks.change();
  }

  setLoopCutCount(count) {
    const range = loopCutFactorRange(count);
    if (!range || this.gesture?.kind === "loopCut") return;
    this.operations.configure({
      count,
      factor: THREE.MathUtils.clamp(
        this.operations.value("loopCut", "factor"),
        ...range,
      ),
    });
    this.refreshLoopCutHover();
  }

  setTool(tool) {
    this.cancel();
    if (tool !== "move") this.editOrigins = false;
    this.tool = tool;
    this.operations.arm(tool);
    this.selectionAction = null;
    this.selectionPreview = [];
    this.loopCutHover = null;
    this.cutPositionPinned = false;
    this.hover = null;
    this.hoverAxis = null;
    if (tool !== "create") {
      this.ghostPosition = null;
      disposeGroup(this.ghostGroup);
    }
    this.element.style.cursor = ["create", "loopCut", "bevel"].includes(tool)
      ? "crosshair"
      : "default";
    this.feedback();
    this.callbacks.change();
  }

  startTransform(axis, point, floating = false) {
    const gizmo = this.gizmo();
    if (!gizmo) return;
    const kind = this.tool;
    if (kind === "extrude") {
      if (!this.operations.begin("extrude")) return;
      if (!this.operations.preview({ distance: 0 })) return;
    } else
      this.document.begin(
        this.editOrigins
          ? "Move origins"
          : kind[0].toUpperCase() +
              kind.slice(1) +
              " " +
              (this.document.state.mode === "object"
                ? "objects"
                : this.document.state.domain + " selection"),
      );
    const right = new THREE.Vector3().setFromMatrixColumn(
      this.camera.matrixWorld,
      0,
    );
    const up = new THREE.Vector3().setFromMatrixColumn(
      this.camera.matrixWorld,
      1,
    );
    const p = this.project(gizmo.center.clone().add(right));
    const pixelsPerUnit = Math.hypot(
      p.x - gizmo.origin.x,
      p.y - gizmo.origin.y,
    );
    this.gesture = {
      axis,
      kind,
      origins: this.editOrigins,
      numeric: "",
      start: { ...point },
      gizmo,
      right,
      up,
      pixelsPerUnit,
      floating,
      delta: kind === "scale" ? [1, 1, 1] : [0, 0, 0],
    };
    if (kind === "rotate") this.resetRotationAnchor();
    this.controls.enabled = false;
    this.callbacks.gesture(kind, this.gesture.delta);
  }

  resetRotationAnchor() {
    const g = this.gesture;
    g.plane = new THREE.Plane().setFromNormalAndCoplanarPoint(
      axisVectors[g.axis],
      g.gizmo.center,
    );
    const point = this.rayAt(g.start).ray.intersectPlane(
      g.plane,
      new THREE.Vector3(),
    );
    g.rotationStart = point?.sub(g.gizmo.center).normalize();
    g.previousAngle = 0;
    g.totalAngle = 0;
  }

  constrainTransform(axis) {
    if (!this.gesture) return;
    if (this.gesture.kind === "extrude") return;
    this.gesture.axis = axis;
    if (this.gesture.kind === "rotate") this.resetRotationAnchor();
    this.updateTransform(this.pointer);
  }

  typeTransform(key) {
    if (!this.gesture) return false;
    const g = this.gesture;
    if (key === "backspace") g.numeric = g.numeric.slice(0, -1);
    else if (/^[0-9.\-]$/.test(key)) g.numeric += key;
    else return false;
    this.updateTransform(this.pointer);
    return true;
  }

  updateTransform(point, precise = false) {
    const gesture = this.gesture;
    if (!gesture) return;
    const dx = point.x - gesture.start.x,
      dy = point.y - gesture.start.y;
    if (gesture.kind === "extrude") {
      const screen = gesture.gizmo.axes[gesture.axis].screen;
      const denominator = screen.x ** 2 + screen.y ** 2;
      let amount =
        denominator < 1 ? 0 : (dx * screen.x + dy * screen.y) / denominator;
      if (this.snap || precise) amount = Math.round(amount / 0.25) * 0.25;
      if (gesture.numeric) amount = Number(gesture.numeric);
      const error = this.operations.preview({ distance: amount })
        ? ""
        : this.operations.error;
      gesture.valid = !error;
      if (!error) gesture.delta = [amount];
      this.callbacks.gesture("extrude", gesture.delta, error || "Normal");
      return;
    }
    let delta;
    if (gesture.kind === "rotate") {
      const hit = this.rayAt(point).ray.intersectPlane(
        gesture.plane,
        new THREE.Vector3(),
      );
      let angle = 0;
      if (hit && gesture.rotationStart) {
        const direction = hit.sub(gesture.gizmo.center).normalize();
        angle = THREE.MathUtils.radToDeg(
          Math.atan2(
            axisVectors[gesture.axis].dot(
              gesture.rotationStart.clone().cross(direction),
            ),
            gesture.rotationStart.dot(direction),
          ),
        );
      }
      let change = angle - gesture.previousAngle;
      if (change > 180) change -= 360;
      if (change < -180) change += 360;
      gesture.totalAngle += change;
      gesture.previousAngle = angle;
      angle = gesture.totalAngle;
      if (this.snap || precise) angle = Math.round(angle / 15) * 15;
      delta = [0, 0, 0];
      delta[gesture.axis] = angle;
    } else if (gesture.kind === "scale") {
      const screen =
        gesture.axis === "free"
          ? { x: 1, y: -1 }
          : gesture.gizmo.axes[gesture.axis].screen;
      const length = Math.hypot(screen.x, screen.y) || 1;
      let factor = Math.max(
        0.01,
        1 + (dx * screen.x + dy * screen.y) / length / 100,
      );
      if (this.snap || precise)
        factor = Math.max(0.01, Math.round(factor * 10) / 10);
      delta = gesture.axis === "free" ? [factor, factor, factor] : [1, 1, 1];
      if (gesture.axis !== "free") delta[gesture.axis] = factor;
    } else if (gesture.axis === "free")
      delta = gesture.right
        .clone()
        .multiplyScalar(dx / gesture.pixelsPerUnit)
        .addScaledVector(gesture.up, -dy / gesture.pixelsPerUnit)
        .toArray();
    else {
      const screen = gesture.gizmo.axes[gesture.axis].screen;
      const denominator = screen.x * screen.x + screen.y * screen.y;
      const amount =
        denominator < 1 ? 0 : (dx * screen.x + dy * screen.y) / denominator;
      delta = [0, 0, 0];
      delta[gesture.axis] = amount;
    }
    if (gesture.kind === "move" && (this.snap || precise))
      delta = delta.map((n) => Math.round(n / 0.25) * 0.25);
    if (gesture.numeric) {
      const amount = Number(gesture.numeric);
      if (
        !Number.isFinite(amount) ||
        Math.abs(amount) > 10000 ||
        (gesture.kind === "scale" && amount < 0.01)
      ) {
        this.callbacks.gesture(gesture.kind, gesture.delta, "Invalid value");
        gesture.valid = false;
        return;
      }
      if (gesture.axis === "free" && gesture.kind === "move") {
        this.callbacks.gesture(gesture.kind, gesture.delta, "Choose X, Y or Z");
        gesture.valid = false;
        return;
      }
      delta = gesture.kind === "scale" ? [1, 1, 1] : [0, 0, 0];
      if (gesture.axis === "free") delta.fill(amount);
      else delta[gesture.axis] = amount;
    }
    gesture.valid = true;
    gesture.delta = delta;
    if (gesture.origins) this.document.moveOrigins(delta);
    else this.document.transform(gesture.kind, delta, gesture.gizmo.center);
    this.callbacks.gesture(
      gesture.kind,
      delta,
      gesture.axis === "free" ? "" : "XYZ"[gesture.axis],
    );
  }

  finishOperation() {
    if (!this.operations.active) {
      const settings = this.operations.presentation();
      if (
        !settings ||
        this.operations.error ||
        !this.operations.begin(settings.type, {
          seed: this.loopCutHover?.path.seed,
          objectId: this.loopCutHover?.objectId,
        }) ||
        !this.operations.preview(settings)
      )
        return false;
    }
    if (!this.operations.active || this.operations.error) return false;
    const pointerId = this.gesture?.pointerId;
    this.gesture = null;
    this.bevelModal = null;
    this.down = null;
    this.hover = null;
    this.hoverAxis = null;
    this.selectionPreview = [];
    this.lastPickedEdge = null;
    this.controls.enabled = true;
    if (pointerId !== undefined && this.canvas.hasPointerCapture(pointerId))
      this.canvas.releasePointerCapture(pointerId);
    this.operations.commit();
    this.callbacks.gesture(null);
    if (this.modalReturnTool !== undefined) {
      const tool = this.modalReturnTool;
      this.modalReturnTool = undefined;
      this.setTool(tool);
    }
    return true;
  }

  operationParameterChanged(key) {
    if (key === "width" && this.bevelModal)
      this.bevelModal.numeric = String(this.operations.active.width);
    if (key === "distance" && this.gesture?.kind === "extrude")
      this.gesture.numeric = String(this.operations.active.distance);
    if (key === "factor" && this.operations.active?.type === "loopCut")
      this.cutPositionPinned = true;
    if (this.operations.active?.type === "loopCut" && !this.gesture)
      this.loopCutHover = null;
    this.refreshLoopCutHover();
  }

  finishTransform() {
    if (!this.gesture) return;
    if (this.gesture.valid === false) {
      this.cancel();
      return;
    }
    if (this.operations.active) {
      this.finishOperation();
      return;
    }
    this.gesture = null;
    this.controls.enabled = true;
    this.document.commit();
    this.callbacks.gesture(null);
  }

  cancel() {
    const returnTool = this.modalReturnTool;
    this.modalReturnTool = undefined;
    const boxPointerId = this.selectionBox ? this.down?.pointerId : null;
    this.selectionBox = null;
    if (boxPointerId != null && this.canvas.hasPointerCapture(boxPointerId))
      this.canvas.releasePointerCapture(boxPointerId);
    this.stopFlight();
    if (this.rightPress) clearTimeout(this.rightPress.timer);
    this.rightPress = null;
    const capturePointerId =
      this.gesture?.kind === "loopCut" ? this.gesture.pointerId : null;
    this.gesture = null;
    this.bevelModal = null;
    this.down = null;
    this.controls.enabled = true;
    if (
      capturePointerId !== null &&
      this.canvas.hasPointerCapture(capturePointerId)
    )
      this.canvas.releasePointerCapture(capturePointerId);
    this.operations.cancel();
    this.document.cancel();
    this.loopCutHover = null;
    this.callbacks.gesture(null);
    if (returnTool !== undefined) this.setTool(returnTool);
  }

  updateGhost(point) {
    this.ghostPosition = this.rayAt(point).ray.intersectPlane(
      new THREE.Plane(new THREE.Vector3(0, 0, 1), 0),
      new THREE.Vector3(),
    );
    disposeGroup(this.ghostGroup);
    if (!this.ghostPosition) return;
    if (this.creationSnap) {
      this.ghostPosition.x = Math.round(this.ghostPosition.x / 0.25) * 0.25;
      this.ghostPosition.y = Math.round(this.ghostPosition.y / 0.25) * 0.25;
    }
    const isPlane = this.primitive === "plane";
    let geometry;
    if (isPlane)
      geometry = new THREE.PlaneGeometry(...this.creationSize.slice(0, 2));
    else if (this.primitive === "cylinder") {
      geometry = new THREE.CylinderGeometry(1, 1, 1, this.creationSegments);
      geometry.rotateX(Math.PI / 2);
      geometry.scale(
        this.creationSize[0] / 2,
        this.creationSize[1] / 2,
        this.creationSize[2],
      );
    } else geometry = new THREE.BoxGeometry(...this.creationSize);
    const ghost = new THREE.Mesh(
      geometry,
      new THREE.MeshBasicMaterial({
        color: "#f7b765",
        opacity: 0.18,
        transparent: true,
        depthWrite: false,
        side: THREE.DoubleSide,
      }),
    );
    ghost.position
      .copy(this.ghostPosition)
      .add(new THREE.Vector3(0, 0, isPlane ? 0 : this.creationSize[2] / 2));
    this.ghostGroup.add(ghost);
    const edges = new THREE.LineSegments(
      new THREE.EdgesGeometry(geometry),
      new THREE.LineBasicMaterial({
        color: "#ffc87b",
        transparent: true,
        opacity: 0.9,
      }),
    );
    edges.position.copy(ghost.position);
    this.ghostGroup.add(edges);
  }

  frame(all = false) {
    this.cancel();
    const selected = this.document.state.objects.filter(
      (o) =>
        this.objectVisible(o) &&
        (all || this.document.state.selection.includes(o.id)),
    );
    if (!selected.length) {
      this.callbacks.notify("Select an object to frame.");
      return;
    }
    const bounds = new THREE.Box3();
    for (const o of selected) {
      const indices =
        !all &&
        this.document.state.mode === "modeling" &&
        elementsFor(this.document.state, o.id).length
          ? this.document.selectedVertices(o)
          : o.vertices.map((_, i) => i);
      indices.forEach((i) => bounds.expandByPoint(this.worldVertex(o, i)));
    }
    const center = bounds.getCenter(new THREE.Vector3());
    const size = bounds.getSize(new THREE.Vector3()).length();
    const direction = this.camera.position
      .clone()
      .sub(this.controls.target)
      .normalize();
    this.controls.target.copy(center);
    this.camera.position
      .copy(center)
      .addScaledVector(direction, Math.max(2, size * 1.65));
    if (this.orthographic) {
      this.camera.zoom =
        (this.camera.top - this.camera.bottom) / Math.max(2, size * 1.3);
      this.camera.updateProjectionMatrix();
    }
    this.controls.update();
  }

  toggleFocus() {
    this.cancel();
    if (this.tool === "create") this.setTool("select");
    if (this.focusSession) this.exitFocus();
    else {
      const ids = this.document.state.objects
        .filter(
          (o) => o.visible && this.document.state.selection.includes(o.id),
        )
        .map((o) => o.id);
      if (!ids.length) return;
      this.focusSession = {
        ids,
        camera: this.camera.clone(),
        target: this.controls.target.clone(),
      };
      this.controls.mouseButtons.MIDDLE = THREE.MOUSE.ROTATE;
      this.controls.mouseButtons.RIGHT = THREE.MOUSE.PAN;
      this.frame(true);
    }
    this.hover = null;
    this.sync();
    this.callbacks.change();
  }

  exitFocus() {
    const saved = this.focusSession;
    if (!saved) return;
    this.focusSession = null;
    this.controls.dispose();
    this.camera = saved.camera;
    this.orthographic = !!this.camera.isOrthographicCamera;
    this.controls = this.makeControls(saved.target);
    this.resize();
    this.controls.update();
    this.camera.updateMatrixWorld(true);
  }

  navigationKey(event, down) {
    if (
      !this.flight &&
      this.rightPress &&
      down &&
      !this.focusSession &&
      event.key.toLowerCase() !== "escape"
    )
      this.startFlight(this.rightPress.point, this.rightPress.pointerId);
    if (!this.flight) return false;
    const key = event.key.toLowerCase();
    if (key === "escape") this.stopFlight();
    else if (down) this.flyKeys.add(key);
    else this.flyKeys.delete(key);
    event.preventDefault();
    return true;
  }

  stopFlight() {
    if (!this.flight) return;
    this.flight = null;
    this.flyKeys.clear();
    this.controls.enabled = true;
    this.element.style.cursor = "default";
    this.callbacks.change();
  }

  startFlight(point, pointerId) {
    if (this.flight || this.focusSession) return;
    this.cancel();
    this.element.focus({ preventScroll: true });
    if (this.orthographic) this.toggleProjection();
    const direction = this.camera.getWorldDirection(new THREE.Vector3());
    this.flight = {
      last: { ...point },
      yaw: Math.atan2(direction.y, direction.x),
      pitch: Math.asin(direction.z),
      distance: this.camera.position.distanceTo(this.controls.target),
    };
    this.controls.enabled = false;
    this.hover = null;
    this.feedback();
    this.canvas.setPointerCapture(pointerId);
    this.element.style.cursor = "grabbing";
    this.callbacks.change();
  }

  updateFlight(dt) {
    if (!this.flight) return;
    const forward = this.camera.getWorldDirection(new THREE.Vector3());
    const right = new THREE.Vector3().setFromMatrixColumn(
      this.camera.matrixWorld,
      0,
    );
    const key = (name) => (this.flyKeys.has(name) ? 1 : 0);
    const movement = forward
      .multiplyScalar(key("w") - key("s"))
      .addScaledVector(right, key("d") - key("a"));
    movement.z += key("e") - key("q");
    if (!movement.lengthSq()) return;
    movement
      .normalize()
      .multiplyScalar(dt * this.flySpeed * (key("shift") ? 3 : 1));
    this.camera.position.add(movement);
    this.controls.target.add(movement);
  }

  bindEvents() {
    const relative = (event) => {
      const rect = this.canvas.getBoundingClientRect();
      return { x: event.clientX - rect.left, y: event.clientY - rect.top };
    };
    this.canvas.addEventListener(
      "pointerdown",
      (event) => {
        if (event.button !== 2) return;
        if (this.bevelModal) {
          event.stopImmediatePropagation();
          event.preventDefault();
          this.cancelBevelModal();
          return;
        }
        if (this.gesture || this.operations.active) {
          event.stopImmediatePropagation();
          event.preventDefault();
          this.cancel();
          return;
        }
        const point = relative(event);
        this.rightPress = {
          point,
          pointerId: event.pointerId,
          dragged: false,
          timer: null,
        };
        if (this.focusSession) return;
        event.stopImmediatePropagation();
        event.preventDefault();
        this.canvas.setPointerCapture(event.pointerId);
        this.rightPress.timer = setTimeout(() => {
          if (this.rightPress?.pointerId === event.pointerId)
            this.startFlight(this.rightPress.point, event.pointerId);
        }, 170);
      },
      true,
    );
    // A second mouse button emits mousedown but no new pointerdown.
    this.canvas.addEventListener(
      "mousedown",
      (event) => {
        if (event.button !== 2 || this.tool !== "loopCut") return;
        event.stopImmediatePropagation();
        event.preventDefault();
        this.setTool("select");
      },
      true,
    );
    this.canvas.addEventListener(
      "wheel",
      (event) => {
        if (this.tool === "bevel" && event.deltaY) {
          event.stopImmediatePropagation();
          event.preventDefault();
          this.changeBevelSegments(-Math.sign(event.deltaY));
          return;
        }
        if (this.tool === "loopCut") {
          event.stopImmediatePropagation();
          event.preventDefault();
          if (!this.gesture && event.deltaY)
            this.setLoopCutCount(
              Math.max(
                1,
                Math.min(
                  32,
                  this.operations.value("loopCut", "count") -
                    Math.sign(event.deltaY),
                ),
              ),
            );
          return;
        }
        if (!this.flight) return;
        event.stopImmediatePropagation();
        event.preventDefault();
        this.flySpeed = Math.max(
          0.25,
          Math.min(40, this.flySpeed * Math.exp(-event.deltaY * 0.002)),
        );
        this.callbacks.change();
      },
      { capture: true, passive: false },
    );
    this.canvas.addEventListener("contextmenu", (e) => e.preventDefault());
    this.canvas.addEventListener("pointerdown", (event) => {
      this.element.focus({ preventScroll: true });
      this.pointer = relative(event);
      if (event.button !== 0 || this.flight) return;
      if (this.bevelModal) {
        event.preventDefault();
        this.finishBevelModal();
        return;
      }
      if (this.gesture?.floating) {
        this.finishTransform();
        return;
      }
      this.down = {
        pointerId: event.pointerId,
        point: { ...this.pointer },
        faceHit: this.tool === "extrude" && this.document.state.domain === "face"
          ? this.pick(this.pointer, "face") : null,
        shift: event.shiftKey,
        alt: event.altKey,
        ctrl: event.ctrlKey,
      };
      if (this.tool === "create") return;
      if (this.tool === "loopCut") {
        const target = this.pickLoopCut(this.pointer);
        if (
          !target ||
          !this.operations.begin("loopCut", {
            seed: target.path.seed,
            objectId: target.objectId,
          })
        ) {
          this.down = null;
          return;
        }
        this.loopCutHover = target;
        this.gesture = {
          kind: "loopCut",
          seed: target.path.seed,
          pointerId: event.pointerId,
          start: { ...this.pointer },
          dragging: false,
        };
        if (!this.operations.preview({ factor: target.factor })) {
          this.cancel();
          return;
        }
        this.canvas.setPointerCapture(event.pointerId);
        return;
      }
      const axis =
        this.selectionAction ||
        (event.altKey && this.document.state.mode === "modeling")
          ? null
          : this.gizmoHit(this.pointer);
      if (axis !== null) {
        this.startTransform(axis, this.pointer);
        this.canvas.setPointerCapture(event.pointerId);
      }
    });
    this.canvas.addEventListener("pointermove", (event) => {
      this.pointer = relative(event);
      this.pointerInside = true;
      if (this.down && event.buttons & 1 && !this.gesture && !this.bevelModal &&
          Math.hypot(this.pointer.x - this.down.point.x,
            this.pointer.y - this.down.point.y) > 3) {
        if (this.tool === "extrude" && this.document.state.domain === "face" &&
            this.down.faceHit?.domain === "face") {
          const hit = this.down.faceHit;
          if (!elementsFor(this.document.state, hit.objectId).includes(hit.index)) {
            this.callbacks.selectionChanged();
            this.document.selectElement(hit.index, "replace", hit.objectId);
          }
          this.startTransform(0, this.down.point);
          if (this.gesture) {
            this.canvas.setPointerCapture(event.pointerId);
            this.updateTransform(this.pointer, event.shiftKey);
          }
          return;
        }
        if (this.tool === "bevel" && this.document.canBevelSelection) {
          if (this.callbacks.bevelSelect(this.down.point)) {
            this.canvas.setPointerCapture(event.pointerId);
            this.updateBevelModal(this.pointer, event.shiftKey);
          }
          return;
        }
      }
      if (
        this.down &&
        event.buttons & 1 &&
        this.tool === "select" &&
        !this.down.alt &&
        !this.gesture &&
        !this.selectionAction &&
        !this.flight
      ) {
        if (
          Math.hypot(
            this.pointer.x - this.down.point.x,
            this.pointer.y - this.down.point.y,
          ) > 5
        ) {
          this.selectionBox = {
            start: this.down.point,
            end: { ...this.pointer },
          };
          this.canvas.setPointerCapture(event.pointerId);
        }
        return;
      }
      if (this.rightPress && !this.flight) {
        const distance = Math.hypot(
          this.pointer.x - this.rightPress.point.x,
          this.pointer.y - this.rightPress.point.y,
        );
        if (distance > 4) {
          this.rightPress.dragged = true;
          if (!this.focusSession)
            this.startFlight(this.rightPress.point, this.rightPress.pointerId);
        }
        if (!this.flight) return;
      }
      if (this.flight) {
        const f = this.flight;
        f.yaw -= (this.pointer.x - f.last.x) * 0.004;
        f.pitch = THREE.MathUtils.clamp(
          f.pitch - (this.pointer.y - f.last.y) * 0.004,
          -1.55,
          1.55,
        );
        f.last = { ...this.pointer };
        const direction = new THREE.Vector3(
          Math.cos(f.pitch) * Math.cos(f.yaw),
          Math.cos(f.pitch) * Math.sin(f.yaw),
          Math.sin(f.pitch),
        );
        this.controls.target
          .copy(this.camera.position)
          .addScaledVector(direction, f.distance);
        this.camera.lookAt(this.controls.target);
        return;
      }
      if (this.bevelModal) {
        this.updateBevelModal(this.pointer, event.shiftKey);
        return;
      }
      if (this.gesture?.kind === "loopCut") {
        if (event.pointerId !== this.gesture.pointerId) return;
        if (
          !this.gesture.dragging &&
          Math.hypot(
            this.pointer.x - this.gesture.start.x,
            this.pointer.y - this.gesture.start.y,
          ) <= 5
        )
          return;
        this.gesture.dragging = true;
        const factor = this.cutFactor(this.gesture.seed, this.pointer);
        this.loopCutHover.factor = factor;
        this.operations.preview({ factor });
        return;
      }
      if (this.gesture) {
        this.updateTransform(this.pointer, event.shiftKey);
        return;
      }
      if (event.buttons) return;
      if (this.tool === "create") {
        this.updateGhost(this.pointer);
        return;
      }
      if (this.tool === "loopCut") {
        this.refreshLoopCutHover();
        return;
      }
      const axis =
        this.selectionAction ||
        (event.altKey && this.document.state.mode === "modeling")
          ? null
          : this.gizmoHit(this.pointer);
      const topologyAction =
        this.selectionAction ||
        (event.altKey && this.document.state.mode === "modeling"
          ? event.ctrlKey
            ? "ring"
            : "loop"
          : null);
      const hit =
        axis === null
          ? this.pick(
              this.pointer,
              topologyAction ? "edge" : this.document.state.domain,
            )
          : null;
      this.hoverAxis = axis;
      this.element.style.cursor =
        axis !== null ? "move" : hit ? "pointer" : "default";
      const preview = this.previewSelection(hit, topologyAction);
      if (
        JSON.stringify(hit) !== JSON.stringify(this.hover) ||
        JSON.stringify(preview) !== JSON.stringify(this.selectionPreview)
      ) {
        this.hover = hit;
        this.selectionPreview = preview;
        this.feedback();
      }
    });
    this.canvas.addEventListener("pointerup", (event) => {
      if (event.button === 2 && this.flight) {
        this.stopFlight();
        if (this.canvas.hasPointerCapture(event.pointerId))
          this.canvas.releasePointerCapture(event.pointerId);
        return;
      }
      if (event.button === 2 && this.rightPress) {
        const press = this.rightPress;
        clearTimeout(press.timer);
        this.rightPress = null;
        if (this.canvas.hasPointerCapture(event.pointerId))
          this.canvas.releasePointerCapture(event.pointerId);
        if (!press.dragged)
          this.callbacks.contextMenu(
            relative(event),
            this.pick(relative(event)),
          );
        return;
      }
      if (event.button !== 0) return;
      if (this.bevelModal && this.down && !this.modalReturnTool) {
        if (this.canvas.hasPointerCapture(event.pointerId))
          this.canvas.releasePointerCapture(event.pointerId);
        this.finishBevelModal();
        return;
      }
      if (this.selectionBox) {
        const { start, end } = this.selectionBox,
          additive = this.down?.shift;
        this.selectionBox = null;
        this.down = null;
        if (this.canvas.hasPointerCapture(event.pointerId))
          this.canvas.releasePointerCapture(event.pointerId);
        this.selectRectangle(start, end, additive);
        return;
      }
      if (this.tool === "loopCut") {
        const gesture = this.gesture;
        if (
          gesture?.kind === "loopCut" &&
          event.pointerId !== gesture.pointerId
        )
          return;
        this.down = null;
        if (!gesture || gesture.kind !== "loopCut") return;
        const point = relative(event);
        if (
          gesture.dragging ||
          Math.hypot(point.x - gesture.start.x, point.y - gesture.start.y) > 5
        ) {
          const factor = this.cutFactor(gesture.seed, point);
          if (!this.operations.preview({ factor })) {
            this.cancel();
            return;
          }
        }
        this.gesture = null;
        if (this.canvas.hasPointerCapture(event.pointerId))
          this.canvas.releasePointerCapture(event.pointerId);
        this.finishOperation();
        return;
      }
      if (this.gesture && !this.gesture.floating) {
        this.finishTransform();
        this.down = null;
        return;
      }
      if (!this.down) return;
      const point = relative(event);
      const down = this.down;
      this.down = null;
      if (Math.hypot(point.x - down.point.x, point.y - down.point.y) > 5)
        return;
      if (this.tool === "create") {
        this.updateGhost(point);
        if (!this.ghostPosition) return;
        const size = this.creationSize;
        const isPlane = this.primitive === "plane",
          name = this.primitive[0].toUpperCase() + this.primitive.slice(1);
        this.document.execute(`Create ${this.primitive}`, (state) => {
          const make = isPlane
            ? plane
            : this.primitive === "cylinder"
              ? cylinder
              : box;
          const object = make(
            `${name} ${String(state.objects.filter((o) => o.name.startsWith(name)).length + 1).padStart(2, "0")}`,
            size,
            [
              this.ghostPosition.x,
              this.ghostPosition.y,
              isPlane ? 0 : size[2] / 2,
            ],
            ...(this.primitive === "cylinder" ? [this.creationSegments] : []),
          );
          state.objects.push(object);
          if (this.focusSession) this.focusSession.ids.push(object.id);
          state.selection = [object.id];
          state.active = object.id;
          state.elements = [];
        });
        return;
      }
      if (this.tool === "loopCut") return;
      const hit = this.pick(
        point,
        this.selectionAction ||
          (down.alt && this.document.state.mode === "modeling")
          ? "edge"
          : this.document.state.domain,
      );
      if (this.selectionAction) {
        const action = this.selectionAction;
        this.selectionAction = null;
        this.selectionPreview = [];
        if (hit?.domain === "edge") {
          this.callbacks.selectionChanged();
          if (hit.domain === "edge")
            this.lastPickedEdge = {
              index: hit.index,
              faceIndex: hit.faceIndex,
            };
          this.document.selectTopology(
            action,
            [hit.index],
            down.ctrl ? "remove" : down.shift ? "add" : "replace",
            hit.faceIndex,
            hit.objectId,
          );
          return;
        }
        this.feedback();
        this.callbacks.change();
      }
      if (
        down.alt &&
        hit?.domain === "edge" &&
        this.document.state.mode === "modeling"
      ) {
        this.callbacks.selectionChanged();
        this.selectionPreview = [];
        this.lastPickedEdge = { index: hit.index, faceIndex: hit.faceIndex };
        this.document.selectTopology(
          down.ctrl ? "ring" : "loop",
          [hit.index],
          down.ctrl ? "remove" : down.shift ? "add" : "replace",
          hit.faceIndex,
          hit.objectId,
        );
        return;
      }
      this.lastPickedEdge =
        hit?.domain === "edge"
          ? { index: hit.index, faceIndex: hit.faceIndex }
          : null;
      if (hit?.domain) {
        this.callbacks.selectionChanged();
        this.document.selectElement(
          hit.index,
          down.ctrl ? "remove" : down.shift ? "toggle" : "replace",
          hit.objectId,
        );
      } else if (this.document.state.mode === "modeling") {
        if (down.shift || down.ctrl) return;
        this.callbacks.selectionChanged();
        this.document.selectElement(null, "replace");
        if (hit?.id) {
          this.document.state.active = hit.id;
          this.document.state.selection = [hit.id];
          this.document.changed();
        }
      } else if (hit?.id) {
        this.callbacks.selectionChanged();
        this.document.selectObject(hit.id, down.shift);
      } else {
        this.callbacks.selectionChanged();
        this.document.selectObject(null);
      }
    });
    this.canvas.addEventListener("pointerleave", () => {
      if (this.gesture?.kind === "loopCut") return;
      this.pointerInside = false;
      if (this.tool === "loopCut") return;
      this.hover = null;
      this.hoverAxis = null;
      this.selectionPreview = [];
      this.loopCutHover = null;
      this.feedback();
      if (!this.gesture) disposeGroup(this.ghostGroup);
    });
    this.canvas.addEventListener("pointercancel", () => {
      this.down = null;
      this.cancel();
    });
    this.canvas.addEventListener("lostpointercapture", () => {
      this.stopFlight();
      if (this.gesture && !this.gesture.floating) this.cancel();
    });
    window.addEventListener("keyup", (event) => {
      if (event.key === "Alt" && !this.selectionAction) {
        this.selectionPreview = [];
        this.feedback();
      }
    });
    window.addEventListener("blur", () => {
      this.down = null;
      this.cancel();
    });
  }
}

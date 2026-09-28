// Viewport renderer. Look goals: solid volume (key + fill + hemisphere + GTAO), crisp screen-space edge lines
// (LineSegments2), infinite fading grid, and an always-on edit cage in Edit mode.
import * as THREE from 'three';
import { EffectComposer } from 'three/addons/postprocessing/EffectComposer.js';
import { RenderPass } from 'three/addons/postprocessing/RenderPass.js';
import { GTAOPass } from 'three/addons/postprocessing/GTAOPass.js';
import { OutputPass } from 'three/addons/postprocessing/OutputPass.js';
import { OutlinePass } from 'three/addons/postprocessing/OutlinePass.js';
import { SMAAPass } from 'three/addons/postprocessing/SMAAPass.js';
import { LineSegments2 } from 'three/addons/lines/LineSegments2.js';
import { LineSegmentsGeometry } from 'three/addons/lines/LineSegmentsGeometry.js';
import { LineMaterial } from 'three/addons/lines/LineMaterial.js';
import { triangulate } from '../geo/triangulate.js';
import { faceNormal } from '../geo/mesh.js';
import { MATERIALS } from '../doc.js';
import { uvFor } from '../geo/uv.js';
import { trimSheetTexture } from './trimsheet.js';
import { gridMaterial } from './grid.js';

const textures = new Map();
function materialTexture(name) {
  if (textures.has(name)) return textures.get(name);
  const spec = MATERIALS[name] || MATERIALS.Blockout;
  if (spec.hotspot) { const t = trimSheetTexture(); textures.set(name, t); return t; }
  const c = document.createElement('canvas');
  c.width = c.height = 256;
  const g = c.getContext('2d');
  g.fillStyle = spec.base; g.fillRect(0, 0, 256, 256);
  // Dev-texture look: 1 m tile, subtle 25 cm subdivisions, a darker border — readable scale on every face.
  // Quiet: 25 cm hairlines, a slightly darker 1 m border. Must never be mistaken for mesh edges.
  g.strokeStyle = '#000'; g.globalAlpha = 0.06; g.lineWidth = 2;
  for (let i = 64; i < 256; i += 64) { g.beginPath(); g.moveTo(i, 0); g.lineTo(i, 256); g.moveTo(0, i); g.lineTo(256, i); g.stroke(); }
  g.globalAlpha = 0.14; g.lineWidth = 3; g.strokeRect(1.5, 1.5, 253, 253);
  g.globalAlpha = 1;
  if (name === 'Brick') {
    g.globalAlpha = 0.5; g.strokeStyle = '#5d3326'; g.lineWidth = 3;
    for (let r = 0; r < 8; r++) {
      const y = r * 32; g.beginPath(); g.moveTo(0, y); g.lineTo(256, y); g.stroke();
      for (let x = (r % 2) * 32; x < 256; x += 64) { g.beginPath(); g.moveTo(x, y); g.lineTo(x, y + 32); g.stroke(); }
    }
  }
  const t = new THREE.CanvasTexture(c);
  t.wrapS = t.wrapT = THREE.RepeatWrapping;
  t.colorSpace = THREE.SRGBColorSpace;
  t.anisotropy = 8;
  textures.set(name, t);
  return t;
}

const surface = new Map();
// shade: 'solid' = clay with a faint material tint (reads volume, Blender Solid); 'material' = textured;
// 'wire' = invisible surface that still writes depth so edges occlude.
function surfaceMaterial(name, ghost, shade = 'material') {
  const key = `${name}|${ghost}|${shade}`;
  if (!surface.has(key)) {
    const spec = MATERIALS[name] || MATERIALS.Blockout;
    const clay = new THREE.Color('#a4a9ae').lerp(new THREE.Color(spec.base), 0.22);
    const m = new THREE.MeshStandardMaterial({
      map: shade === 'material' ? materialTexture(name) : null, color: shade === 'material' ? '#ffffff' : clay,
      roughness: shade === 'material' ? 0.92 : 0.8, metalness: 0,
      polygonOffset: true, polygonOffsetFactor: 1, polygonOffsetUnits: 1,
      transparent: ghost, opacity: ghost ? 0.18 : 1, depthWrite: !ghost, colorWrite: shade !== 'wire',
    });
    surface.set(key, m);
  }
  return surface.get(key);
}

function lineMaterial(color, width, opts = {}) {
  return new LineMaterial({ color, linewidth: width, transparent: true, opacity: opts.opacity ?? 1,
    depthTest: opts.depthTest ?? true, depthWrite: false, worldUnits: false, dashed: false });
}

export class Renderer {
  constructor(canvas) {
    this.canvas = canvas;
    this.gl = new THREE.WebGLRenderer({ canvas, antialias: false, powerPreference: 'high-performance' });
    this.gl.setPixelRatio(Math.min(window.devicePixelRatio, 2));
    this.gl.outputColorSpace = THREE.SRGBColorSpace;
    this.gl.toneMapping = THREE.NoToneMapping; // an editor viewport shows albedo * light, no filmic curve
    this.scene = new THREE.Scene();
    this.scene.background = new THREE.Color('#2b2d30');
    this.camera = new THREE.PerspectiveCamera(50, 1, 0.05, 2000);
    this.camera.up.set(0, 0, 1);

    // Studio lighting that follows the view (like Blender Solid): every face reads the same from any angle,
    // interiors never blow out. The hemisphere keeps a world up/down cue so floors and walls stay distinct.
    this.scene.add(new THREE.HemisphereLight('#eef3f8', '#3a3631', 1.35));
    const key = new THREE.DirectionalLight('#fff4e8', 1.35);
    const fill = new THREE.DirectionalLight('#c9d6ff', 0.55);
    this.scene.add(key, fill);
    this.key = key; this.fill = fill;
    this.keyView = new THREE.Vector3(-0.42, 0.58, 0.7).normalize();
    this.fillView = new THREE.Vector3(0.6, -0.35, 0.72).normalize();

    this.grid = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), gridMaterial());
    this.grid.frustumCulled = false;
    this.grid.renderOrder = -1;
    this.scene.add(this.grid);

    this.world = new THREE.Group();    // solid geometry (goes through AO)
    this.lines = new THREE.Group();    // object outlines and edit cage
    this.overlay = new THREE.Group();  // selection highlights, gizmo, previews (drawn last, no AO)
    this.scene.add(this.world, this.lines);
    this.overlayScene = new THREE.Scene();
    this.overlayScene.add(this.overlay);

    this.composer = new EffectComposer(this.gl);
    this.composer.addPass(new RenderPass(this.scene, this.camera));
    this.gtao = new GTAOPass(this.scene, this.camera, 1, 1);
    // Contact shadows in corners and where blocks meet the floor: the cue that makes blockouts read as solid.
    this.gtao.updateGtaoMaterial({ radius: 1.1, distanceExponent: 1.6, thickness: 2.2, scale: 1.6, samples: 16, distanceFallOff: 1 });
    this.gtao.updatePdMaterial({ lumaPhi: 10, depthPhi: 2, normalPhi: 3, radius: 5, rings: 2, samples: 16 });
    this.gtao.blendIntensity = 1;
    // Invisible ground: writes depth into the AO G-buffer only, so blocks get contact shadows on the floor.
    this.ground = new THREE.Mesh(new THREE.PlaneGeometry(4000, 4000), new THREE.MeshBasicMaterial({ colorWrite: false, depthWrite: false }));
    this.ground.renderOrder = -2;
    this.scene.add(this.ground);
    // The grid is a screen quad; keep it out of the AO G-buffer.
    const hide = this.gtao._overrideVisibility.bind(this.gtao);
    // Also hide the edge lines: LineSegments2 is a Mesh (not isLine), so GTAO would draw its raw template quad
    // at the origin into the G-buffer and paint a black square of fake occlusion on the ground.
    this.gtao._overrideVisibility = () => {
      hide();
      for (const node of [this.grid, this.lines]) if (node.visible) { node.visible = false; this.gtao._visibilityCache.push(node); }
    };
    // OutlinePass renders the scene too; keep the line layer out of its depth pass for the same reason.
    this.lines.layers.disableAll();
    this.lines.layers.enable(0);
    this.composer.addPass(this.gtao);
    // Selection silhouette (Object level): one clean outline around the whole object, like every editor,
    // instead of highlighting every internal edge.
    this.outline = new OutlinePass(new THREE.Vector2(1, 1), this.scene, this.camera);
    this.outline.visibleEdgeColor.set('#f58020');
    this.outline.hiddenEdgeColor.set('#5a2c08');
    this.outline.edgeStrength = 6; this.outline.edgeThickness = 1; this.outline.edgeGlow = 0; this.outline.downSampleRatio = 1;
    this.composer.addPass(this.outline);
    this.composer.addPass(new OutputPass());
    this.smaa = new SMAAPass();
    this.composer.addPass(this.smaa);
    this.lineMats = [];
    this.size = { w: 1, h: 1 };
    this.depthOnly = new THREE.MeshBasicMaterial({ colorWrite: false, side: THREE.DoubleSide,
      polygonOffset: true, polygonOffsetFactor: 2, polygonOffsetUnits: 4 });
  }

  resize(w, h) {
    this.size = { w, h };
    this.gl.setSize(w, h, false);
    this.composer.setSize(w, h);
    this.camera.aspect = w / h;
    this.camera.updateProjectionMatrix();
    const px = this.gl.getPixelRatio();
    for (const m of this.lineMats) m.resolution.set(w * px, h * px);
  }

  track(mat) { const px = this.gl.getPixelRatio(); mat.resolution.set(this.size.w * px, this.size.h * px); this.lineMats.push(mat); return mat; }

  clear(group) {
    for (const child of [...group.children]) {
      group.remove(child);
      child.traverse?.(n => { n.geometry?.dispose?.(); if (n.material && this.lineMats.includes(n.material)) { n.material.dispose(); this.lineMats.splice(this.lineMats.indexOf(n.material), 1); } });
    }
  }

  // Build solid meshes (one THREE.Mesh per object, material groups per face material) + face index lookup.
  buildObject(o, worldVerts, ghost, shade = 'material') {
    const tris = triangulate(o.mesh);
    // Dense organic meshes (terrain, sculpted) shade with smooth vertex normals so hills read; hard-surface
    // blockouts keep flat face normals so every face is crisp. Smooth when faces meet at shallow angles.
    const smooth = o.mesh.f.length > 200 && /Terrain|Sphere/.test(o.name);
    let vn = null;
    if (smooth) {
      vn = worldVerts.map(() => [0, 0, 0]);
      for (const f of o.mesh.f) { const fn = faceNormal({ v: worldVerts }, f); for (const i of f.v) { vn[i][0] += fn[0]; vn[i][1] += fn[1]; vn[i][2] += fn[2]; } }
      vn = vn.map(v => { const l = Math.hypot(...v) || 1; return v.map(x => x / l); });
    }
    const byMat = new Map();
    for (const { t, fi } of tris) {
      const m = o.mesh.f[fi].m || 'Blockout';
      if (!byMat.has(m)) byMat.set(m, []);
      byMat.get(m).push({ t, fi });
    }
    const pos = [], nrm = [], uv = [], faceOf = [];
    const groups = [];
    let start = 0;
    const mats = [];
    for (const [m, list] of byMat) {
      const scale = (MATERIALS[m] || MATERIALS.Blockout).scale;
      for (const { t, fi } of list) {
        const face = o.mesh.f[fi];
        // World-aligned UV (D50): project by the dominant axis of the world-space normal.
        const wf = { v: face.v };
        const n = faceNormal({ v: worldVerts }, wf);
        // Per-face UV settings (face.uv) override the world-aligned default (D50).
        const spec2 = MATERIALS[face.m] || MATERIALS.Blockout;
        const uvs = uvFor(o.mesh, face, face.uv || (spec2.hotspot ? { mode: 'hotspot' } : undefined), worldVerts, scale);
        const idx = t.map(vi => face.v.indexOf(vi));
        t.forEach((vi, k) => { const p = worldVerts[vi]; pos.push(...p); nrm.push(...(vn ? vn[vi] : n)); uv.push(...uvs[idx[k]]); });
        faceOf.push(fi);
      }
      groups.push({ start, count: list.length * 3, mi: mats.length });
      mats.push(surfaceMaterial(m, ghost, shade));
      start += list.length * 3;
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(pos, 3));
    geo.setAttribute('normal', new THREE.Float32BufferAttribute(nrm, 3));
    geo.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
    for (const g of groups) geo.addGroup(g.start, g.count, g.mi);
    const mesh = new THREE.Mesh(geo, mats);
    mesh.userData = { id: o.id, faceOf };
    return mesh;
  }

  segments(pairs, color, width, opts) {
    if (!pairs.length) return null;
    const geo = new LineSegmentsGeometry();
    geo.setPositions(pairs.flat(2));
    const line = new LineSegments2(geo, this.track(lineMaterial(color, width, opts)));
    line.renderOrder = opts?.order ?? 2;
    return line;
  }

  points(list, color, size, opts = {}) {
    if (!list.length) return null;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.Float32BufferAttribute(list.flat(), 3));
    const mat = new THREE.PointsMaterial({ color, size, sizeAttenuation: false, depthTest: opts.depthTest ?? true,
      transparent: true, map: dotTexture(), alphaTest: 0.5 });
    const p = new THREE.Points(geo, mat);
    p.renderOrder = opts.order ?? 3;
    return p;
  }

  updateLights() {
    // Follow the view horizontally but always come from above, so tops read brightest from any angle.
    const k = this.keyView.clone().applyQuaternion(this.camera.quaternion);
    k.z = Math.abs(k.z) + 0.55; this.key.position.copy(k.normalize());
    const f = this.fillView.clone().applyQuaternion(this.camera.quaternion);
    f.z = Math.abs(f.z) * 0.4 + 0.2; this.fill.position.copy(f.normalize());
  }

  render(ao = true) {
    this.updateLights();
    this.grid.material.uniforms.uCam.value.copy(this.camera.position);
    this.camera.updateMatrixWorld();
    this.grid.material.uniforms.uViewProj.value.multiplyMatrices(this.camera.projectionMatrix, this.camera.matrixWorldInverse);
    this.gtao.enabled = ao;
    this.composer.render();
    // Overlays need the solids' depth (composer output has none): depth-only pre-pass of occluders on layer 1,
    // pushed back slightly so lines and points lying on a surface win. depthTest:false overlays ignore it.
    this.gl.autoClear = false;
    this.gl.clearDepth();
    this.camera.layers.set(1);
    this.scene.overrideMaterial = this.depthOnly;
    const bg = this.scene.background; this.scene.background = null;
    this.gl.render(this.scene, this.camera);
    this.scene.background = bg;
    this.scene.overrideMaterial = null;
    this.camera.layers.set(0);
    this.gl.render(this.overlayScene, this.camera);
    this.gl.autoClear = true;
  }
}

let dot = null;
function dotTexture() {
  if (dot) return dot;
  const c = document.createElement('canvas');
  c.width = c.height = 32;
  const g = c.getContext('2d');
  g.fillStyle = '#fff'; g.fillRect(6, 6, 20, 20);
  dot = new THREE.CanvasTexture(c);
  return dot;
}

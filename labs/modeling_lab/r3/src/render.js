import * as THREE from '/vendor/three.module.js';
import { triangulateFace } from './triangulate.js';
import { faceNormal } from './mesh.js';
import { groundPoint, pickFace, wallPoint } from './pick.js';

const palette = {
  'Blockout Grey': ['#69737a', '#747e84'],
  Concrete: ['#777a76', '#898b86'],
  'Floor Tile': ['#656f73', '#899399'],
  'Trim Orange': ['#b76d2a', '#d48735'],
};

function texture(name) {
  const canvas = document.createElement('canvas');
  canvas.width = canvas.height = 128;
  const context = canvas.getContext('2d');
  const colors = palette[name] || palette['Blockout Grey'];
  context.fillStyle = colors[0];
  context.fillRect(0, 0, 128, 128);
  context.fillStyle = colors[1];
  context.fillRect(0, 0, 64, 64);
  context.fillRect(64, 64, 64, 64);
  const result = new THREE.CanvasTexture(canvas);
  result.wrapS = result.wrapT = THREE.RepeatWrapping;
  result.colorSpace = THREE.SRGBColorSpace;
  return result;
}

function faceGeometry(mesh, face) {
  const position = [], uv = [];
  const normal = faceNormal(mesh, face);
  const axis = normal.map(Math.abs).indexOf(Math.max(...normal.map(Math.abs)));
  for (const triangle of triangulateFace(mesh, face)) {
    for (const index of triangle) {
      const point = mesh.vertices[index];
      position.push(...point);
      uv.push(...(axis === 0 ? [point[1], point[2]] : axis === 1 ? [point[0], point[2]] : [point[0], point[1]]));
    }
  }
  const geometry = new THREE.BufferGeometry();
  geometry.setAttribute('position', new THREE.Float32BufferAttribute(position, 3));
  geometry.setAttribute('uv', new THREE.Float32BufferAttribute(uv, 2));
  geometry.computeVertexNormals();
  return geometry;
}

function faceEdges(mesh, face, color, dashed = false) {
  const points = face.verts.map(index => new THREE.Vector3(...mesh.vertices[index]));
  points.push(points[0].clone());
  const material = dashed ? new THREE.LineDashedMaterial({ color, dashSize: 0.1, gapSize: 0.07,
    transparent: true, opacity: 0.5, depthTest: false }) :
    new THREE.LineBasicMaterial({ color, depthTest: true, linewidth: 2 });
  const line = new THREE.Line(new THREE.BufferGeometry().setFromPoints(points), material);
  if (dashed) line.computeLineDistances();
  line.renderOrder = 4;
  return line;
}

function visibleEdge(mesh, a, b, color) {
  const start = new THREE.Vector3(...mesh.vertices[a]);
  const end = new THREE.Vector3(...mesh.vertices[b]);
  const direction = end.clone().sub(start);
  const material = new THREE.MeshBasicMaterial({ color, depthTest: true, depthWrite: false });
  const line = new THREE.Mesh(new THREE.CylinderGeometry(0.025, 0.025, direction.length(), 4), material);
  line.position.copy(start).add(end).multiplyScalar(0.5);
  line.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), direction.normalize());
  line.renderOrder = 3;
  return line;
}

export class Viewport {
  constructor(host) {
    this.host = host;
    this.renderer = new THREE.WebGLRenderer({ canvas: document.querySelector('#viewport'), antialias: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.renderer.setClearColor('#393c3e');
    this.canvas = this.renderer.domElement;
    this.camera = new THREE.PerspectiveCamera(48, 1, 0.05, 1000);
    this.camera.up.set(0, 0, 1);
    this.target = new THREE.Vector3(2, 3.2, 1.2);
    this.camera.position.set(9, -9, 7);
    this.camera.lookAt(this.target);
    this.speed = 1;
    this.materials = Object.fromEntries(Object.keys(palette).map(name => [name,
      new THREE.MeshLambertMaterial({ map: texture(name), side: THREE.DoubleSide })]));
    this.scene = new THREE.Scene();
    this.scene.add(new THREE.AmbientLight('#ffffff', 1.1));
    const sun = new THREE.DirectionalLight('#ffffff', 1.6);
    sun.position.set(-3, -6, 12);
    this.scene.add(sun);
    this.content = new THREE.Group();
    this.scene.add(this.content);
    this.faceMeshes = [];
    this.drawGrid();
    new ResizeObserver(() => this.resize()).observe(host);
    this.resize();
  }

  drawGrid() {
    const positions = [];
    for (let i = -500; i <= 500; i++) {
      const value = i * 0.16;
      positions.push(-80, value, 0, 80, value, 0, value, -80, 0, value, 80, 0);
    }
    const geometry = new THREE.BufferGeometry();
    geometry.setAttribute('position', new THREE.Float32BufferAttribute(positions, 3));
    const grid = new THREE.LineSegments(geometry, new THREE.LineBasicMaterial({ color: '#51585b',
      transparent: true, opacity: 0.32 }));
    this.scene.add(grid);
  }

  resize() {
    const width = this.host.clientWidth, height = this.host.clientHeight;
    if (!width || !height) return;
    this.renderer.setSize(width, height);
    this.camera.aspect = width / height;
    this.camera.updateProjectionMatrix();
    this.draw();
  }

  show(sceneData, options = {}) {
    this.content.traverse(child => {
      child.geometry?.dispose();
      if (child.isLine || child.isMesh && !Object.values(this.materials).includes(child.material)) {
        child.material.dispose();
      }
    });
    this.content.clear();
    this.faceMeshes = [];
    for (const object of sceneData.objects) {
      const selected = sceneData.selectedObjectIds.includes(object.id);
      const drawnEdges = new Set();
      object.mesh.faces.forEach((face, faceIndex) => {
        const surface = new THREE.Mesh(faceGeometry(object.mesh, face),
          this.materials[face.material] || this.materials['Blockout Grey']);
        surface.userData = { objectId: object.id, faceIndex };
        this.content.add(surface);
        this.faceMeshes.push(surface);
        const selectedFace = sceneData.selectedFaces.some(item => item.objectId === object.id &&
          item.faceIndex === faceIndex);
        const hovered = options.hover && options.hover.objectId === object.id &&
          options.hover.faceIndex === faceIndex;
        if (hovered) {
          const highlight = new THREE.Mesh(faceGeometry(object.mesh, face),
            new THREE.MeshBasicMaterial({ color: options.hover.invalid ? 0xe1645c : 0xf6a64a,
              transparent: true, opacity: 0.28, depthWrite: false, side: THREE.DoubleSide }));
          highlight.renderOrder = 2;
          this.content.add(highlight);
        }
        if (selected || selectedFace || hovered) {
          for (let index = 0; index < face.verts.length; index++) {
            const a = face.verts[index], b = face.verts[(index + 1) % face.verts.length];
            const key = [a, b].sort((left, right) => left - right).join(':');
            if (drawnEdges.has(key)) continue;
            drawnEdges.add(key);
            this.content.add(visibleEdge(object.mesh, a, b,
              hovered ? options.hover.invalid ? 0xe1645c : 0xf3bf73 : 0xf58020));
          }
        }
        if (options.innerLines && faceIndex >= 6 && faceIndex < 12) {
          this.content.add(faceEdges(object.mesh, face, 0xffffff, true));
        }
        if (options.tris) {
          for (const triangle of triangulateFace(object.mesh, face)) {
            this.content.add(faceEdges(object.mesh, { verts: triangle }, 0x1d262a));
          }
        }
      });
    }
    this.draw();
  }

  draw() { this.renderer.render(this.scene, this.camera); }
  project(point) {
    const projected = new THREE.Vector3(...point).project(this.camera);
    return { x: (projected.x + 1) * this.host.clientWidth / 2,
      y: (1 - projected.y) * this.host.clientHeight / 2 };
  }
  pick(x, y) { return pickFace(this.camera, this.canvas, this.faceMeshes, x, y); }
  ground(x, y) { return groundPoint(this.camera, this.canvas, x, y); }
  wall(x, y, normal, origin) { return wallPoint(this.camera, this.canvas, x, y, normal, origin); }

  frame(sceneData) {
    const selected = sceneData.objects.filter(object => sceneData.selectedObjectIds.includes(object.id));
    if (!selected.length) return;
    const facePoints = sceneData.selectedFaces.flatMap(selection => {
      const object = selected.find(item => item.id === selection.objectId);
      const face = object?.mesh.faces[selection.faceIndex];
      return face ? face.verts.map(index => object.mesh.vertices[index]) : [];
    });
    const all = facePoints.length ? facePoints : selected.flatMap(object => object.mesh.vertices);
    const center = new THREE.Vector3(...[0, 1, 2].map(axis =>
      (Math.min(...all.map(point => point[axis])) + Math.max(...all.map(point => point[axis]))) / 2));
    const size = Math.max(...[0, 1, 2].map(axis =>
      Math.max(...all.map(point => point[axis])) - Math.min(...all.map(point => point[axis]))));
    const direction = this.camera.position.clone().sub(this.target).normalize();
    this.target.copy(center);
    this.camera.position.copy(center).addScaledVector(direction, Math.max(4, size * 2.8));
    this.camera.lookAt(this.target);
    this.draw();
  }
}

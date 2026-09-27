import * as THREE from '/vendor/three.module.js';
import { triangulateFace } from './triangulate.js';
import { faceNormal } from './mesh.js';
import { worldMesh } from './transform.js';
import { groundPoint, pickFace, wallPoint } from './pick.js';
import { edges } from './selection.js';

const palette = {
  'Blockout Grey': ['#999fa3', '#a2a8ac'],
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
  const material = dashed ? new THREE.LineDashedMaterial({ color, dashSize: 0.12, gapSize: 0.08,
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

function componentEdge(mesh, a, b, color, pixels, camera, height) {
  const line = visibleEdge(mesh, a, b, color);
  line.userData.screenPixels = pixels;
  const distance = camera.position.distanceTo(line.position);
  const units = 2 * distance * Math.tan(camera.fov * Math.PI / 360) / height;
  line.scale.set(pixels * units / 0.05, 1, pixels * units / 0.05);
  return line;
}

export class Viewport {
  constructor(host) {
    this.host = host;
    this.renderer = new THREE.WebGLRenderer({ canvas: document.querySelector('#viewport'), antialias: true });
    this.renderer.setPixelRatio(Math.min(devicePixelRatio, 2));
    this.renderer.setClearColor('#3a3d40');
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
    this.scene.add(new THREE.HemisphereLight('#ffffff', '#40484e', 0.65));
    const sun = new THREE.DirectionalLight('#ffffff', 1.9);
    sun.position.set(7, -5.5, 18);
    this.scene.add(sun);
    this.content = new THREE.Group();
    this.scene.add(this.content);
    this.faceMeshes = [];
    this.drawGrid(0.16);
    new ResizeObserver(() => this.resize()).observe(host);
    this.resize();
  }

  drawGrid(step) {
    if (this.grid) {
      this.grid.material.uniforms.gridStep.value = step;
      this.draw();
      return;
    }
    const material = new THREE.ShaderMaterial({
      uniforms: { gridStep: { value: step } },
      vertexShader: `
        varying vec3 worldPoint;
        void main() {
          vec4 positionWorld = modelMatrix * vec4(position, 1.0);
          worldPoint = positionWorld.xyz;
          gl_Position = projectionMatrix * viewMatrix * positionWorld;
        }
      `,
      fragmentShader: `
        uniform float gridStep;
        varying vec3 worldPoint;
        float gridLine(float step) {
          vec2 coordinate = worldPoint.xy / step;
          vec2 pixelWidth = max(fwidth(coordinate), vec2(0.0001));
          vec2 distanceToLine = abs(fract(coordinate + 0.5) - 0.5);
          vec2 line = 1.0 - smoothstep(vec2(0.0), pixelWidth, distanceToLine);
          vec2 resolution = 1.0 - smoothstep(vec2(0.2), vec2(0.45), pixelWidth);
          return max(line.x * resolution.x, line.y * resolution.y);
        }
        float axisLine(float coordinate) {
          float pixelWidth = max(fwidth(coordinate), 0.0001);
          float coverage = 1.0 - smoothstep(0.0, pixelWidth, abs(coordinate));
          return coverage * min(1.0, 0.03 / pixelWidth);
        }
        void main() {
          float distanceFromCamera = distance(worldPoint.xy, cameraPosition.xy);
          float minor = gridLine(gridStep) * (1.0 - smoothstep(3.0, 6.0, distanceFromCamera));
          float major = gridLine(1.0) * (1.0 - smoothstep(25.0, 40.0, distanceFromCamera));
          float axisFade = 1.0 - smoothstep(45.0, 70.0, distanceFromCamera);
          float xAxis = axisLine(worldPoint.y) * axisFade;
          float yAxis = axisLine(worldPoint.x) * axisFade;
          vec3 color = vec3(0.48, 0.53, 0.56);
          float opacity = max(minor * 0.58, major * 0.74);
          if (xAxis > 0.0) {
            color = vec3(0.82, 0.27, 0.24);
            opacity = max(opacity, xAxis * 0.9);
          }
          if (yAxis > 0.0) {
            color = vec3(0.28, 0.47, 0.87);
            opacity = max(opacity, yAxis * 0.9);
          }
          gl_FragColor = vec4(color, opacity);
        }
      `,
      transparent: true, depthTest: true, depthWrite: false, side: THREE.DoubleSide,
    });
    this.grid = new THREE.Mesh(new THREE.PlaneGeometry(1800, 1800), material);
    this.grid.renderOrder = -1;
    this.scene.add(this.grid);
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
    if ('focus' in options) this.focus = options.focus;
    this.content.traverse(child => {
      child.geometry?.dispose();
      if (child.isLine || child.isPoints || child.isMesh && !Object.values(this.materials).includes(child.material)) {
        child.material.dispose();
      }
    });
    this.content.clear();
    this.faceMeshes = [];
    for (const object of sceneData.objects) {
      const focusGhost = this.focus && !this.focus.ids.includes(object.id);
      const modelingGhost = options.selection?.participants && !options.selection.participants.includes(object.id);
      const ghost = focusGhost || modelingGhost;
      if (focusGhost && this.focus.mode === 'hide') continue;
      const mesh = worldMesh(object);
      const selected = Boolean(options.selection?.objectSelection?.ids.includes(object.id));
      const objectHovered = options.hover?.objectId === object.id;
      const drawnEdges = new Set();
      mesh.faces.forEach((face, faceIndex) => {
        const baseMaterial = this.materials[face.material] || this.materials['Blockout Grey'];
        const translucent = options.hollowPreview?.includes(object.id) && faceIndex < 6;
        const material = ghost ? new THREE.MeshBasicMaterial({ color: 0x888888, transparent: true,
          opacity: 0.25, depthTest: true, depthWrite: false, side: THREE.DoubleSide }) :
          translucent ? baseMaterial.clone() : baseMaterial;
        if (translucent) {
          material.transparent = true;
          material.opacity = 0.35;
          material.depthWrite = false;
        }
        const surface = new THREE.Mesh(faceGeometry(mesh, face), material);
        surface.userData = { objectId: object.id, faceIndex };
        this.content.add(surface);
        if (!ghost) this.faceMeshes.push(surface);
        const component = options.selection?.componentSelection;
        const selectedFace = component?.mode === 'face' &&
          Boolean(component.byObject[object.id]?.faces.includes(faceIndex));
        const faceHovered = objectHovered && options.hover.faceIndex === faceIndex;
        const hovered = options.selection?.objectSelection ? objectHovered : faceHovered;
        if (selectedFace && !ghost) {
          const selectedFill = new THREE.Mesh(faceGeometry(mesh, face),
            new THREE.MeshBasicMaterial({ color: 0xf58020, transparent: true, opacity: 0.3,
              depthWrite: false, polygonOffset: true, polygonOffsetFactor: -1, side: THREE.DoubleSide }));
          selectedFill.renderOrder = 2;
          selectedFill.userData.role = 'component-selection';
          this.content.add(selectedFill);
        }
        if (faceHovered && options.selection?.componentSelection && !ghost) {
          const highlight = new THREE.Mesh(faceGeometry(mesh, face),
            new THREE.MeshBasicMaterial({ color: options.hover.invalid ? 0xe1645c : 0xf2c94c,
              transparent: true, opacity: 0.25, depthWrite: false, side: THREE.DoubleSide,
              polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2 }));
          highlight.renderOrder = 2;
          highlight.userData.role = 'face-hover';
          this.content.add(highlight);
        }
        if (!ghost && (selected || selectedFace || hovered)) {
          for (let index = 0; index < face.verts.length; index++) {
            const a = face.verts[index], b = face.verts[(index + 1) % face.verts.length];
            const key = [a, b].sort((left, right) => left - right).join(':');
            if (drawnEdges.has(key)) continue;
            drawnEdges.add(key);
            const edgeColor = selected ?
              object.id === sceneData.objectSelection.primaryId ? 0xf58020 : 0xb8661f :
              hovered ? options.hover.invalid ? 0xe1645c : 0xf3bf73 :
              object.id === component?.activeObjectId && faceIndex === component.byObject[object.id]?.faces.at(-1)
                ? 0xffb060 : 0xf58020;
            this.content.add(visibleEdge(mesh, a, b, edgeColor));
          }
        }
        if (options.innerLines?.includes(object.id) && faceIndex >= 6 && faceIndex < 12) {
          this.content.add(faceEdges(mesh, face, 0xffffff, true));
        }
        if (options.tris) {
          for (const triangle of triangulateFace(mesh, face)) {
            this.content.add(faceEdges(mesh, { verts: triangle }, 0x1d262a));
          }
        }
      });
      const selection = options.selection?.componentSelection;
      if (!ghost && selection) {
        for (const key of edges(mesh)) {
          const [a, b] = key.split(':').map(Number);
          const line = componentEdge(mesh, a, b, 0x1d262a, 1, this.camera, this.canvas.clientHeight);
          line.userData.role = 'component-topology';
          this.content.add(line);
        }
      }
      if (!ghost && selection?.mode === 'vertex') {
        const chosen = selection.byObject[object.id]?.vertices || [];
        const hovered = options.hover?.kind === 'vertex' && options.hover.objectId === object.id;
        const indices = mesh.vertices.keys();
        for (const index of indices) {
          const point = mesh.vertices[index];
          if (!point) continue;
          const active = object.id === selection.activeObjectId && index === chosen.at(-1);
          const isHover = hovered && options.hover.index === index;
          const selected = chosen.includes(index);
          const color = isHover ? 0xf2c94c : active ? 0xffb060 : selected ? 0xf58020 : 0x1d262a;
          const dot = new THREE.Points(new THREE.BufferGeometry().setFromPoints([new THREE.Vector3(...point)]),
            new THREE.PointsMaterial({ color, size: isHover ? 8 : 6,
              sizeAttenuation: false, depthTest: true, depthWrite: false }));
          dot.material.onBeforeCompile = shader => {
            shader.vertexShader = shader.vertexShader.replace('#include <project_vertex>',
              '#include <project_vertex>\n gl_Position.z -= 0.00001 * gl_Position.w;');
          };
          dot.renderOrder = 4;
          dot.userData.role = isHover ? 'component-hover' : selected ? 'component-selection' : 'component-topology';
          this.content.add(dot);
        }
      }
      if (!ghost && selection?.mode === 'edge') {
        const chosen = selection.byObject[object.id]?.edges || [];
        const hovered = options.hover?.kind === 'edge' && options.hover.objectId === object.id;
        const keys = new Set([...chosen, ...(hovered ? [options.hover.key] : [])]);
        for (const key of keys) {
          const [a, b] = key.split(':').map(Number);
          if (!mesh.vertices[a] || !mesh.vertices[b]) continue;
          const active = object.id === selection.activeObjectId && key === chosen.at(-1);
          const color = hovered && options.hover.key === key ? 0xf2c94c : active ? 0xffb060 : 0xf58020;
          const line = componentEdge(mesh, a, b, color, hovered && options.hover.key === key ? 3 : 2,
            this.camera, this.canvas.clientHeight);
          line.userData.role = hovered && options.hover.key === key ? 'component-hover' : 'component-selection';
          this.content.add(line);
        }
      }
    }
    this.draw();
  }

  draw() {
    for (const child of this.content.children) if (child.userData.screenPixels) {
      const distance = this.camera.position.distanceTo(child.position);
      const units = 2 * distance * Math.tan(this.camera.fov * Math.PI / 360) / this.canvas.clientHeight;
      const scale = child.userData.screenPixels * units / 0.05;
      child.scale.set(scale, 1, scale);
    }
    this.onBeforeDraw?.(); this.renderer.render(this.scene, this.camera); this.onDraw?.();
  }
  project(point) {
    const projected = new THREE.Vector3(...point).project(this.camera);
    return { x: (projected.x + 1) * this.host.clientWidth / 2,
      y: (1 - projected.y) * this.host.clientHeight / 2 };
  }
  pick(x, y) { return pickFace(this.camera, this.canvas, this.faceMeshes, x, y); }
  ground(x, y) { return groundPoint(this.camera, this.canvas, x, y); }
  wall(x, y, normal, origin) { return wallPoint(this.camera, this.canvas, x, y, normal, origin); }

  frame(all) {
    if (!all.length) return;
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

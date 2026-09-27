import * as THREE from '/vendor/three.module.js';
import { clone } from './mesh.js';
import { Gizmo } from './gizmo.js';
import { worldMesh } from './transform.js';

const degrees = value => value * 180 / Math.PI;
const radians = value => value * Math.PI / 180;
const axisVector = axis => new THREE.Vector3(axis === 'x' ? 1 : 0,
  axis === 'y' ? 1 : 0, axis === 'z' ? 1 : 0);

export class Arrange {
  constructor(app) {
    this.app = app;
    this.tool = 'select';
    this.space = 'world';
    this.focusMode = 'hide';
    this.focusIds = null;
    this.savedView = null;
    this.drag = null;
    this.gizmo = new Gizmo(app.view);
  }

  pickable(object) { return !this.focusIds || this.focusIds.includes(object.id); }
  visible(object) { return this.pickable(object) || this.focusMode === 'ghost'; }

  setTool(tool) {
    if (this.app.verb.active) return;
    this.app.freezeLastOperation();
    this.tool = tool;
    this.app.setStatus(this.app.idleStatus);
    this.app.refresh();
  }

  setSpace(space) {
    if (this.app.verb.active) return;
    this.space = space;
    this.app.refresh();
  }

  selectMany(ids, additive = false) {
    this.app.changeSelection(scene => {
      scene.objectSelection.ids = additive
        ? [...new Set([...scene.objectSelection.ids, ...ids])] : [...ids];
      scene.objectSelection.primaryId = ids.at(-1) || (additive ? scene.objectSelection.primaryId : null);
    });
  }

  selectAll() {
    this.selectMany(this.app.scene.objects.filter(object => this.pickable(object)).map(object => object.id));
  }

  deleteSelected() {
    const ids = this.app.scene.objectSelection.ids;
    if (!ids.length) { this.app.setStatus('Delete · nothing selected'); return; }
    const before = clone(this.app.scene);
    this.app.scene.objects = this.app.scene.objects.filter(object => !ids.includes(object.id));
    if (this.focusIds) {
      this.focusIds = this.focusIds.filter(id => !ids.includes(id));
      if (!this.focusIds.length) this.exitFocus();
    }
    this.app.scene.objectSelection.ids = [];
    for (const id of ids) delete this.app.scene.componentSelection.byObject[id];
    if (ids.includes(this.app.scene.componentSelection.activeObjectId)) {
      this.app.scene.componentSelection.activeObjectId = null;
    }
    this.app.scene.objectSelection.primaryId = null;
    this.app.freezeLastOperation();
    this.app.history.push(before, this.app.scene, 'object', 'Delete', this.app.level);
    this.app.setStatus('Delete');
    this.app.refresh();
  }

  duplicate() {
    const originals = this.app.scene.objects.filter(object =>
      this.app.scene.objectSelection.ids.includes(object.id));
    if (!originals.length) return;
    const before = clone(this.app.scene);
    const copies = originals.map(original => {
      const copy = clone(original);
      const number = this.app.scene.nextBlockId++;
      copy.id = `block-${number}`;
      copy.name = `Block_${String(number).padStart(2, '0')}`;
      copy.transform.position[0] += this.app.snapSize;
      return copy;
    });
    this.app.scene.objects.push(...copies);
    this.app.scene.objectSelection.ids = copies.map(copy => copy.id);
    this.app.scene.objectSelection.primaryId = copies.at(-1).id;
    this.app.freezeLastOperation();
    this.app.history.push(before, this.app.scene, 'object', 'Duplicate', this.app.level);
    this.app.setStatus('Duplicate');
    this.app.refresh();
  }

  toggleFocus() {
    if (this.focusIds) this.exitFocus();
    else if (!this.app.scene.objectSelection.ids.length) {
      this.app.setStatus('Focus · nothing selected'); return;
    } else {
      // D88: entering focus remembers the whole view; leaving it puts the camera back exactly.
      this.savedView = { position: this.app.view.camera.position.clone(), target: this.app.view.target.clone() };
      this.focusIds = [...this.app.scene.objectSelection.ids];
    }
    this.app.refresh();
  }

  exitFocus() {
    this.focusIds = null;
    if (!this.savedView) return;
    this.app.view.camera.position.copy(this.savedView.position);
    this.app.view.target.copy(this.savedView.target);
    this.app.view.camera.lookAt(this.app.view.target);
    this.savedView = null;
  }

  focusCenter() {
    if (!this.focusIds) return null;
    const points = this.app.scene.objects.filter(object => this.focusIds.includes(object.id))
      .flatMap(object => worldMesh(object).vertices);
    if (!points.length) return null;
    return new THREE.Vector3(...[0, 1, 2].map(axis =>
      (Math.min(...points.map(point => point[axis])) + Math.max(...points.map(point => point[axis]))) / 2));
  }

  setFocusMode(mode) {
    this.focusMode = mode;
    this.app.refresh();
  }

  reconcileFocus() {
    if (!this.focusIds) return;
    this.focusIds = this.focusIds.filter(id => this.app.scene.objects.some(object => object.id === id));
    if (!this.focusIds.length) this.exitFocus();
  }

  basis(axis) {
    return axisVector(axis).applyQuaternion(this.gizmo.group.quaternion).normalize();
  }

  startDrag(hit, x, y) {
    if (!hit || !this.gizmo.center) return false;
    this.app.freezeLastOperation();
    this.drag = { hit, x, y, before: clone(this.app.scene), center: [...this.gizmo.center],
      rotation: this.gizmo.group.quaternion.clone(), screen: this.app.view.project(this.gizmo.center) };
    return true;
  }

  projectedAmounts(axes, dx, dy) {
    const drag = this.drag;
    const basis = [...axes].map(axis => axisVector(axis).applyQuaternion(drag.rotation));
    const amounts = basis.map(() => 0);
    const project = values => {
      const point = new THREE.Vector3(...drag.center);
      basis.forEach((axis, index) => point.addScaledVector(axis, values[index]));
      return this.app.view.project(point.toArray());
    };
    for (let iteration = 0; iteration < 6; iteration++) {
      const current = project(amounts);
      const errorX = drag.screen.x + dx - current.x;
      const errorY = drag.screen.y + dy - current.y;
      const derivatives = basis.map((_, index) => {
        const probe = [...amounts];
        probe[index] += 0.01;
        const next = project(probe);
        return [(next.x - current.x) / 0.01, (next.y - current.y) / 0.01];
      });
      if (basis.length === 1) {
        const [vx, vy] = derivatives[0];
        amounts[0] += (errorX * vx + errorY * vy) / (vx * vx + vy * vy || 1);
      } else {
        const [[ax, ay], [bx, by]] = derivatives;
        const determinant = ax * by - bx * ay || 1;
        amounts[0] += (errorX * by - errorY * bx) / determinant;
        amounts[1] += (ax * errorY - ay * errorX) / determinant;
      }
    }
    return amounts;
  }

  updateDrag(x, y, ctrl, shift) {
    const drag = this.drag;
    if (!drag) return false;
    const { hit } = drag;
    const dx = x - drag.x, dy = y - drag.y;
    const fine = shift ? 0.1 : 1;
    const snap = (value, step) => ctrl || !this.app.snap ? value : Math.round(value / step) * step;
    const scene = clone(drag.before);
    const selected = scene.objects.filter(object => scene.objectSelection.ids.includes(object.id));
    const pivot = new THREE.Vector3(...drag.center);
    let description = '';
    if (hit.kind === 'move' || hit.kind === 'plane') {
      let delta = new THREE.Vector3();
      const projected = this.projectedAmounts(hit.axis, dx, dy);
      for (const [index, axis] of [...hit.axis].entries()) {
        const amount = snap(projected[index] * fine, this.app.snapSize);
        delta.addScaledVector(axisVector(axis).applyQuaternion(drag.rotation), amount);
      }
      for (const object of selected) object.transform.position = object.transform.position.map((value, index) =>
        value + delta.getComponent(index));
      description = `Move ${hit.axis.toUpperCase()} ${delta.length().toFixed(2)} m`;
    } else if (hit.kind === 'rotate') {
      const rect = this.app.view.canvas.getBoundingClientRect();
      const centerX = rect.left + drag.screen.x, centerY = rect.top + drag.screen.y;
      const start = Math.atan2(drag.y - centerY, drag.x - centerX);
      const current = Math.atan2(y - centerY, x - centerX);
      const angle = snap(degrees(current - start) * fine, 15);
      const axis = axisVector(hit.axis).applyQuaternion(drag.rotation);
      const turn = new THREE.Quaternion().setFromAxisAngle(axis, radians(angle));
      for (const object of selected) {
        const relative = new THREE.Vector3(...object.transform.position).sub(pivot).applyQuaternion(turn);
        object.transform.position = pivot.clone().add(relative).toArray();
        const initial = new THREE.Quaternion().setFromEuler(new THREE.Euler(
          ...object.transform.rotation.map(radians), 'XYZ'));
        object.transform.rotation = new THREE.Euler().setFromQuaternion(turn.clone().multiply(initial), 'XYZ')
          .toArray().slice(0, 3).map(degrees);
      }
      description = `Rotate ${hit.axis.toUpperCase()} ${angle.toFixed(0)}°`;
    } else if (hit.kind === 'scale') {
      const uniform = hit.axis === 'uniform';
      const raw = uniform ? dx / 80 : this.projectedAmounts(hit.axis, dx, dy)[0];
      const factor = Math.max(0.01, snap(1 + raw * fine, 0.1));
      const axis = uniform ? null : axisVector(hit.axis).applyQuaternion(drag.rotation);
      for (const object of selected) {
        const relative = new THREE.Vector3(...object.transform.position).sub(pivot);
        if (axis) relative.addScaledVector(axis, relative.dot(axis) * (factor - 1));
        else relative.multiplyScalar(factor);
        object.transform.position = pivot.clone().add(relative).toArray();
        object.transform.scale = object.transform.scale.map((value, index) =>
          Math.max(0.01, value * (uniform || 'xyz'[index] === hit.axis ? factor : 1)));
      }
      description = `Scale ${factor.toFixed(2)}`;
    }
    this.app.scene = scene;
    this.app.setStatus(description);
    this.app.refresh();
    return true;
  }

  endDrag(cancel = false) {
    if (!this.drag) return false;
    const before = this.drag.before;
    const name = this.drag.hit.kind === 'plane' ? 'Move' :
      this.drag.hit.kind[0].toUpperCase() + this.drag.hit.kind.slice(1);
    this.drag = null;
    if (cancel) this.app.scene = before;
    else this.app.history.push(before, this.app.scene, 'transform', name, this.app.level);
    this.app.setStatus(this.app.idleStatus);
    this.app.refresh();
    return true;
  }
}

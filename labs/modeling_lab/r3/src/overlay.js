import { hollowHandle } from './hollow-handle.js';
import { openingOutline } from './verbs/opening.js';
import { toWorld } from './transform.js';

function mark(kind, world, text = '') { return { kind, world, screen: [], text }; }

function hollowState(app) {
  if (app.verb.active?.def.id === 'hollow') {
    return { ctx: app.verb.active, thickness: app.verb.active.params.thickness, adjusting: true };
  }
  if (app.completedHollow) {
    return { ctx: app.completedHollow.ctx, thickness: app.completedHollow.params.thickness,
      adjusting: false };
  }
  return null;
}

export function renderOverlay(app) {
  const host = document.querySelector('#view-overlay');
  const ctx = app.verb.active;
  const marks = [];
  const transform = app.input.active.transformFeedback?.();
  if (transform) marks.push(mark('transform-label', [transform.world], transform.text));
  app.view.canvas.style.cursor = ctx?.def.id === 'block' ? 'crosshair' : 'default';
  if (ctx?.def.id === 'block') {
    if (ctx.phase === 'ready' && ctx.cursor) marks.push(mark('snap-crosshair', [ctx.cursor], '+'));
    if (ctx.start && ctx.phase === 'base') {
      const [x, y] = ctx.start;
      marks.push(mark('dimension-label', [[x + ctx.params.width / 2, y, 0]],
        `${Math.abs(ctx.params.width).toFixed(2)} m`));
      marks.push(mark('dimension-label', [[x + ctx.params.width, y + ctx.params.depth / 2, 0]],
        `${Math.abs(ctx.params.depth).toFixed(2)} m`));
    }
    if (ctx.start && ctx.phase === 'height') {
      marks.push(mark('dimension-label', [[ctx.start[0] + ctx.params.width,
        ctx.start[1] + ctx.params.depth, ctx.params.height]], `${ctx.params.height.toFixed(2)} m`));
    }
  }
  if (ctx?.def.id === 'opening' && ctx.candidate && ctx.phase !== 'hover') {
    const target = ctx.before.objects.find(object => object.id === ctx.target.objectId);
    const corners = openingOutline(ctx).map(point => toWorld(target, point));
    if (corners.length === 4) {
      marks.push(mark('opening-outline', corners));
      const top = corners[2].map((coordinate, axis) => (coordinate + corners[3][axis]) / 2);
      marks.push(mark('opening-label', [top],
        `${ctx.params.width.toFixed(2)} × ${ctx.params.height.toFixed(2)} m`));
    }
  }
  const hollow = hollowState(app);
  if (hollow) {
    const geometry = hollowHandle(hollow.ctx.before, app.view.camera, hollow.thickness);
    if (geometry) {
      const direction = geometry.outer.map((coordinate, axis) => coordinate + geometry.inward[axis]);
      marks.push(mark(hollow.adjusting ? 'hollow-follow' : 'hollow-handle',
        [geometry.outer, direction, geometry.point]));
      marks.push(mark('hollow-label', [geometry.point], `${hollow.thickness.toFixed(2)} m`));
    }
  }
  app.overlayMarks = marks;
  host.innerHTML = marks.map((entry, index) => {
    if (entry.kind === 'opening-outline') {
      return `<svg class="opening-outline" data-overlay-index="${index}" viewBox="0 0 ` +
        `${app.view.host.clientWidth} ${app.view.host.clientHeight}" preserveAspectRatio="none">` +
        '<polygon></polygon></svg>';
    }
    const className = entry.kind === 'transform-label' ? 'dimension-label transform-dimension' :
      entry.kind === 'opening-label' ? 'dimension-label opening-dimension' :
      entry.kind === 'hollow-label' ? 'dimension-label hollow-handle-label' : entry.kind;
    return `<span class="${className}" data-overlay-index="${index}">${entry.text}</span>`;
  }).join('');
  updateOverlay(app);
}

export function updateOverlay(app) {
  const marks = app.overlayMarks || [];
  const hollow = hollowState(app);
  const handleMark = marks.find(entry => entry.kind === 'hollow-follow' || entry.kind === 'hollow-handle');
  const handleLabel = marks.find(entry => entry.kind === 'hollow-label');
  if (hollow && handleMark && handleLabel) {
    const geometry = hollowHandle(hollow.ctx.before, app.view.camera, hollow.thickness);
    if (geometry) {
      const direction = geometry.outer.map((coordinate, axis) => coordinate + geometry.inward[axis]);
      handleMark.world = [geometry.outer, direction, geometry.point];
      handleLabel.world = [geometry.point];
      handleLabel.text = `${hollow.thickness.toFixed(2)} m`;
      app.handle = geometry;
    }
  } else app.handle = null;
  for (const [index, entry] of marks.entries()) {
    entry.screen = entry.world.map(point => {
      const projected = app.view.project(point);
      return [projected.x, projected.y];
    });
    const element = document.querySelector(`[data-overlay-index="${index}"]`);
    if (!element) continue;
    if (entry.kind === 'opening-outline') {
      element.querySelector('polygon').setAttribute('points',
        entry.screen.map(([x, y]) => `${x},${y}`).join(' '));
      continue;
    }
    const [x, y] = entry.screen.at(-1);
    const offset = entry.kind === 'hollow-follow' ? 0 : entry.kind === 'hollow-handle' ? 0 :
      entry.kind === 'hollow-label' ? (hollow?.adjusting ? 18 : 14) : 0;
    element.style.left = `${x + offset}px`;
    element.style.top = `${y}px`;
    if (entry.kind === 'hollow-label') element.textContent = entry.text;
  }
  if (app.handle && handleMark) {
    const [x, y] = handleMark.screen[2];
    app.handle.screen = { x, y };
  }
  app.overlay = marks.map(entry => ({ kind: entry.kind, world: entry.world, screen: entry.screen }));
}

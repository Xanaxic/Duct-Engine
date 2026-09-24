import { elementsFor, convertSelection } from "./component_selection.js";
import { isMeshOperation, connectionContext } from "./mesh_operations.js";
import { icon, hydrateIcons } from "./icons.js";
import {
  ModelingDocument,
  edgesOf,
  bounds,
  clone,
  worldPoint,
  setObjectOrigin,
} from "./document.js";
import { ModelingViewport } from "./viewport.js";
import { materialSlots, faceMaterial } from "./mesh_data.js";
import { OperationEditor } from "./operation_editor.js";
import { OperationSession } from "./operation_session.js";

const $ = (selector) => document.querySelector(selector);
const $$ = (selector) => [...document.querySelectorAll(selector)];
const model = new ModelingDocument();
const operations = new OperationSession(model);
const fmt = (value) => Number(value.toFixed(3)).toString();
let viewport;
let operationEditor;
let tab = "edit";
const modeTabs = { object: "edit", modeling: "edit" };
const panelCollapsed = { object: false, modeling: false };
let renderedMode;
let renderedTool;
let toastTimer;
let bevelScope = "edges";
let operationFailure = "";
hydrateIcons();

function notify(message) {
  clearTimeout(toastTimer);
  $("#toast").textContent = message;
  $("#toast").hidden = false;
  toastTimer = setTimeout(() => {
    $("#toast").hidden = true;
  }, 3200);
}

function gesture(kind, delta, detail = "") {
  const hud = $("#gesture-hud");
  hud.hidden = !kind || ["extrude", "bevel", "loopCut"].includes(kind);
  if (["extrude", "bevel", "loopCut"].includes(kind)) {
    operationEditor?.render();
    $("#status-hint").textContent = hintText();
    return;
  }
  $("#operation-state").textContent = kind ? "Preview" : "Ready";
  $("#status-hint").textContent = hintText();
  if (kind) {
    $("#toast").hidden = true;
    $("#gesture-detail").textContent = "";
    $("#gesture-label").textContent =
      (viewport.editOrigins
        ? "Move origins"
        : kind[0].toUpperCase() + kind.slice(1)) +
      (detail ? " · " + detail : "");
    $("#gesture-hud i").innerHTML = icon(kind);
    $("#gesture-value").textContent =
      delta
        .map((v) => `${v >= 0 ? "" : "−"}${Math.abs(v).toFixed(2)}`)
        .join(" / ") +
      (kind === "rotate" ? "°" : kind === "scale" ? "×" : " m");
    const g = viewport.gesture?.gizmo;
    if (g) {
      const hud = $("#gesture-hud");
      hud.style.left =
        Math.max(
          12,
          Math.min(viewport.width - hud.offsetWidth - 12, g.origin.x + 28),
        ) + "px";
      hud.style.top =
        Math.max(105, Math.min(viewport.height - 90, g.origin.y + 105)) + "px";
    }
  }
}

function selectedText() {
  const { state } = model;
  const count =
    state.mode === "object" ? state.selection.length : model.componentCount;
  const noun = state.mode === "object" ? "object" : state.domain;
  return `${count} ${count === 1 ? noun : noun === "vertex" ? "vertices" : noun + "s"} selected`;
}

function hintText() {
  if (operationFailure) return operationFailure;
  if (viewport.gesture || viewport.bevelModal)
    return "LMB/Enter Confirm · RMB/Esc Cancel · X Y Z Constrain · Type a value";
  if (viewport.tool === "extrude") {
    if (model.state.domain !== "face") return "Switch to Face (3) to extrude";
    return model.componentCount
      ? "Drag selected faces to extrude · Shift+Click to add"
      : "Click a face to select · Drag a selected face to extrude";
  }
  if (viewport.tool === "bevel")
    return model.canBevelSelection
      ? "Drag to set width · Wheel: segments"
      : "Select edges or faces to bevel";
  if (viewport.tool === "loopCut")
    return "Hover an edge to preview · Click to cut · Wheel: cuts";
  if (["move", "rotate", "scale"].includes(viewport.tool))
    return "Drag the gizmo · G free move · Shift+Click to add";
  return model.state.mode === "modeling"
    ? "Click: select · Shift: add · Ctrl: remove · Alt: loop · Drag: box select"
    : "Click: select · Shift: add · Tab: Modeling";
}

function selectionChanged() {
  operationFailure = "";
  operations.hideRecent();
}

function switchTab(name) {
  if (name === "surface" && model.state.mode !== "modeling") return;
  tab = name;
  modeTabs[model.state.mode] = name;
  $$("[data-tab]").forEach((button) =>
    button.classList.toggle("active", button.dataset.tab === name),
  );
  $$(".tab-body").forEach((body) => {
    body.hidden = body.id !== `tab-${name}`;
  });
}

function setPanelCollapsed(collapsed, remember = false) {
  $("#workspace").classList.toggle("left-collapsed", collapsed);
  $("#toggle-left").setAttribute(
    "aria-label",
    collapsed ? "Expand tool panel" : "Collapse tool panel",
  );
  $("#toggle-left").title = collapsed ? "Open tools" : "Close tools";
  if (remember) panelCollapsed[model.state.mode] = collapsed;
}

function setTool(tool) {
  if (isMeshOperation(tool)) {
    startMeshOperation(tool);
    return;
  }
  viewport.clearSelectionAction();
  operations.hideRecent();
  if (["loopCut", "bevel"].includes(tool) && model.state.mode !== "modeling")
    return;
  if (tool === "extrude" && model.state.mode !== "modeling") return;
  if (tool === "bevel") {
    bevelScope = "edges";
  }
  viewport.setTool(tool);
  if (tool === "bevel") $("#viewport").focus({ preventScroll: true });
  if (tool === "create") {
    switchTab("create");
    setPanelCollapsed(false);
  } else {
    if (tab === "create") switchTab("edit");
    if (model.state.mode === "modeling")
      setPanelCollapsed(panelCollapsed.modeling);
  }
  update();
  $("#viewport").focus({ preventScroll: true });
}

function setMode(mode) {
  if (model.state.mode === mode) return;
  selectionChanged();
  viewport.clearSelectionAction();
  viewport.cancel();
  viewport.editOrigins = false;
  if (
    ["create", "extrude", "loopCut", "bevel"].includes(viewport.tool)
  )
    viewport.setTool("select");
  model.state.mode = mode;
  setPanelCollapsed(panelCollapsed[mode]);
  model.clearComponents();
  model.changed();
  $("#viewport").focus({ preventScroll: true });
}

function setDomain(domain) {
  if (model.state.mode !== "modeling") return;
  selectionChanged();
  viewport.clearSelectionAction();
  viewport.cancel();
  const allowed = {
    extrude: ["face"],
    bevel: ["edge", "face", "vertex"],
    loopCut: ["vertex", "edge", "face"],
  };
  if (allowed[viewport.tool] && !allowed[viewport.tool].includes(domain))
    viewport.setTool("select");
  if (model.state.domain !== domain) convertSelection(model.state, domain);
  model.changed();
  $("#viewport").focus({ preventScroll: true });
}

function renderHierarchy() {
  const filter = $("#scene-search").value.toLowerCase();
  const root = $("#hierarchy");
  root.replaceChildren();
  for (const object of model.state.objects.filter((o) =>
    o.name.toLowerCase().includes(filter),
  )) {
    const row = document.createElement("div");
    row.className =
      "object-row" +
      (model.state.selection.includes(object.id) ? " selected" : "") +
      (model.state.active === object.id ? " active-object" : "") +
      (!object.visible ? " is-hidden" : "") +
      (viewport.focusSession && !viewport.objectVisible(object)
        ? " outside-focus"
        : "");
    row.role = "option";
    row.tabIndex = 0;
    row.dataset.object = object.id;
    row.setAttribute(
      "aria-selected",
      model.state.selection.includes(object.id),
    );
    row.innerHTML = icon("cube") + '<span class="object-label"></span>';
    row.querySelector(".object-label").textContent = object.name;
    const visibility = document.createElement("button");
    visibility.className = "icon-button";
    visibility.setAttribute(
      "aria-label",
      `${object.visible ? "Hide" : "Show"} ${object.name}`,
    );
    visibility.title = `${object.visible ? "Hide" : "Show"} object`;
    visibility.innerHTML = icon(object.visible ? "eye" : "hidden");
    visibility.addEventListener("click", (e) => {
      e.stopPropagation();
      viewport.cancel();
      model.execute(object.visible ? "Hide object" : "Show object", (state) => {
        const target = state.objects.find((o) => o.id === object.id);
        target.visible = !target.visible;
      });
    });
    row.append(visibility);
    row.addEventListener("click", (e) => {
      viewport.cancel();
      selectionChanged();
      if (
        viewport.focusSession &&
        !viewport.focusSession.ids.includes(object.id)
      )
        viewport.toggleFocus();
      model.selectObject(object.id, e.shiftKey);
      root
        .querySelector(`[data-object="${object.id}"]`)
        ?.focus({ preventScroll: true });
    });
    row.addEventListener("dblclick", () => viewport.frame());
    row.addEventListener("keydown", (e) => {
      if (e.key === "Enter") {
        e.preventDefault();
        selectionChanged();
        if (
          viewport.focusSession &&
          !viewport.focusSession.ids.includes(object.id)
        )
          viewport.toggleFocus();
        model.selectObject(object.id, e.shiftKey);
        root
          .querySelector(`[data-object="${object.id}"]`)
          ?.focus({ preventScroll: true });
      }
    });
    root.append(row);
  }
  if (!root.children.length) {
    const empty = document.createElement("p");
    empty.className = "micro-copy";
    empty.style.padding = "5px 16px";
    empty.textContent = filter
      ? "No matching objects."
      : "No geometry in this scene.";
    root.append(empty);
  }
}

function writeInput(selector, value) {
  const input = $(selector);
  if (document.activeElement !== input) input.value = value;
}

function update() {
  const { state, active } = model;
  const modeling = state.mode === "modeling";
  if (renderedMode !== state.mode) {
    renderedMode = state.mode;
    switchTab(modeTabs[state.mode]);
    ["x", "y", "z"].forEach((axis) => {
      $(`#offset-${axis}`).value = viewport.tool === "scale" ? "1" : "0";
    });
  }
  $$("[data-mode-only]").forEach((element) => {
    element.hidden = element.dataset.modeOnly !== state.mode;
  });
  $("[data-tab=edit]").textContent = modeling ? "Edit" : "Objects";
  $(".workspace-path b").textContent = modeling ? "Geometry" : "Scene";
  $("#property-title").textContent = modeling ? "Geometry" : "Transform";
  $("#property-title + span").textContent = modeling ? "LOCAL" : "OBJECT";
  const transform = ["move", "rotate", "scale"].includes(viewport.tool);
  const kind = transform ? viewport.tool : "move";
  $("#operation-panel").hidden = !transform;
  operationEditor?.render();
  $("#creation-height").hidden = viewport.primitive === "plane";
  $("#creation-segments").hidden = viewport.primitive !== "cylinder";
  $$("[data-primitive]").forEach((button) => {
    const selected =
      viewport.tool === "create" &&
      viewport.primitive === button.dataset.primitive;
    button.classList.toggle("active", selected);
    button.setAttribute("aria-pressed", selected);
  });
  ["width", "depth", "height"].forEach((name, i) => {
    $(`#size-${"xyz"[i]}`).setAttribute(
      "aria-label",
      `${viewport.primitive[0].toUpperCase() + viewport.primitive.slice(1)} ${name}`,
    );
  });
  $("#operation-title").textContent = viewport.editOrigins
    ? "Move origins"
    : kind[0].toUpperCase() + kind.slice(1);
  $("#operation-icon").innerHTML = icon(kind);
  $("#transform-space").innerHTML =
    icon(kind) +
    (kind === "scale" ? (modeling ? "Local" : "Local · Individual") : "Global");
  $("#transform-space").dataset.tooltip =
    kind === "scale" && !modeling
      ? "Local axes · each object scales around its own origin"
      : kind === "scale"
        ? "Local axes · selection center"
        : "World axes · selection center";
  $("#transform-space").hidden = !transform;
  if (viewport.editOrigins)
    $("#transform-space").innerHTML = icon("origin") + "Origins · Global";
  $("#transform-space").classList.toggle(
    "editing-origin",
    viewport.editOrigins,
  );
  if (viewport.editOrigins)
    $("#transform-space").dataset.tooltip =
      "Move origins only · Ctrl . to exit";
  $("#edit-origins").classList.toggle("active", viewport.editOrigins);
  $("#edit-origins").setAttribute("aria-pressed", viewport.editOrigins);
  $("#origin-actions").hidden = modeling;
  for (const id of ["edit-origins", "origin-center", "origin-bottom"])
    $(`#${id}`).disabled = !state.selection.length;
  $("#position-fields").previousElementSibling.firstChild.textContent =
    viewport.editOrigins ? "Origin " : "Position";
  for (const axis of ["x", "y", "z"])
    $(`#position-${axis}`).setAttribute(
      "aria-label",
      `${viewport.editOrigins ? "Origin" : "Position"} ${axis.toUpperCase()}`,
    );
  for (const property of ["rotation", "scale"]) {
    $(`#${property}-fields`).hidden = viewport.editOrigins;
    $(`#${property}-fields`).previousElementSibling.hidden =
      viewport.editOrigins;
  }
  $("#snap").dataset.tooltip =
    kind === "rotate"
      ? "Angle snapping · 15° (Shift while dragging)"
      : kind === "scale"
        ? "Scale snapping · 0.1× (Shift while dragging)"
        : "Grid snapping · 0.25 m (Shift while dragging)";
  if (renderedTool !== viewport.tool) {
    renderedTool = viewport.tool;
    ["x", "y", "z"].forEach((axis) => {
      $(`#offset-${axis}`).value = kind === "scale" ? "1" : "0";
    });
  }
  $$(".offset-fields input").forEach((input, i) => {
    input.setAttribute(
      "aria-label",
      `${kind === "move" ? "Move offset" : kind === "rotate" ? "Rotation angle" : "Scale factor"} ${"XYZ"[i]}`,
    );
    input.step = kind === "rotate" ? "15" : "0.1";
  });
  $$(".offset-fields .unit").forEach((el) => {
    el.textContent = kind === "rotate" ? "°" : kind === "scale" ? "×" : "m";
  });
  $("#apply-offset").innerHTML =
    icon("check") +
    (kind === "move"
      ? "Apply offset"
      : kind === "rotate"
        ? "Apply rotation"
        : "Apply scale");
  $("#isolate").classList.toggle("active", !!viewport.focusSession);
  $("#isolate").setAttribute("aria-pressed", !!viewport.focusSession);
  $("#isolate").disabled =
    !viewport.focusSession &&
    !state.objects.some((o) => o.visible && state.selection.includes(o.id));
  $("#isolate-label").textContent = viewport.focusSession
    ? "Exit focus"
    : "Focus";
  $("#projection-name").textContent = viewport.orthographic
    ? "Orthographic"
    : "Perspective";
  $("#mesh-edges").classList.toggle("active", viewport.showEdges);
  $("#mesh-edges").setAttribute("aria-pressed", viewport.showEdges);
  $("#xray").classList.toggle("active", viewport.xrayEnabled);
  $("#xray").setAttribute("aria-pressed", viewport.xrayEnabled);
  $("#grid").classList.toggle("active", viewport.showGrid);
  $("#grid").setAttribute("aria-pressed", viewport.showGrid);
  $("#status-hint").textContent = hintText();
  $("#snap-status").textContent = viewport.snap
    ? kind === "rotate"
      ? "Angle 15°"
      : kind === "scale"
        ? "Scale 0.1×"
        : "Grid 0.25 m"
    : "Snap off";
  $$("[data-mode]").forEach((b) => {
    const on = b.dataset.mode === state.mode;
    b.classList.toggle("active", on);
    b.setAttribute("aria-pressed", on);
  });
  $$("[data-domain]").forEach((b) => {
    const on = b.dataset.domain === state.domain;
    b.classList.toggle("active", on);
    b.setAttribute("aria-pressed", on);
  });
  $$("[data-tool]").forEach((b) => {
    const operation = isMeshOperation(b.dataset.tool);
    const on = !operation && b.dataset.tool === viewport?.tool;
    b.classList.toggle("active", on);
    if (operation) b.removeAttribute("aria-pressed");
    else b.setAttribute("aria-pressed", on);
    if (["fill", "gridFill"].includes(b.dataset.tool))
      b.hidden = state.domain === "face";
  });
  $("#panel-mode").textContent =
    state.mode === "modeling" ? "Modeling" : "Object";
  $("#status-selection").textContent = selectedText();
  $("#context-name").textContent = active?.name || "Workshop";
  $("#object-count").textContent = `${state.objects.length} OBJECTS`;
  $("#undo").disabled = !model.past.length && !model.transaction;
  $("#redo").disabled = !model.future.length || !!model.transaction;
  $("#duplicate").disabled = state.mode !== "object" || !state.selection.length;
  $("#join").disabled = !model.canJoinObjects;
  $("#separate").disabled =
    state.mode !== "object" ||
    !["loose", "material"].some((mode) => model.separationPlans(mode).length);
  $("#join").title = model.canJoinObjects
    ? `Join into ${active.name} (Ctrl J)`
    : "Join selected objects (Ctrl J)";
  $("#delete").disabled = state.mode !== "object" || !state.selection.length;
  $("#object-actions").hidden = state.mode !== "object";
  $("#apply-offset").disabled =
    !active?.visible || (state.mode === "modeling" && !state.elements.length);
  $("#inspector-content").hidden = !active;
  $("#inspector-empty").hidden = !!active;
  if (active) {
    writeInput("#object-name", active.name);
    const size = bounds(active);
    ["x", "y", "z"].forEach((axis, i) => {
      writeInput(`#position-${axis}`, fmt(active.position[i]));
      writeInput(`#rotation-${axis}`, fmt(active.rotation[i]));
      writeInput(`#scale-${axis}`, fmt(active.scale[i]));
      writeInput(`#dimension-${axis}`, fmt(size[i].max - size[i].min));
      const dimension = $(`#dimension-${axis}`);
      dimension.readOnly = size[i].max - size[i].min < 0.00001;
      dimension.dataset.tooltip = dimension.readOnly
        ? "Flat geometry · use Extrude to add thickness"
        : "Resize source geometry";
    });
    $("#vertex-count").textContent = active.vertices.length;
    $("#edge-count").textContent = edgesOf(active).length;
    $("#face-count").textContent = active.faces.length;
    const slots = materialSlots(active),
      used = new Set(active.faces.map((_, i) => faceMaterial(active, i).id));
    const selectedFaces =
      modeling && state.domain === "face" && state.elements.length;
    const inspected = selectedFaces
      ? state.elements.map((i) => faceMaterial(active, i))
      : active.faces.map((_, i) => faceMaterial(active, i));
    const inspectedMaterials = [
      ...new Map(inspected.map((material) => [material.id, material])).values(),
    ];
    const primaryMaterial = inspectedMaterials[0] || slots[0];
    $("#material-orb").style.background =
      inspectedMaterials.length > 1
        ? `linear-gradient(135deg, ${primaryMaterial.color} 50%, ${inspectedMaterials[1].color} 50%)`
        : primaryMaterial.color;
    writeInput("#object-color", primaryMaterial.color);
    $("#material-name").textContent =
      inspectedMaterials.length > 1
        ? `${inspectedMaterials.length} materials`
        : primaryMaterial.name;
    $("#material-scope").textContent = selectedFaces
      ? `${state.elements.length} selected faces`
      : "Object surface";
    $("#assigned-materials").replaceChildren();
    for (const material of slots.filter((slot) => used.has(slot.id))) {
      const button = document.createElement("button");
      button.className = "material-tile";
      button.style.setProperty("--swatch", material.color);
      button.innerHTML = '<span class="material-sample"></span><span></span>';
      button.lastElementChild.textContent = material.name;
      button.title = `Assign ${material.name}`;
      button.addEventListener("click", () => {
        viewport.cancel();
        model.setMaterial(material);
      });
      $("#assigned-materials").append(button);
    }
  }
  renderHierarchy();
  $("#history-label").textContent = model.past.length
    ? `${model.past.length} edit${model.past.length === 1 ? "" : "s"} · ${model.past.at(-1).label}`
    : "No edits yet";
  renderHistory();
}

function renderHistory() {
  $("#history-list").replaceChildren();
  [...model.past, ...[...model.future].reverse()].forEach((entry, i) => {
    const item = document.createElement("div");
    item.className =
      "history-entry" + (i >= model.past.length ? " future" : "");
    const number = document.createElement("span");
    number.textContent = String(i + 1).padStart(2, "0");
    item.append(number, document.createTextNode(entry.label));
    $("#history-list").append(item);
  });
  if (!model.past.length && !model.future.length)
    $("#history-list").innerHTML =
      '<span class="history-empty">Your geometry edits will appear here. Each completed action is one undo step.</span>';
}

function selectAll(clear = false) {
  selectionChanged();
  viewport.clearSelectionAction();
  viewport.cancel();
  const s = model.state;
  if (s.mode === "object") {
    s.selection = clear
      ? []
      : s.objects.filter((o) => viewport.objectVisible(o)).map((o) => o.id);
    s.active = s.selection.at(-1) || null;
  } else {
    model.clearComponents();
    if (!clear)
      for (const object of s.objects.filter((o) => viewport.objectVisible(o))) {
        const count =
          s.domain === "vertex"
            ? object.vertices.length
            : s.domain === "edge"
              ? edgesOf(object).length
              : object.faces.length;
        if (count)
          s.components[object.id] = Array.from({ length: count }, (_, i) => i);
      }
    s.selection = model.componentGroups.map((g) => g.object.id);
  }
  model.state.componentOrder = [];
  model.changed();
}

function selectBoundaryEdges() {
  if (!model.selectedBoundaryEdges().length) return;
  selectionChanged();
  viewport.setTool("select");
  model.selectBoundaryEdges();
  $("#viewport").focus({ preventScroll: true });
}

function runSelectionAction(action, additive = false) {
  if (model.state.mode !== "modeling") return;
  selectionChanged();
  if (viewport.tool !== "select" && !isMeshOperation(viewport.tool))
    setTool("select");
  if (model.state.domain === "edge" && model.componentCount) {
    const hint =
      model.state.elements.length === 1 &&
      viewport.lastPickedEdge?.index === model.state.elements[0]
        ? viewport.lastPickedEdge.faceIndex
        : null;
    viewport.clearSelectionAction();
    const groups = model.componentGroups.map((g) => ({
      id: g.object.id,
      elements: [...g.elements],
    }));
    if (!additive) model.clearComponents();
    for (const group of groups)
      model.selectTopology(
        action,
        group.elements,
        "add",
        group.id === model.state.active ? hint : null,
        group.id,
      );
    return;
  }
  if (viewport.selectionAction === action) viewport.clearSelectionAction();
  else {
    if (!isMeshOperation(viewport.tool)) setTool("select");
    viewport.setSelectionAction(action);
  }
}

function startMeshOperation(type, settings = {}) {
  if (model.state.mode !== "modeling") return;
  operations.hideRecent();
  operationFailure = "";
  const boundaryCount = type === "bridge"
    ? model.meshInputs(type).reduce((count, input) =>
        count + connectionContext(input.object, model.state.domain, input.elements).boundaryCount, 0)
    : 0;
  if (type === "bridge" && boundaryCount < 2)
    operationFailure = "Bridge needs 2 or more boundary loops";
  else {
    operations.arm(type);
    if (operations.draft) Object.assign(operations.draft, settings);
    if (!operations.begin(type) || !operations.preview({}))
      operationFailure = operations.error || "No valid target for this operation.";
    else if (JSON.stringify(model.transaction.before.objects) === JSON.stringify(model.state.objects) &&
        !(type === "merge" && model.transaction.mergedVertices === 0))
      operationFailure = "The operation did not change the mesh.";
    if (operationFailure) operations.arm(null);
    else {
      const noVerticesMerged = type === "merge" && model.transaction.mergedVertices === 0;
      viewport.finishOperation();
      if (noVerticesMerged)
        operationFailure = "Merged 0 vertices · raise Distance in Last operation";
    }
  }
  update();
  $("#viewport").focus({ preventScroll: true });
}

function duplicateObjects() {
  if (model.state.mode !== "object" || !model.state.selection.length) return;
  viewport.cancel();
  model.execute("Duplicate objects", (state) => {
    const copies = state.objects
      .filter((o) => state.selection.includes(o.id))
      .map((object) => {
        const copy = clone(object);
        copy.id = crypto.randomUUID();
        copy.name = object.name + " copy";
        copy.position[0] += 0.5;
        copy.position[1] -= 0.5;
        return copy;
      });
    state.objects.push(...copies);
    if (viewport.focusSession)
      viewport.focusSession.ids.push(...copies.map((o) => o.id));
  });
}

function joinObjects() {
  if (!model.canJoinObjects) {
    operationFailure = "Join needs 2 or more objects";
    update();
    return;
  }
  operationFailure = "";
  const error = model.joinObjects();
  if (error) notify(error);
  $("#viewport").focus({ preventScroll: true });
}

function toggleOriginEditing() {
  if (model.state.mode !== "object") return;
  const enabled = !viewport.editOrigins;
  setTool("move");
  viewport.editOrigins = enabled;
  update();
}

function centerOrigins(bottom = false) {
  viewport.cancel();
  model.centerOrigins(bottom);
  $("#viewport").focus({ preventScroll: true });
}

function separateObjects(mode = "loose") {
  viewport.cancel();
  const created = model.separateObjects(mode);
  if (viewport.focusSession) {
    viewport.focusSession.ids.push(...created);
    viewport.sync();
  }
  $("#viewport").focus({ preventScroll: true });
}

function deleteObjects() {
  if (model.state.mode !== "object") return;
  if (!model.state.selection.length) return;
  viewport.cancel();
  model.execute("Delete objects", (state) => {
    state.objects = state.objects.filter(
      (o) => !state.selection.includes(o.id),
    );
    state.selection = [];
    state.active = null;
    state.elements = [];
  });
}

function deleteSelection() {
  if (model.state.mode === "object") return deleteObjects();
  if (!model.componentCount) return;
  viewport.cancel();
  viewport.setTool("select");
  model.deleteSelectedElements();
}

function applyOffset() {
  const kind = viewport.tool;
  if (!["move", "rotate", "scale"].includes(kind)) return;
  const delta = ["x", "y", "z"].map((a) => Number($(`#offset-${a}`).value));
  if (
    !delta.every(
      (n) =>
        Number.isFinite(n) &&
        Math.abs(n) <= 10000 &&
        (kind !== "scale" || n >= 0.01),
    )
  ) {
    $("#operation-state").textContent = "Invalid value";
    return;
  }
  if ($("#apply-offset").disabled) return;
  viewport.cancel();
  model.begin(
    viewport.editOrigins
      ? "Move origins"
      : kind[0].toUpperCase() +
          kind.slice(1) +
          " " +
          (model.state.mode === "object"
            ? "objects"
            : model.state.domain + " selection"),
  );
  if (viewport.editOrigins) model.moveOrigins(delta);
  else model.transform(kind, delta, viewport.selectionCenter());
  model.commit();
  ["x", "y", "z"].forEach((a) => {
    $(`#offset-${a}`).value = kind === "scale" ? "1" : "0";
  });
}

function bindDocumentInput(input, label, apply, parse) {
  let valid = true;
  input.addEventListener("focus", () => {
    if (input.readOnly) return;
    viewport.cancel();
    model.begin(label);
    valid = true;
  });
  input.addEventListener("input", () => {
    if (!model.transaction) return;
    const value = parse(input.value);
    valid = value !== null;
    input.setAttribute("aria-invalid", !valid);
    if (!valid) return;
    const before = model.transaction.before.objects.find(
      (o) => o.id === model.state.active,
    );
    apply(model.active, before, value);
    model.changed();
  });
  input.addEventListener("blur", () => {
    if (valid) model.commit();
    else {
      model.cancel();
      notify("Invalid value. The previous value was restored.");
    }
    input.removeAttribute("aria-invalid");
    update();
  });
  input.addEventListener("keydown", (event) => {
    if (event.key === "Enter") {
      event.preventDefault();
      input.blur();
    }
    if (event.key === "Escape") {
      event.preventDefault();
      model.cancel();
      input.blur();
    }
  });
}

function setupInputs() {
  for (const property of ["position", "rotation", "scale", "dimension"]) {
    ["x", "y", "z"].forEach((axis, i) => {
      const label = document.createElement("label");
      label.className = "number-field";
      label.innerHTML = `<span class="axis-${axis}">${axis.toUpperCase()}</span><input id="${property}-${axis}" type="number" step="${property === "rotation" ? "15" : "0.1"}" aria-label="${property[0].toUpperCase() + property.slice(1)} ${axis.toUpperCase()}">`;
      $(`#${property}-fields`).append(label);
      bindDocumentInput(
        label.querySelector("input"),
        property === "dimension" ? "Resize geometry" : `Set object ${property}`,
        (object, before, value) => {
          if (property === "position" && viewport.editOrigins) {
            const position = [...before.position];
            position[i] = value;
            setObjectOrigin(object, position, before);
          } else if (property !== "dimension") object[property][i] = value;
          else {
            const b = bounds(before)[i],
              oldSize = b.max - b.min;
            if (oldSize < 0.00001) return;
            const center = (b.max + b.min) / 2;
            object.vertices = before.vertices.map((v) =>
              v.map((n, a) =>
                a === i ? center + ((n - center) * value) / oldSize : n,
              ),
            );
          }
        },
        (raw) =>
          raw.trim() !== "" &&
          Number.isFinite(Number(raw)) &&
          (!["scale", "dimension"].includes(property) || Number(raw) >= 0.01) &&
          Math.abs(Number(raw)) < 10000
            ? Number(raw)
            : null,
      );
    });
  }
  bindDocumentInput(
    $("#object-name"),
    "Rename object",
    (object, before, value) => {
      object.name = value;
    },
    (raw) => raw.trim() || null,
  );
  const simpleInputs = [
    ...$$(".offset-fields input"),
    ...$$(".stacked-fields input"),
  ];
  simpleInputs.forEach((input) => {
    let previous;
    input.addEventListener("focus", () => {
      previous = input.value;
    });
    input.addEventListener("keydown", (event) => {
      if (event.key === "Escape") {
        event.preventDefault();
        input.value = previous;
        input.blur();
        refreshCreationSize();
      }
      if (event.key === "Enter") {
        event.preventDefault();
        input.blur();
      }
    });
  });
  $$(".stacked-fields input").forEach((input) =>
    input.addEventListener("change", refreshCreationSize),
  );
  $("#object-color").addEventListener("change", () => {
    const color = $("#object-color").value;
    viewport.cancel();
    model.setMaterial({ id: `color:${color}`, name: color, color });
  });
}

function refreshCreationSize() {
  const size = ["x", "y", "z"].map((a) => Number($(`#size-${a}`).value));
  if (!size.every((n) => Number.isFinite(n) && n >= 0.05 && n <= 100)) {
    notify("Dimensions must be between 0.05 and 100 meters.");
    ["x", "y", "z"].forEach((a, i) => {
      $(`#size-${a}`).value = viewport.creationSize[i];
    });
    return;
  }
  const segments = Number($("#size-segments").value);
  if (!Number.isInteger(segments) || segments < 4 || segments > 64) {
    $("#size-segments").value = viewport.creationSegments;
    return;
  }
  viewport.creationSize = size;
  viewport.creationSegments = segments;
  if (viewport.tool === "create" && viewport.pointerInside)
    viewport.updateGhost(viewport.pointer);
}

function beginBevelFromSelection(anchor = null) {
  if (!operations.begin("bevel", { whole: bevelScope === "mesh" }))
    return false;
  if (!operations.preview({ width: 0 })) {
    operations.cancel();
    return false;
  }
  viewport.startBevelModal(anchor);
  $("#viewport").focus({ preventScroll: true });
  update();
  return true;
}

function bevelWholeMesh() {
  if (model.state.mode !== "modeling" || !model.active) return;
  viewport.clearSelectionAction();
  viewport.setTool("bevel");
  bevelScope = "mesh";
  beginBevelFromSelection();
}

function closeViewportMenu() {
  $("#viewport-menu").hidden = true;
  $("#selection-menu-toggle").setAttribute("aria-expanded", "false");
}

function openViewportMenu(point, hit, kind = "context") {
  const selectionOnly = kind === "selection";
  const menu = $("#viewport-menu");
  const items = [];
  const add = (label, image, action, shortcut = "", id = "") =>
    items.push({ label, image, action, shortcut, id });
  const addSeparateCommands = () => {
    if (model.separationPlans("selection").length)
      add(
        `Separate selected ${model.state.domain === "vertex" ? "vertices" : model.state.domain + "s"}`,
        "separate",
        () => separateObjects("selection"),
        "P",
        "separate-selection",
      );
    if (model.separationPlans("loose").length)
      add(
        "Separate loose parts",
        "separate",
        () => separateObjects(),
        "P",
        "separate-loose",
      );
    if (model.separationPlans("material").length)
      add(
        "Separate by material",
        "material",
        () => separateObjects("material"),
        "P",
        "separate-material",
      );
  };
  if (kind === "separate") addSeparateCommands();
  if (kind === "merge") {
    for (const [method, label] of [
      ["center", "At center"],
      ["distance", "By distance"],
      ["collapse", "Collapse islands"],
      ...(model.state.domain === "vertex" &&
      (model.state.componentOrder?.length || model.orderedElements.length) > 1
        ? [
            ["first", "At first"],
            ["last", "At active"],
          ]
        : []),
      ...(model.state.domain === "edge" ? [["seams", "Weld seams"]] : []),
    ])
      add(
        label,
        "merge",
        () => startMeshOperation("merge", { method }),
        "",
        `merge-${method}`,
      );
  }

  if (kind === "context") {
    if (model.state.mode === "object") {
      if (hit?.id || model.state.selection.length) {
        add(
          "Frame selection",
          "focus",
          () => {
            viewport.frame();
          },
          "F",
        );
        add(
          "Focus selection",
          "isolate",
          () => {
            viewport.toggleFocus();
          },
          "/",
        );
        add(
          "Duplicate",
          "duplicate",
          () => {
            duplicateObjects();
          },
          "Shift D",
        );
        if (
          model.canJoinObjects &&
          (!hit?.id || model.state.selection.includes(hit.id))
        )
          add("Join", "join", joinObjects, "Ctrl J", "join-objects");
        if (!hit?.id || model.state.selection.includes(hit.id))
          addSeparateCommands();
        add(
          "Edit origin",
          "origin",
          () => {
            toggleOriginEditing();
          },
          "Ctrl .",
        );
        add("Origin to geometry center", "origin", () => {
          centerOrigins();
        });
        add("Origin to bottom center", "origin", () => {
          centerOrigins(true);
        });
        add(
          "Delete",
          "trash",
          () => {
            deleteObjects();
          },
          "Del",
        );
      }
      add("Create box", "cube", () => {
        viewport.primitive = "box";
        setTool("create");
      });
      add("Create plane", "plane", () => {
        viewport.primitive = "plane";
        setTool("create");
      });
      add("Create cylinder", "cylinder", () => {
        viewport.primitive = "cylinder";
        setTool("create");
      });
    } else {
      addSeparateCommands();
      if (
        model.state.domain === "face" &&
        (model.state.elements.length || hit?.domain === "face")
      )
        add(
          "Flip normals",
          "flipNormals",
          () => {
            viewport.cancel();
            model.flipSelectedNormals();
          },
          "",
          "flip-normals",
        );
      add(
        model.state.domain === "face" ? "Bridge faces" : "Bridge",
        "bridge",
        () => {
          startMeshOperation("bridge");
        },
        "",
        "mesh-bridge",
      );
      if (model.state.domain !== "face") {
        add(
          "Fill",
          "fill",
          () => {
            startMeshOperation("fill");
          },
          "",
          "mesh-fill",
        );
        add(
          "Grid fill",
          "gridFill",
          () => {
            startMeshOperation("gridFill");
          },
          "",
          "mesh-grid-fill",
        );
      }
      add(
        "Merge…",
        "merge",
        () => {
          openViewportMenu(point, null, "merge");
        },
        "M",
        "mesh-merge",
      );
      add(
        "Dissolve",
        "dissolve",
        () => {
          startMeshOperation("dissolve");
        },
        "Ctrl X",
        "mesh-dissolve",
      );
      if (
        model.state.domain === "edge" &&
        (hit?.domain === "edge" || model.state.elements.length)
      ) {
        add(
          "Bevel edges",
          "bevel",
          () => {
            setTool("bevel");
          },
          "Ctrl B",
        );
      }
      if (
        model.state.domain === "face" &&
        (hit?.domain === "face" || model.state.elements.length)
      ) {
        add(
          "Extrude",
          "extrude",
          () => {
            setTool("extrude");
            viewport.startTransform(0, viewport.pointer, true);
          },
          "Shift E",
        );
      }

      if (model.state.elements.length || hit?.domain)
        add(
          `Delete ${model.state.domain === "vertex" ? "vertices" : model.state.domain + "s"}`,
          "trash",
          () => {
            deleteSelection();
          },
          "Del",
        );
      if (model.active) add("Bevel whole mesh", "bevel", bevelWholeMesh);
      if (model.state.elements.length || hit?.domain)
        add(
          "Frame selection",
          "focus",
          () => {
            viewport.frame();
          },
          "F",
        );
    }
  }
  // Both menus execute the same commands against the current selection.
  if (!["separate", "merge"].includes(kind)) {
    add("Select all", "all", () => selectAll(), "A", "select-all");
    const selected =
      model.state.mode === "object"
        ? model.state.selection.length
        : model.componentCount;
    if (selected || selectionOnly)
      add(
        "Clear selection",
        "deselect",
        () => selectAll(true),
        "Alt A",
        "select-none",
      );
    if (model.state.mode === "modeling" && !model.transaction) {
      if (selectionOnly || selected || hit?.domain) {
        for (const action of model.state.domain === "face"
          ? ["loop"]
          : ["loop", "ring"])
          add(
            action === "loop"
              ? model.state.domain === "face"
                ? "Select face loop"
                : "Select loop"
              : "Select ring",
            action,
            (event) => {
              runSelectionAction(action, event.shiftKey);
            },
            action === "loop" ? "Alt click" : "Ctrl Alt click",
            `select-${action}`,
          );
      }
      if (model.selectedBoundaryEdges().length)
        add(
          "Select boundary edges",
          "boundary",
          selectBoundaryEdges,
          "",
          "select-boundary",
        );
    }
  }
  if (!items.length) return;
  menu.replaceChildren();
  for (const item of items) {
    const button = document.createElement("button");
    button.type = "button";
    if (item.id) button.id = item.id;
    button.setAttribute("role", "menuitem");
    button.innerHTML = icon(item.image);
    const label = document.createElement("span");
    label.textContent = item.label;
    button.append(label);
    if (item.shortcut) {
      const shortcut = document.createElement("kbd");
      shortcut.textContent = item.shortcut;
      button.append(shortcut);
    }
    button.addEventListener("click", (event) => {
      closeViewportMenu();
      item.action(event);
      if (menu.hidden) $("#viewport").focus({ preventScroll: true });
    });
    menu.append(button);
  }
  menu.hidden = false;
  $("#selection-menu-toggle").setAttribute(
    "aria-expanded",
    String(selectionOnly),
  );
  menu.style.left =
    Math.max(4, Math.min(point.x + 4, viewport.width - menu.offsetWidth - 12)) +
    "px";
  menu.style.top =
    Math.max(
      4,
      Math.min(point.y + 4, viewport.height - menu.offsetHeight - 12),
    ) + "px";
  menu.querySelector("button")?.focus({ preventScroll: true });
}

function bindViewportMenu() {
  const menu = $("#viewport-menu");
  const trigger = $("#selection-menu-toggle");
  trigger.addEventListener("click", () => {
    if (trigger.getAttribute("aria-expanded") === "true") {
      closeViewportMenu();
      return;
    }
    const anchor = trigger.getBoundingClientRect();
    const view = $("#viewport").getBoundingClientRect();
    openViewportMenu(
      { x: anchor.left - view.left, y: anchor.bottom - view.top },
      null,
      "selection",
    );
  });
  document.addEventListener("pointerdown", (event) => {
    if (!menu.contains(event.target) && !trigger.contains(event.target))
      closeViewportMenu();
  });
  menu.addEventListener("keydown", (event) => {
    event.stopPropagation();
    if (event.key === "Escape" || event.key === "Tab") {
      event.stopPropagation();
      closeViewportMenu();
      if (event.key === "Escape") {
        event.preventDefault();
        trigger.focus({ preventScroll: true });
      }
    } else if (["ArrowDown", "ArrowUp", "Home", "End"].includes(event.key)) {
      event.preventDefault();
      event.stopPropagation();
      const buttons = [...menu.querySelectorAll("button")];
      const index = buttons.indexOf(document.activeElement);
      const next =
        event.key === "Home"
          ? 0
          : event.key === "End"
            ? buttons.length - 1
            : (index + (event.key === "ArrowDown" ? 1 : -1) + buttons.length) %
              buttons.length;
      buttons[next]?.focus();
    }
  });
}

function exportObj() {
  const lines = ["# Duct modeling workspace — scene geometry"];
  let base = 1;
  for (const object of model.state.objects) {
    lines.push("o " + object.name.replace(/[^a-zA-Z0-9_-]/g, "_"));
    object.vertices.forEach((v) =>
      lines.push("v " + worldPoint(object, v).toArray().join(" ")),
    );
    object.faces.forEach((f) =>
      lines.push("f " + f.map((i) => i + base).join(" ")),
    );
    for (const edge of object.looseEdges || [])
      lines.push("l " + edge.map((i) => i + base).join(" "));
    const connected = new Set(edgesOf(object).flat());
    object.vertices.forEach((_, i) => {
      if (!connected.has(i)) lines.push(`p ${i + base}`);
    });
    base += object.vertices.length;
  }
  const url = URL.createObjectURL(
    new Blob([lines.join("\n")], { type: "text/plain" }),
  );
  const link = document.createElement("a");
  link.href = url;
  link.download = "workshop.obj";
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
  notify("Scene geometry exported as workshop.obj");
}

function toggleXray() {
  if (model.state.mode !== "modeling") return;
  viewport.xray = !viewport.xray;
  viewport.sync();
  update();
}
function toggleHistory() {
  $("#history-drawer").hidden = !$("#history-drawer").hidden;
}

function bindActions() {
  $$("[data-primitive]").forEach((button) =>
    button.addEventListener("click", () => {
      viewport.primitive = button.dataset.primitive;
      setTool("create");
    }),
  );
  $$("[data-mode]").forEach((button) =>
    button.addEventListener("click", () => setMode(button.dataset.mode)),
  );
  $$("[data-domain]").forEach((button) =>
    button.addEventListener("click", () => setDomain(button.dataset.domain)),
  );
  $$("[data-mesh-menu]").forEach((button) =>
    button.addEventListener("click", () =>
      openViewportMenu({ x: 12, y: 80 }, null, button.dataset.meshMenu),
    ),
  );
  $$("[data-tool]").forEach((button) =>
    button.addEventListener("click", () => setTool(button.dataset.tool)),
  );
  $$("[data-tab]").forEach((button) =>
    button.addEventListener("click", () => {
      viewport.cancel();
      if (viewport.tool === "create" && button.dataset.tab !== "create")
        setTool("select");
      switchTab(button.dataset.tab);
    }),
  );
  $("#toggle-left").addEventListener("click", () => {
    setPanelCollapsed(
      !$("#workspace").classList.contains("left-collapsed"),
      true,
    );
  });
  $("#undo").addEventListener("click", () => {
    if (viewport.gesture) viewport.cancel();
    else { model.undo(); operations.hideRecent(); }
  });
  $("#redo").addEventListener("click", () => {
    viewport.cancel();
    model.redo();
    operations.hideRecent();
  });
  $("#duplicate").addEventListener("click", duplicateObjects);
  $("#join").addEventListener("click", joinObjects);
  $("#separate").addEventListener("click", () => {
    const modes = ["loose", "material"].filter(
      (mode) => model.separationPlans(mode).length,
    );
    if (modes.length === 1) separateObjects(modes[0]);
    else openViewportMenu({ x: 12, y: 60 }, null, "separate");
  });
  $("#edit-origins").addEventListener("click", toggleOriginEditing);
  $("#origin-center").addEventListener("click", () => centerOrigins());
  $("#origin-bottom").addEventListener("click", () => centerOrigins(true));
  $("#delete").addEventListener("click", deleteObjects);
  $("#apply-offset").addEventListener("click", applyOffset);
  $("#focus").addEventListener("click", () => viewport.frame());
  $("#isolate").addEventListener("click", () => viewport.toggleFocus());
  $("#frame-all").addEventListener("click", () => viewport.frame(true));
  $("#home-view").addEventListener("click", () => {
    viewport.cancel();
    viewport.home();
  });
  $("#snap").addEventListener("click", () => {
    viewport.snap = !viewport.snap;
    $("#snap").classList.toggle("active", viewport.snap);
    update();
  });
  $("#create-snap").addEventListener("change", () => {
    viewport.creationSnap = $("#create-snap").checked;
  });
  $("#mesh-edges").addEventListener("click", () => {
    viewport.showEdges = !viewport.showEdges;
    viewport.sync();
    update();
  });
  $("#xray").addEventListener("click", toggleXray);
  $("#grid").addEventListener("click", () => {
    viewport.showGrid = !viewport.showGrid;
    viewport.sync();
    update();
  });
  $("#projection").addEventListener("click", () => {
    viewport.toggleProjection();
    $("#projection-name").textContent = viewport.orthographic
      ? "Orthographic"
      : "Perspective";
  });
  $("#scene-search").addEventListener("input", renderHierarchy);
  $("#history-button").addEventListener("click", toggleHistory);
  $("#status-history").addEventListener("click", toggleHistory);
  $("#close-history").addEventListener("click", toggleHistory);
  $("#export").addEventListener("click", exportObj);
  $("#help-button").addEventListener("click", () => {
    viewport.cancel();
    $("#help-dialog").showModal();
  });
  $("#close-help").addEventListener("click", () => $("#help-dialog").close());
  $("#help-done").addEventListener("click", () => $("#help-dialog").close());
  const materials = [
    ["Concrete", "#a6aaa9"],
    ["Limestone", "#b8aa94"],
    ["Graphite", "#535e67"],
    ["Clay", "#aa7354"],
    ["Sage", "#849782"],
    ["Chalk", "#d7d4ca"],
  ];
  materials.forEach(([name, color]) => {
    const button = document.createElement("button");
    button.className = "material-tile";
    button.style.setProperty("--swatch", color);
    button.innerHTML = `<span class="material-sample"></span><span>${name}</span>`;
    button.addEventListener("click", () => {
      if (!model.state.selection.length) {
        notify("Select geometry to apply a color.");
        return;
      }
      viewport.cancel();
      model.setMaterial({ id: `color:${color}`, name, color });
    });
    $("#material-grid").append(button);
  });
}

function bindKeyboard() {
  document.addEventListener("keyup", (event) =>
    viewport.navigationKey(event, false),
  );
  document.addEventListener("keydown", (event) => {
    if (
      event.defaultPrevented ||
      event.target.closest("input,textarea,select,[contenteditable=true]") ||
      $("#help-dialog").open
    )
      return;
    if (viewport.navigationKey(event, true)) return;
    if (
      event.target.closest(".object-row") &&
      (event.ctrlKey || event.metaKey) &&
      !event.shiftKey &&
      !event.altKey &&
      event.key.toLowerCase() === "j" &&
      model.state.mode === "object"
    ) {
      event.preventDefault();
      if (!event.repeat) joinObjects();
      return;
    }
    if (document.activeElement !== $("#viewport")) return;
    const key = event.key.toLowerCase();
    const control = event.ctrlKey || event.metaKey;
    if (event.repeat && !viewport.gesture && !viewport.bevelModal) return;
    if (control && !event.altKey && (key === "z" || key === "y")) {
      event.preventDefault();
      if (operations.active || viewport.gesture || viewport.bevelModal) {
        viewport.cancel();
        viewport.setTool("select");
      } else if (key === "y" || event.shiftKey) model.redo();
      else model.undo();
      operations.hideRecent();
      return;
    }
    if (key === "escape") {
      event.preventDefault();
      if (operations.active || viewport.gesture || viewport.bevelModal)
        viewport.cancel();
      else if (operations.draft) setTool("select");
      else if (viewport.selectionAction) viewport.clearSelectionAction();
      else if (viewport.gesture || viewport.selectionBox) viewport.cancel();
      else if (
        ["create", "loopCut", "bevel"].includes(viewport.tool)
      )
        setTool("select");
      else if (viewport.editOrigins) {
        viewport.editOrigins = false;
        update();
      } else model.cancel();
      return;
    }
    // A live gesture consumes its keys; they never fall through to tool switching.
    if (operations.active || viewport.gesture || viewport.bevelModal) {
      if (key === "q" && !control && !event.altKey && !event.shiftKey) {
        event.preventDefault();
        setTool("select");
      } else if (key === "enter") {
        event.preventDefault();
        if (operations.active) viewport.finishOperation();
        else viewport.finishTransform();
      } else if (!control && !event.altKey) {
        if (viewport.bevelModal) {
          if (viewport.typeBevel(event.key)) event.preventDefault();
        } else if (viewport.gesture && viewport.gesture.kind !== "loopCut") {
          if (["x", "y", "z"].includes(key)) {
            event.preventDefault();
            viewport.constrainTransform("xyz".indexOf(key));
          } else if (viewport.typeTransform(key)) event.preventDefault();
        }
      }
      return;
    }
    if (event.repeat) return;
    if (control) {
      if (
        !event.shiftKey &&
        !event.altKey &&
        key === "x" &&
        model.state.mode === "modeling"
      ) {
        event.preventDefault();
        startMeshOperation("dissolve");
        return;
      }
      if (
        !event.shiftKey &&
        !event.altKey &&
        key === "." &&
        model.state.mode === "object"
      ) {
        event.preventDefault();
        toggleOriginEditing();
        return;
      }
      if (
        !event.shiftKey &&
        !event.altKey &&
        key === "j" &&
        model.state.mode === "object"
      ) {
        event.preventDefault();
        joinObjects();
        return;
      }
      if (
        !event.shiftKey &&
        !event.altKey &&
        model.state.mode === "modeling" &&
        ["b", "r"].includes(key)
      ) {
        event.preventDefault();
        if (key === "b") {
          const returnTool = viewport.tool;
          if (returnTool !== "bevel") setTool("bevel");
          viewport.modalReturnTool = returnTool;
          if (!beginBevelFromSelection()) viewport.modalReturnTool = undefined;
        } else setTool("loopCut");
      }
      return;
    }
    if (event.altKey) {
      if (!event.shiftKey && ["a", "z"].includes(key)) {
        event.preventDefault();
        if (key === "a") selectAll(true);
        else toggleXray();
      }
      return;
    }
    if (key === "?") {
      event.preventDefault();
      viewport.cancel();
      $("#help-dialog").showModal();
      return;
    }
    if (event.shiftKey) {
      if (key === "e" && model.state.mode === "modeling") {
        event.preventDefault();
        const returnTool = viewport.tool;
        if (viewport.tool !== "extrude") setTool("extrude");
        viewport.modalReturnTool = returnTool;
        viewport.startTransform(0, viewport.pointer, true);
        if (!viewport.gesture) viewport.modalReturnTool = undefined;
      } else if (key === "a") {
        event.preventDefault();
        setTool("create");
      } else if (key === "d" && model.state.mode === "object") {
        event.preventDefault();
        duplicateObjects();
      }
      return;
    }
    if (key === "m" && model.state.mode === "modeling") {
      event.preventDefault();
      openViewportMenu(viewport.pointer, null, "merge");
    } else if (key === "p") {
      event.preventDefault();
      openViewportMenu(viewport.pointer, null, "separate");
    } else if (key === "f9" && operations.recent()) {
      event.preventDefault();
      switchTab("edit");
      setPanelCollapsed(false);
      $("#operation-properties input")?.focus();
    } else if (key === "tab") {
      event.preventDefault();
      setMode(model.state.mode === "object" ? "modeling" : "object");
    } else if (
      ["1", "2", "3"].includes(key) &&
      model.state.mode === "modeling"
    ) {
      event.preventDefault();
      setDomain({ 1: "vertex", 2: "edge", 3: "face" }[key]);
    } else if (["q", "w", "e", "r", "g"].includes(key)) {
      event.preventDefault();
      setTool(
        { q: "select", w: "move", e: "rotate", r: "scale", g: "move" }[key],
      );
      if (key === "g") viewport.startTransform("free", viewport.pointer, true);
    } else if (key === "/") {
      event.preventDefault();
      viewport.toggleFocus();
    } else if (key === "f") {
      event.preventDefault();
      viewport.frame();
    } else if (key === "a") {
      event.preventDefault();
      selectAll();
    } else if (key === "delete" || key === "backspace") {
      event.preventDefault();
      deleteSelection();
    }
  });
}

function bindTooltips() {
  let timer;
  document.addEventListener("pointerover", (event) => {
    const target = event.target.closest("[title],[data-tooltip]");
    clearTimeout(timer);
    $("#tooltip").hidden = true;
    if (!target) return;
    if (target.title) {
      target.dataset.tooltip = target.title;
      target.removeAttribute("title");
    }
    timer = setTimeout(() => {
      const rect = target.getBoundingClientRect(),
        tip = $("#tooltip");
      tip.textContent = target.dataset.tooltip;
      tip.hidden = false;
      tip.style.left =
        Math.min(innerWidth - tip.offsetWidth - 10, Math.max(8, rect.left)) +
        "px";
      tip.style.top =
        (rect.bottom + tip.offsetHeight + 12 > innerHeight
          ? rect.top - tip.offsetHeight - 7
          : rect.bottom + 7) + "px";
    }, 650);
  });
  document.addEventListener("pointerout", () => {
    clearTimeout(timer);
    $("#tooltip").hidden = true;
  });
  document.addEventListener("pointerdown", () => {
    clearTimeout(timer);
    $("#tooltip").hidden = true;
  });
}

try {
  // Inputs must exist before the viewport's first document-driven update.
  setupInputs();
  viewport = new ModelingViewport($("#viewport"), model, operations, {
    notify,
    gesture,
    change: update,
    bevelSelect: (anchor) => beginBevelFromSelection(anchor),
    selectionChanged,
    contextMenu: openViewportMenu,
  });
  operationEditor = new OperationEditor(
    $("#operation-properties"),
    operations,
    {
      confirm: () => viewport.finishOperation(),
      cancel: () => {
        viewport.cancel();
        viewport.setTool("select");
      },
      hasTarget: () => !!viewport.loopCutHover,
      focusViewport: () => $("#viewport").focus({ preventScroll: true }),
      parametersChanged: (key) => {
        operationFailure = "";
        viewport.operationParameterChanged(key);
      },
      failed: (message) => {
        operationFailure = message;
        update();
      },
    },
  );
  bindActions();
  bindViewportMenu();
  bindKeyboard();
  bindTooltips();
  model.addEventListener("change", update);
  operations.addEventListener("change", update);
  update();
  $("#viewport").focus({ preventScroll: true });
  // Read-only acceptance probes: tests still drive all edits through pointer/keyboard events.
  window.modelingProbe = {
    state: () => model.snapshot(),
    history: () => ({
      past: model.past.map((e) => e.label),
      future: model.future.map((e) => e.label),
      preview: !!model.transaction,
    }),
    gizmo: () => {
      const g = viewport.gizmo();
      return g ? { origin: g.origin, axes: g.axes, rings: g.rings } : null;
    },
    projectedVertices: (objectId = model.state.active) => {
      const object = model.state.objects.find((o) => o.id === objectId);
      return (
        object?.vertices.map((_, i) =>
          viewport.project(viewport.worldVertex(object, i)),
        ) || []
      );
    },
    projectedElement: (objectId, domain, index) => {
      const object = model.state.objects.find((o) => o.id === objectId);
      const vertices = domain === "vertex"
        ? [index]
        : domain === "edge"
          ? edgesOf(object)[index]
          : object.faces[index];
      const world = vertices
        .map((vertex) => worldPoint(object, object.vertices[vertex]))
        .reduce((sum, point) => sum.add(point))
        .divideScalar(vertices.length);
      return { world: world.toArray(), screen: viewport.project(world) };
    },
    projectWorld: (coords) =>
      viewport.project(viewport.camera.position.clone().fromArray(coords)),
    hitAt: (x, y, domain) => clone(viewport.pick({ x, y }, domain)),
    camera: () => ({
      position: viewport.camera.position.toArray(),
      target: viewport.controls.target.toArray(),
      orthographic: viewport.orthographic,
      focus: viewport.focusSession?.ids.slice() || [],
      flying: !!viewport.flight,
      speed: viewport.flySpeed,
    }),
    tool: () => viewport.tool,
    topologySelection: () => ({
      action: viewport.selectionAction,
      preview: [...viewport.selectionPreview],
      hover: clone(viewport.hover),
    }),
    loopCut: () => ({
      phase:
        viewport.gesture?.kind === "loopCut"
          ? viewport.gesture.dragging
            ? "drag"
            : "press"
          : "preview",
      count: operations.value("loopCut", "count"),
      tool: viewport.tool,
      hover: viewport.loopCutHover && {
        objectId: viewport.loopCutHover.objectId,
        seed: viewport.loopCutHover.path.seed,
        faces: [...viewport.loopCutHover.path.faces],
        factor: viewport.loopCutHover.factor,
      },
      preview: clone(
        model.transaction?.operation?.type === "loopCut"
          ? model.transaction.operation
          : null,
      ),
      recent: clone(model.recentOperation("loopCut")?.operation || null),
    }),
    recentOperation: () =>
      clone(model.recentOperation("extrude")?.operation || null),
    bevel: () => ({
      tool: viewport.tool,
      view: operations.phase,
      scope: bevelScope,
      preview: clone(
        model.transaction?.operation?.type === "bevel"
          ? model.transaction.operation
          : null,
      ),
      recent: clone(model.recentOperation("bevel")?.operation || null),
      modal: clone(viewport.bevelModal),
    }),
    display: () => ({
      opacity: viewport.meshes.map((mesh) => mesh.material.opacity),
      xray: viewport.xrayEnabled,
      grid: viewport.grid.visible,
      edgeObjects: viewport.meshGroup.children.filter(
        (child) => child.isLineSegments,
      ).length,
      placementObjects: viewport.ghostGroup.children.length,
      visibleIds: viewport.meshes.map((mesh) => mesh.userData.id),
    }),
  };
} catch (error) {
  $("#fatal-error").hidden = false;
  $("#fatal-error").textContent =
    "The 3D workspace could not start. " + error.message;
  console.error(error);
}

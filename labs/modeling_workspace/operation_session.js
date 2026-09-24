import {
  meshOperationNames,
  isMeshOperation,
  connectionContext,
} from "./mesh_operations.js";
import { extrusionRegion, extrusionStyleForSelection, loopCutFactorRange } from "./document.js";

export const operationNames = {
  extrude: "Extrude",
  bevel: "Bevel",
  loopCut: "Loop cut",
  ...meshOperationNames,
};
const defaults = {
  extrude: { distance: 0, style: "region", closed: true },
  bevel: { width: 0, segments: 2 },
  loopCut: { count: 1, factor: 0.5 },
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

// Both presentation surfaces use this schema, including units and validation.
export function operationFields(op) {
  const number = (key, label, unit, step, min, max, scale = 1) => ({
    key,
    label,
    unit,
    step,
    min,
    max,
    scale,
    overlay: !["profile", "angle"].includes(key),
  });
  const choice = (key, label, options) => ({ key, label, options });
  const material = () =>
    choice("material", "Material", op.materialOptions || [[0, "Surface"]]);
  const toggle = (key, label) =>
    choice(key, label, [
      [true, "On"],
      [false, "Off"],
    ]);
  if (op.type === "bridge")
    return [
      number("cuts", "Cuts", "", 1, 0, 64),
      ...(op.boundaryCount > 2
        ? [
            choice("connect", "Connect", [
              ["pairs", "Pairs"],
              ["sequence", "Sequence"],
              ["closed", "Closed sequence"],
            ]),
          ]
        : []),
      toggle("reverse", "Reverse pairing"),
      ...(op.closedBoundaries
        ? [number("twist", "Twist", "", 1, -1000, 1000)]
        : []),
      ...(op.cuts > 0
        ? [
            choice("curve", "Transition", [
              ["linear", "Straight"],
              ["smooth", "Smooth"],
            ]),
            number("profile", "Profile", "", 0.1, -0.95, 5),
          ]
        : []),
      material(),
    ];
  if (op.type === "fill")
    return [
      choice("output", "Surface", [
        ["polygon", "Polygon"],
        ["triangles", "Triangles"],
      ]),
      material(),
    ];
  if (op.type === "gridFill")
    return [
      number("span", "Span · 0 auto", "", 1, 0, 128),
      number("offset", "Offset", "", 1, -1000, 1000),
      material(),
    ];
  if (op.type === "merge") {
    const methods = [
      ["center", "At center"],
      ["distance", "By distance"],
      ["collapse", "Collapse islands"],
    ];
    if (op.order?.length > 1 && op.domain === "vertex")
      methods.push(["first", "At first"], ["last", "At active"]);
    if (op.domain === "edge") methods.push(["seams", "Weld seams"]);
    if (op.method === "target") methods.push(["target", "At target"]);
    const fields = [choice("method", "Method", methods)];
    if (op.method === "distance")
      fields.push(number("threshold", "Distance", "m", 0.001, 0));
    if (op.method === "seams")
      fields.push(
        number("factor", "Position", "%", 1, 0, 100, 100),
        toggle("reverse", "Reverse pairing"),
        number("twist", "Twist", "", 1, -1000, 1000),
      );
    return fields;
  }
  if (op.type === "dissolve")
    return [
      toggle("planar", "Planar only"),
      number("angle", "Max angle", "°", 1, 0, 180),
      toggle("clean", "Clean collinear points"),
      toggle("preserveMaterial", "Keep material borders"),
      toggle("preserveUV", "Keep UV seams"),
      ...(!op.preserveMaterial ? [material()] : []),
    ];
  if (op.type === "bevel")
    return [
      number("width", "Width", "m", 0.05, 0),
      number("segments", "Segments", "", 1, 1, 8),
    ];
  if (op.type === "loopCut") {
    const range = loopCutFactorRange(op.count) || [0.02, 0.98];
    return [
      number("count", "Cuts", "", 1, 1, 32),
      number(
        "factor",
        "Position",
        "%",
        0.1,
        range[0] * 100,
        range[1] * 100,
        100,
      ),
    ];
  }
  const fields = [number("distance", "Distance", "m", 0.1)];
  if (op.faces?.length > 1)
    fields.push({
      key: "style",
      label: "Method",
      icons: ["region", "individual"],
      options: [
        ["region", "Region"],
        ["individual", "Individual faces"],
      ],
    });
  if (op.isolated)
    fields.push({
      key: "closed",
      label: "Output",
      options: [
        [true, "Solid"],
        [false, "Surface"],
      ],
    });
  return fields;
}

// Owns operation intent and validation. Geometry, source snapshots and history
// remain in ModelingDocument; no widget or gesture keeps another parameter copy.
export class OperationSession extends EventTarget {
  constructor(model) {
    super();
    this.model = model;
    this.draft = null;
    this.error = "";
    this.hiddenRecent = null;
  }
  changed() {
    this.dispatchEvent(new Event("change"));
  }
  get active() {
    const op = this.model.transaction?.operation;
    return operationNames[op?.type] ? op : null;
  }
  get phase() {
    if (this.active)
      return this.model.transaction.replacing ? "revising" : "preview";
    return this.draft ? "armed" : "idle";
  }
  recent() {
    const entry = this.model.recentOperation();
    return entry !== this.hiddenRecent && operationNames[entry?.operation.type]
      ? entry : null;
  }
  hideRecent() {
    this.hiddenRecent = this.model.past.at(-1) || null;
    this.changed();
  }
  arm(type) {
    this.cancel();
    this.draft = defaults[type] ? { type, ...defaults[type] } : null;
    this.changed();
  }
  value(type, key) {
    return (
      this.active?.type === type
        ? this.active
        : this.draft?.type === type
          ? this.draft
          : defaults[type]
    )[key];
  }
  configure(values) {
    if (this.active) return this.preview(values);
    if (!this.draft) return false;
    if (!this.validate({ ...this.draft, ...values })) {
      this.changed();
      return false;
    }
    Object.assign(this.draft, values);
    this.changed();
    return true;
  }
  changeParameter(key, value, revise = false) {
    const op =
      this.active || (revise ? this.recent()?.operation : this.presentation());
    if (!op) return false;
    const values = { [key]: value };
    if (key === "count" && loopCutFactorRange(value)) {
      const [min, max] = loopCutFactorRange(value);
      values.factor = Math.max(min, Math.min(max, op.factor));
    }
    if (!this.active) {
      if (revise) {
        if (!this.begin(op.type, {}, true)) return false;
      } else {
        if (isMeshOperation(op.type) && this.model.componentCount) {
          if (!this.begin(op.type)) return false;
          return this.preview(values);
        }
        if (!this.configure(values)) return false;
        if (op.type !== "extrude" || key !== "distance") return true;
        if (!this.begin(op.type)) return false;
      }
    }
    return this.preview(values);
  }
  presentation() {
    if (this.model.state.mode !== "modeling") return null;
    if (this.active) return this.active;
    if (this.draft?.type === "bevel") return null;
    if (this.draft?.type === "extrude") {
      const faces = this.model.state.elements;
      if (this.model.state.domain !== "face" || !faces.length) return null;
      const style = extrusionStyleForSelection(this.model.componentGroups, this.draft.style);
      const region = extrusionRegion(
        this.model.active,
        faces,
        style,
      );
      return { ...this.draft, style, faces, isolated: region.isolated };
    }
    if (isMeshOperation(this.draft?.type)) {
      const input =
        this.model
          .meshInputs(this.draft.type)
          .find((i) => i.object.id === this.model.state.active) ||
        this.model.meshInputs(this.draft.type)[0];
      return input
        ? {
            ...this.draft,
            domain: this.model.state.domain,
            order: this.model.inputOrder(input),
            ...connectionContext(
              input.object,
              this.model.state.domain,
              input.elements,
            ),
            materialOptions: (
              input.object.materials || [{ name: "Surface" }]
            ).map((slot, i) => [i, slot.name]),
          }
        : null;
    }
    return this.draft;
  }
  begin(type, context = {}, revise = false) {
    const settings = revise
      ? this.recent()?.operation
      : this.draft?.type === type
        ? this.draft
        : defaults[type];
    if (!settings || (revise && settings.type !== type)) return false;
    this.error = "";
    const inferredStyle = type === "extrude" && !revise
      ? extrusionStyleForSelection(this.model.componentGroups, settings.style)
      : settings.style;
    const started =
      type === "extrude"
        ? this.model.beginExtrusion(revise, inferredStyle)
        : type === "bevel"
          ? this.model.beginBevel(revise, !!context.whole)
          : type === "loopCut"
            ? this.model.beginLoopCut(context.seed, revise, context.objectId)
            : isMeshOperation(type)
              ? this.model.beginMeshEdit(type, settings, revise, context)
              : false;
    if (!started) {
      this.error =
        type === "extrude"
          ? extrusionRegion(
              this.model.active,
              this.model.state.elements,
              settings.style,
            ).error || "No valid faces."
          : "No valid target for this operation.";
      this.changed();
      return false;
    }
    if (!revise) {
      const op = this.active;
      for (const key of Object.keys(defaults[type])) {
        // A non-isolated extrusion must never gain a bottom cap.
        op[key] =
          key === "closed" ? settings[key] && op.isolated : settings[key];
      }
      if (type === "extrude") op.style = inferredStyle;
      if (type === "bridge" && op.boundaryCount >= 3 && op.boundaryCount % 2 === 1 &&
          op.connect === "pairs") {
        op.connect = "sequence";
      }
    }
    this.draft = null;
    this.changed();
    return true;
  }
  validate(op) {
    this.error = "";
    for (const field of operationFields(op)) {
      const value = op[field.key];
      const displayed = value * (field.scale || 1);
      const valid = field.options
        ? field.options.some(([option]) => option === value)
        : Number.isFinite(value) &&
          (field.min === undefined || displayed >= field.min) &&
          (field.max === undefined || displayed <= field.max) &&
          (![
            "count",
            "segments",
            "cuts",
            "twist",
            "span",
            "offset",
            "material",
          ].includes(field.key) ||
            Number.isInteger(value));
      if (!valid) {
        this.error = `Invalid ${field.label.toLowerCase()}.`;
        break;
      }
    }
    return !this.error;
  }
  preview(values) {
    if (!this.active) return false;
    const op = { ...this.active, ...values };
    this.error = "";
    this.validate(op);
    if (!this.error) {
      this.error = isMeshOperation(op.type)
        ? this.model.previewMeshEdit(op)
        : op.type === "extrude"
          ? this.model.previewExtrusion(op.distance, op.closed, op.style)
          : op.type === "bevel"
            ? this.model.previewBevel(op.width, op.segments)
            : this.model.previewLoopCut(op.factor, op.count)
              ? ""
              : "No valid cut at this position.";
      if (this.error && op.type === "dissolve" && !this.model.transaction?.replacing &&
          op.planar === false && !Object.hasOwn(values, "planar")) {
        const planar = { ...op, planar: true };
        if (!this.model.previewMeshEdit(planar)) this.error = "";
      }
    }
    this.error ||= "";
    this.changed();
    return !this.error;
  }
  commit() {
    if (!this.active || this.error) return false;
    this.draft = null;
    this.model.commit();
    return true;
  }
  cancel() {
    // Cancelling a preview does not deselect an armed tool. arm(null) ends
    // that tool intent; selection and framing can safely cancel geometry alone.
    this.error = "";
    if (this.active) this.model.cancel();
  }
}

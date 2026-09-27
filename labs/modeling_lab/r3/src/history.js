import { clone } from './mesh.js';

export class History {
  constructor() { this.entries = []; this.position = 0; }

  push(before, after, kind, name, level) {
    if (JSON.stringify(before) === JSON.stringify(after)) return false;
    this.entries.length = this.position;
    if (kind === 'selection' && this.position && this.entries[this.position - 1].kind === 'selection' &&
        this.entries[this.position - 1].level === level) {
      this.entries[this.position - 1].after = clone(after);
    } else {
      this.entries.push({ before: clone(before), after: clone(after), kind, name, level });
      this.position++;
    }
    return true;
  }

  replaceLast(after) {
    if (!this.position) return;
    this.entries[this.position - 1].after = clone(after);
  }

  undo() {
    if (!this.position) return null;
    return clone(this.entries[--this.position].before);
  }

  redo() {
    if (this.position === this.entries.length) return null;
    return clone(this.entries[this.position++].after);
  }
}

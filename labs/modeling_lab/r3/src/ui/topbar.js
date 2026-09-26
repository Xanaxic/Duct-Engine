export function renderTopbar(app) {
  for (const button of document.querySelectorAll('[data-mode]')) {
    button.classList.toggle('selected', button.dataset.mode === app.level);
  }
  const face = document.querySelector('[data-component="face"]');
  face.disabled = app.level !== 'modeling';
  face.classList.toggle('selected', app.level === 'modeling');
  face.title = app.level === 'modeling' ? 'Face selection' : 'Not in R3';
  document.querySelector('#components').classList.toggle('hidden', app.level === 'object');
  const snap = document.querySelector('#snap-btn');
  snap.classList.toggle('on', app.snap);
  snap.setAttribute('aria-pressed', String(app.snap));
  document.querySelector('#tris-btn').classList.toggle('on', app.tris);
  document.querySelector('#tris-btn').classList.toggle('hidden', app.level === 'object');
  document.querySelector('#undo-btn').disabled = !app.history.position;
  document.querySelector('#redo-btn').disabled = app.history.position >= app.history.entries.length;
}

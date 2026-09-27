export function renderTopbar(app) {
  for (const button of document.querySelectorAll('[data-mode]')) {
    button.classList.toggle('selected', button.dataset.mode === app.input.active.toolbox);
  }
  const domain = app.input.active.componentMode?.();
  for (const button of document.querySelectorAll('[data-component]')) {
    button.disabled = !domain;
    button.classList.toggle('selected', button.dataset.component === domain);
    button.title = domain ? `${button.dataset.component} selection` : 'Not in R3';
  }
  document.querySelector('#components').classList.toggle('hidden', !domain);
  const snap = document.querySelector('#snap-btn');
  snap.classList.toggle('on', app.snap);
  snap.setAttribute('aria-pressed', String(app.snap));
  document.querySelector('#tris-btn').classList.toggle('on', app.tris);
  document.querySelector('#tris-btn').classList.toggle('hidden', !domain);
  document.querySelector('#undo-btn').disabled = !app.history.position;
  document.querySelector('#redo-btn').disabled = app.history.position >= app.history.entries.length;
  document.querySelector('#space-label').textContent = app.arrange.space === 'world' ? 'World' : 'Local';
  document.querySelector('#space-btn').title = 'World / Local';
  for (const button of document.querySelectorAll('[data-rail]')) {
    button.classList.toggle('active', button.dataset.rail === app.input.active.gizmoTool?.());
  }
  document.querySelector('#focus-split').classList.toggle('on', Boolean(app.arrange.focusIds));
  document.querySelector('#focus-btn').classList.toggle('active', Boolean(app.arrange.focusIds));
  const focusLabel = document.querySelector('#focus-label');
  focusLabel.classList.toggle('hidden', !app.arrange.focusIds);
  focusLabel.textContent = app.arrange.focusMode === 'ghost' ? 'GHOST' : 'HIDE';
}

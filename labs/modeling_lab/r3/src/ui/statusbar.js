export function renderStatusbar(app) {
  const count = app.input.active.selectionCount();
  const noun = app.input.active.selectionNoun;
  document.querySelector('#selection-count').textContent = noun
    ? `${count} ${noun}${count === 1 ? '' : 's'} Selected` : `${count} Selected`;
  document.querySelector('#status-hints').textContent = app.status;
}

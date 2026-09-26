export function renderStatusbar(app) {
  const count = app.scene.selectedObjectIds.length;
  document.querySelector('#selection-count').textContent = `${count} Object${count === 1 ? '' : 's'} Selected`;
  document.querySelector('#status-hints').textContent = app.status;
}

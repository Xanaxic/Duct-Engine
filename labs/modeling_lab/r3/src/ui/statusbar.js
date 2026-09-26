export function renderStatusbar(app) {
  const count = app.scene.selectedObjectIds.length;
  document.querySelector('#selection-count').textContent = `${count} Object${count === 1 ? '' : 's'} Selected`;
  document.querySelector('#status-hints').innerHTML = app.verb.active
    ? `<span>${app.status}</span>`
    : `<span><kbd>Tab</kbd> edit level</span><span><kbd>F</kbd> frame</span>
      <span><kbd>/</kbd> focus</span>
      <span><kbd>Shift</kbd> add selection</span><span><kbd>RMB</kbd> + WASDQE fly</span>`;
}

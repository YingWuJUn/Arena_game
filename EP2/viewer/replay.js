// A local JSONL file or the gzip stream embedded by tools/replay_html.py.
function openReplay(start) {
  const gate = document.querySelector('#open');
  const picker = document.querySelector('#file');
  const state = document.querySelector('#state');
  const main = document.querySelector('main');
  let loading = false;

  async function load(blob) {
    if (!blob || loading) return;
    loading = true;
    state.textContent = '正在读取对局…';
    try {
      const header = new Uint8Array(await blob.slice(0, 2).arrayBuffer());
      const stream = header[0] === 31 && header[1] === 139
        ? blob.stream().pipeThrough(new DecompressionStream('gzip')) : blob.stream();
      const text = await new Response(stream).text();
      const records = text.trim().split(/\r?\n/).map(line => JSON.parse(line));
      const map = records[0], end = records.at(-1);
      if (map.type !== 'map' || map.format !== 'ep2.match.5' || end.type !== 'end' ||
          end.round !== records.length - 3 || !Array.isArray(map.bots) ||
          !map.bots.every(name => typeof name === 'string' && /^[\w.-]+$/.test(name)) ||
          !records.slice(1, -1).every((frame, i) => frame.round === i &&
            frame.sides.every(side => side.every(Number.isFinite)))) {
        throw Error('请选择 EP2 逐帧录像，文件名不含 .orders 或 .result。');
      }
      gate.hidden = true;
      main.hidden = false;
      await start(records);
    } catch (e) {
      main.hidden = true;
      gate.hidden = false;
      state.textContent = '无法打开对局。' + e.message;
      loading = false;
      picker.value = '';
    }
  }
  picker.addEventListener('change', () => load(picker.files[0]));
  window.addEventListener('dragover', e => e.preventDefault());
  window.addEventListener('drop', e => {
    e.preventDefault();
    if (!gate.hidden) load(e.dataTransfer.files[0]);
  });
  const embedded = document.querySelector('#embedded').textContent.trim();
  if (embedded) load(new Blob([Uint8Array.from(atob(embedded), c => c.charCodeAt(0))]));
}

'use strict';
const byId = id => document.getElementById(id);
const icons = {
  screen: '<rect x="2" y="4" width="20" height="14" rx="2"/><path d="M8 21h8m-4-3v3"/>',
  grid: '<rect x="3" y="3" width="7" height="7" rx="1.5"/><rect x="14" y="3" width="7" height="7" rx="1.5"/><rect x="3" y="14" width="7" height="7" rx="1.5"/><rect x="14" y="14" width="7" height="7" rx="1.5"/>',
  open: '<path d="M3 19V5a1 1 0 0 1 1-1h5l2 3h7a1 1 0 0 1 1 1v2"/><path d="m3 19 3-9h16l-3 9z"/>',
  download: '<path d="M12 3v12m-5-5 5 5 5-5M4 16v4h16v-4"/>',
  settings: '<circle cx="12" cy="12" r="3.3"/><path d="m10 2-1 2.4-2 .95-2.45-.4L2.4 8.6 4 10.9v2.2l-1.6 2.3 2.15 3.65 2.45-.4 2 .95 1 2.4h4l1-2.4 2-.95 2.45.4 2.15-3.65-1.6-2.3v-2.2l1.6-2.3-2.15-3.65-2.45.4-2-.95L14 2z"/>',
  expand: '<path d="M4 9V4h5m6 0h5v5M4 15v5h5m6 0h5v-5"/>',
  shrink: '<path d="M9 4v5H4m11-5v5h5M9 20v-5H4m11 5v-5h5"/>',
  prev: '<path d="M5 5v14"/><path d="M19 5 8 12l11 7z" fill="currentColor"/>',
  next: '<path d="M19 5v14"/><path d="m5 5 11 7-11 7z" fill="currentColor"/>',
  play: '<path d="m7.5 4 12 8-12 8z" fill="currentColor"/>',
  pause: '<rect x="6" y="5" width="3.5" height="14" rx="1" fill="currentColor"/><rect x="14.5" y="5" width="3.5" height="14" rx="1" fill="currentColor"/>',
  sound: '<path d="M3 9h4l5-4v14l-5-4H3zm13 0q3 3 0 6m3-9q6 6 0 12"/>',
  mute: '<path d="M3 9h4l5-4v14l-5-4H3zM16 10l5 5m0-5-5 5"/>',
  camera: '<path d="M4 7h3l2-3h6l2 3h3a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V9a2 2 0 0 1 2-2z"/><circle cx="12" cy="13" r="4"/>',
  plus: '<path d="M12 4v16M4 12h16"/>',
  up: '<path d="m6 10 6-6 6 6m-6-6v16"/>',
  down: '<path d="m6 14 6 6 6-6m-6 6V4"/>',
  copy: '<rect x="8" y="8" width="13" height="13" rx="2"/><path d="M5 16H4q-1 0-1-2V5q0-2 2-2h10q1 0 1 2"/>',
  trash: '<path d="M3 6h18m-15 0 1 15h10l1-15M9 6V3h6v3m-5 4v7m4-7v7"/>',
  clear: '<path d="M4 5h16M4 11h10M4 17h6m6-2 5 5m0-5-5 5"/>',
  list: '<path d="M9 5h12M9 12h12M9 19h12M3 5h1m-1 7h1m-1 7h1"/>',
  close: '<path d="m5 5 14 14m0-14L5 19"/>',
  wave: '<path d="M4 10v4m4-8v12m4-15v18m4-13v8m4-6v4"/>',
  image: '<rect x="3" y="4" width="18" height="16" rx="3"/><circle cx="15" cy="9" r="2"/><path d="m4 17 6-6 8 8"/>'
};
function icon(name) {
  const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  for (const [key, val] of Object.entries({
    viewBox: '0 0 24 24', fill: 'none', stroke: 'currentColor', 'stroke-width': '1.8',
    'stroke-linecap': 'round', 'stroke-linejoin': 'round', 'aria-hidden': 'true'
  })) svg.setAttribute(key, val);
  svg.innerHTML = icons[name];
  return svg;
}
function tool(id, glyph, label) {
  const btn = byId(id);
  btn.replaceChildren(icon(glyph));
  btn.title = label;
  btn.setAttribute('aria-label', label);
}
for (const el of document.querySelectorAll('[data-icon]')) el.prepend(icon(el.dataset.icon));
function bytesOf(str) {
  if (Uint8Array.fromBase64) return Uint8Array.fromBase64(str);
  const chars = atob(str);
  const bytes = new Uint8Array(chars.length);
  for (let i = 0; i < bytes.length; i++) bytes[i] = chars.charCodeAt(i);
  return bytes;
}
const span = (cls, text) => {
  const el = document.createElement('span');
  el.className = cls;
  if (text !== undefined) el.textContent = text;
  return el;
};
const orders = ['loop', 'shuffle', 'once', 'daily', 'loop', 'loop'];
const scales = ['cover', 'contain', 'stretch', 'center'];
const pad = num => String(num).padStart(2, '0');
const time = minute => pad(Math.floor(minute / 60)) + ':' + pad(minute % 60);
const asMinutes = str => Number(str.slice(0, 2)) * 60 + Number(str.slice(3, 5));
const titleOf = file => file.name.replace(/\.[^.]+$/, '') || file.name;
const local = () => {
  const d = new Date();
  return ((d.getHours() * 60 + d.getMinutes()) * 60 + d.getSeconds()) * 1000 + d.getMilliseconds();
};
const isMedia = file => /^(?:image|video)\//.test(file.type) ||
  /\.(?:mp4|mov|webm|m4v|mkv|avif|gif|png|jpe?g|bmp|heic|heif|webp)$/i.test(file.name);
const isVideo = file => file.type.startsWith('video/') || /\.(mp4|mov|m4v|webm|mkv)$/i.test(file.name);
const dataUrl = img => 'data:image/webp;base64,' + img;
const files = WD.examples.map((item, index) => ({
  builtin: index, name: item.name, video: item.video, thumbnail: dataUrl(item.poster || item.payload)
}));
const exampleSteps = () => WD.examples.map((item, i) => ({
  file: files[i], minute: asMinutes(item.time), seconds: item.seconds, fit: 0
}));
const blobOf = file => {
  if (file.blob) return file.blob;
  const item = WD.examples[file.builtin];
  return new Blob([bytesOf(item.payload)], {type: file.video ? 'video/mp4' : 'image/webp'});
};

const state = {
  steps: exampleSteps(), index: 0, mode: 0, gain: 0, lastGain: 25, manual: true, stopped: false,
  filter: 'all', saving: false, panel: 'player', theme: 'auto', large: false, editing: false
};
let engine, toastTimer;
function notify(msg) {
  const el = byId('toast');
  el.textContent = msg;
  el.hidden = false;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { el.hidden = true; }, 4500);
}
function download(blob, name) {
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = name;
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 30000);
}
function selected() { return state.steps[state.index]; }
function active() {
  return !state.manual && !state.stopped && !document.hidden && !state.editing &&
    state.panel === 'player' && !byId('prefs').open;
}
function availableMinute(start, items = state.steps) {
  const taken = new Set(items.map(item => item.minute));
  while (taken.has(start % 1440)) start++;
  return start % 1440;
}
function prepare(steps, mode) {
  engine.reset();
  for (const s of steps) if (!engine.add(s.seconds, s.minute, s.fit)) return false;
  return !!engine.valid(mode);
}
function savePlan() {
  if (!prepare(state.steps, state.mode)) { notify('Добавьте файлы и проверьте время шагов.'); return; }
  const lines = ['WallpaperDesk/1\t' + orders[state.mode]];
  if (state.mode === 4) lines.push('# WallpaperDesk:theme');
  if (state.mode === 5) lines.push('# WallpaperDesk:signin');
  const unique = new Map();
  for (const s of state.steps) {
    const name = s.file.name;
    if (unique.has(name) && unique.get(name) !== s.file) {
      notify('У разных файлов совпадают имена. Переименуйте «' + name + '».');
      return;
    }
    unique.set(name, s.file);
    lines.push([s.seconds, time(s.minute), scales[s.fit], name].join('\t'));
  }
  download(new Blob([lines.join('\n') + '\n'], {type: 'text/plain;charset=utf-8'}), 'WallpaperDesk.wdlist');
}

async function parsePlan(doc, catalog) {
  if (!doc.size || doc.size > 4194304) throw Error('Размер плейлиста должен быть от 1 байта до 4 МБ.');
  const raw = new Uint8Array(await doc.arrayBuffer());
  const ptr = engine.buffer(raw.length);
  if (!ptr) throw Error('Не удалось выделить память для плейлиста.');
  try {
    new Uint8Array(engine.memory.buffer, ptr, raw.length).set(raw);
    const count = engine.parse();
    if (!count) throw Error('Проверьте формат .wdlist и время шагов.');
    const mem = new Uint8Array(engine.memory.buffer);
    const decoder = new TextDecoder('utf-8', { fatal: true });
    const steps = [];
    for (let i = 0; i < count; i++) {
      const first = engine.path(i);
      const path = decoder.decode(mem.subarray(first, mem.indexOf(0, first)));
      const leaf = path.split(/[\\/]/).pop().normalize('NFC');
      const file = catalog.get(leaf);
      if (!file) throw Error('Добавьте файл «' + leaf + '» вместе с плейлистом.');
      steps.push({file, seconds: engine.field(i, 0), minute: engine.field(i, 1), fit: engine.field(i, 2)});
    }
    return {steps, mode: engine.mode()};
  } finally { engine.release(); }
}

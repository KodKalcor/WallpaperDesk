'use strict';
const rows = byId('rows');
const thumbs = new WeakMap();
let prior = -1;
function renderThumb(holder, file) {
  if (file.thumbnail) {
    const img = new Image();
    img.alt = '';
    img.loading = 'lazy';
    img.decoding = 'async';
    img.src = file.thumbnail;
    holder.replaceChildren(img);
  } else holder.replaceChildren(icon(file.video ? 'play' : 'image'));
}
function updateThumbs(file) {
  document.querySelectorAll('.thumb').forEach(el => {
    if (thumbs.get(el) === file) renderThumb(el, file);
  });
}
const lazy = new IntersectionObserver(entries => {
  for (const entry of entries) {
    if (!entry.isIntersecting) continue;
    const holder = entry.target;
    lazy.unobserve(holder);
    const file = thumbs.get(holder);
    if (!file || file.thumbnail || file.loading || file.video || !file.blob) continue;
    file.loading = true;
    const img = new Image();
    const url = URL.createObjectURL(file.blob);
    img.onload = () => {
      try {
        const c = document.createElement('canvas');
        const ratio = Math.min(1, 352 / Math.max(img.naturalWidth, img.naturalHeight));
        c.width = Math.max(1, Math.round(img.naturalWidth * ratio));
        c.height = Math.max(1, Math.round(img.naturalHeight * ratio));
        c.getContext('2d').drawImage(img, 0, 0, c.width, c.height);
        file.thumbnail = c.toDataURL('image/jpeg', 0.84);
        updateThumbs(file);
      } finally { URL.revokeObjectURL(url); file.loading = false; }
    };
    img.onerror = () => { URL.revokeObjectURL(url); file.loading = false; };
    img.src = url;
  }
});
function preview(file) {
  const box = span(file.video ? 'thumb video' : 'thumb');
  thumbs.set(box, file);
  renderThumb(box, file);
  if (!file.thumbnail && !file.video) lazy.observe(box);
  return box;
}
function clearBoxes(container) {
  for (const box of container.querySelectorAll('.thumb')) lazy.unobserve(box);
  container.replaceChildren();
}
function rowText(s, i) {
  const length = state.mode === 4 ? (['светлая тема', 'тёмная тема'][i] || 'вручную') :
    state.mode === 3 ? time(s.minute) :
    (s.seconds ? s.seconds + ' с' : s.file.video ? 'до конца' : '60 с');
  return (s.file.video ? 'Видео' : 'Фото') + '  ·  ' + length;
}
function renderQueue() {
  clearBoxes(rows);
  prior = -1;
  const list = document.createDocumentFragment();
  state.steps.forEach((s, i) => {
    const item = document.createElement('button');
    item.className = 'row';
    item.title = s.file.name;
    const label = span('name');
    label.append(span('rowName', titleOf(s.file)), span('sub', rowText(s, i)));
    item.append(preview(s.file), label, span('orderNumber', pad(i + 1)));
    item.onclick = () => { start(i); changed(); };
    list.append(item);
  });
  if (!state.steps.length) list.append(span('empty', 'Выберите «Добавить» или откройте библиотеку.'));
  rows.append(list);
}

function controls() {
  const count = state.steps.length, index = state.index;
  const step = selected();
  byId('count').textContent = count;
  if (prior >= 0 && rows.children[prior]?.matches('.row')) {
    const old = rows.children[prior];
    old.removeAttribute('aria-current');
    old.lastElementChild.replaceWith(span('orderNumber', pad(prior + 1)));
  }
  if (step) {
    const item = rows.children[index];
    item.setAttribute('aria-current', 'true');
    item.lastElementChild.replaceWith(icon('wave'));
    const rect = item.getBoundingClientRect(), box = rows.getBoundingClientRect();
    if (rect.top < box.top) rows.scrollTop += rect.top - box.top - 4;
    else if (rect.bottom > box.bottom) rows.scrollTop += rect.bottom - box.bottom + 4;
  }
  prior = index;
  for (const btn of byId('order').children) btn.setAttribute('aria-pressed', Number(btn.dataset.order) === (state.mode === 5 ? 0 : state.mode));
  byId('step').textContent = step ? (index + 1) + ' из ' + count : '';
  byId('lengthGroup').hidden = state.mode === 3 || state.mode === 4;
  byId('clockGroup').hidden = state.mode !== 3;
  byId('clock').value = time(step?.minute || 0);
  byId('duration').value = step?.seconds ?? 0;
  byId('fit').value = step?.fit ?? 0;
  byId('durationHint').textContent = state.mode === 3 ? 'Укажите разное местное время для каждого шага.' :
    state.mode === 4 ? 'Первый шаг для светлой темы системы, второй для тёмной. Остальные можно выбрать вручную.' :
    state.mode === 5 ? 'При входе в Windows меняется один шаг. Здесь действует цикл с указанной длительностью.' :
    'Значение 0 показывает фото на минуту, а видео — до конца ролика.';
  for (const id of ['fit','clock','duration','remove','clear','export']) byId(id).disabled = !step;
  byId('up').disabled = index <= 0;
  byId('down').disabled = index < 0 || index >= count - 1;
  byId('repeat').disabled = !step || count >= 512;
  byId('add').disabled = count >= 512;
}

function rebuild(index) {
  renderQueue();
  start(index);
  changed();
}
function addSteps(items) {
  if (items.length + state.steps.length > 512) { notify('В плейлисте может быть до 512 шагов.'); return; }
  const first = state.steps.length;
  for (const file of items) {
    const minute = availableMinute(state.steps.length * 60);
    state.steps.push({file, seconds: 0, minute, fit: 0});
  }
  rebuild(first);
}
function reorder(direction) {
  const i = state.index, j = i + direction;
  if (j < 0 || j >= state.steps.length) return;
  [state.steps[i], state.steps[j]] = [state.steps[j], state.steps[i]];
  rebuild(j);
}
byId('repeat').onclick = () => {
  const s = selected();
  if (!s || state.steps.length >= 512) return;
  state.steps.splice(state.index + 1, 0, {...s, minute: availableMinute(s.minute + 1)});
  rebuild(state.index + 1);
};
byId('up').onclick = () => reorder(-1);
byId('down').onclick = () => reorder(1);
byId('remove').onclick = () => {
  state.steps.splice(state.index, 1);
  rebuild(Math.min(state.index, state.steps.length - 1));
};
byId('clear').onclick = () => {
  if (!state.steps.length) return;
  if (state.steps.length > 1 && !confirm('Очистить плейлист? Файлы останутся в библиотеке.')) return;
  state.steps = [];
  rebuild(-1);
};
for (const btn of byId('order').children) btn.onclick = () => {
  state.mode = Number(btn.dataset.order);
  const items = state.steps;
  if (state.mode === 3 && items.length && !prepare(items, 3)) {
    items.forEach((step, i) => { step.minute = Math.floor(i * 1440 / items.length); });
    notify('Одинаковые времена заменены равными интервалами. Их можно изменить.');
  }
  rebuild(-1);
};
byId('fit').onchange = e => {
  if (!selected()) return;
  selected().fit = Number(e.target.value);
  display.className = scales[selected().fit];
  changed();
};
for (const id of ['duration','clock']) {
  const field = byId(id);
  field.onfocus = () => { state.editing = true; activity(); };
  field.onblur = () => { state.editing = false; activity(); };
  field.onkeydown = e => { if (e.key === 'Enter') field.blur(); };
  field.onchange = () => {
    const s = selected();
    if (!s) return;
    if (id === 'clock') {
      const minute = asMinutes(field.value);
      if (!field.validity.valid || !field.value || minute >= 1440 ||
          state.steps.some(t => t !== s && minute === t.minute)) {
        field.value = time(s.minute);
        notify('Укажите уникальное время начала шага.');
        return;
      }
      s.minute = minute;
    } else {
      if (!field.validity.valid || !field.value || !Number.isInteger(Number(field.value))) {
        field.value = s.seconds;
        notify('Укажите целое число от 0 до 86400.');
        return;
      }
      s.seconds = Number(field.value);
    }
    rebuild(state.mode === 3 ? -1 : state.index);
  };
}

function forget(file) {
  const used = state.steps.some(s => s.file === file);
  if (file.builtin !== undefined || !confirm('Убрать «' + file.name + '» из библиотеки' +
    (used ? ' и плейлиста' : '') + '? Исходный файл сохранится.')) return;
  files.splice(files.indexOf(file), 1);
  if (used) {
    const current = selected();
    state.steps = state.steps.filter(s => s.file !== file);
    rebuild(state.steps.indexOf(current));
  }
  renderLibrary();
  changed();
}

function renderLibrary() {
  const container = byId('tiles');
  clearBoxes(container);
  const needle = byId('search').value.toLocaleLowerCase().trim();
  const custom = customFiles();
  const items = [...custom].reverse().concat(files.slice(0, sampleCount));
  byId('total').textContent = items.length;
  for (const b of byId('filter').children) b.setAttribute('aria-pressed', b.dataset.kind === state.filter);
  for (const file of items) {
    if ((state.filter !== 'all' && state.filter !== (file.video ? 'video' : 'photo')) ||
        !file.name.toLocaleLowerCase().includes(needle)) continue;
    const tile = document.createElement('div');
    tile.className = 'asset';
    const button = document.createElement('button');
    button.className = 'card tile';
    button.title = 'Добавить в плейлист — ' + file.name;
    const caption = span('caption');
    caption.append(span('rowName', titleOf(file)), icon('plus'));
    button.append(preview(file), caption);
    button.onclick = () => {
      const before = state.steps.length;
      addSteps([file]);
      if (state.steps.length > before) {
        notify('Добавлено в плейлист — ' + titleOf(file) + '.');
        state.manual = true;
      }
    };
    tile.append(button);
    if (file.blob) {
      const remove = document.createElement('button');
      remove.className = 'forget square';
      remove.title = 'Убрать из библиотеки — ' + file.name;
      remove.setAttribute('aria-label', remove.title);
      remove.append(icon('trash'));
      remove.onclick = () => forget(file);
      tile.append(remove);
    }
    container.append(tile);
  }
  if (!container.childElementCount) container.append(span('empty', 'По этому запросу ничего не найдено.'));
}
function panel(key) {
  state.panel = key;
  for (const item of ['player','library']) {
    byId(item).hidden = item !== key;
    byId(item + 'Tab').setAttribute('aria-pressed', item === key);
  }
  if (key === 'library') renderLibrary();
  else clearBoxes(byId('tiles'));
  activity();
}
byId('playerTab').onclick = () => panel('player');
byId('libraryTab').onclick = () => panel('library');
byId('search').oninput = renderLibrary;
for (const btn of byId('filter').children) btn.onclick = () => { state.filter = btn.dataset.kind; renderLibrary(); };
byId('examples').onclick = () => {
  state.manual = true;
  state.mode = 0;
  state.steps = exampleSteps();
  panel('player');
  rebuild(0);
};
byId('preferences').onclick = () => { byId('prefs').showModal(); activity(); };
byId('close').onclick = () => byId('prefs').close();
byId('prefs').addEventListener('close', activity);

async function init() {
  document.querySelectorAll("main,header").forEach(el => { el.inert = true; });
  setTheme();
  const module = await WebAssembly.instantiate(bytesOf(WD.wasm));
  engine = module.instance.exports;
  engine._initialize();
  try { await restore(); }
  catch {
    byId('saveLocal').disabled = !storage;
    byId('saved').textContent = storage ? 'Не удалось прочитать сохранённую копию.' :
      'В этом браузере локальное хранилище недоступно.';
  }
  setTheme();
  sound();
  renderQueue();
  start(state.mode === 3 || state.mode === 4 ? -1 : state.index);
  document.querySelectorAll("main,header").forEach(el => { el.inert = false; });
}
init().catch(e => {
  console.error(e);
  placeholder('Для запуска нужен современный браузер с поддержкой WebAssembly.');
});

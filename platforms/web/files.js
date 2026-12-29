'use strict';
// A user must opt in before any local copies or preferences are persisted.
const sampleCount = files.length;
const customFiles = () => files.slice(sampleCount);
const normalize = name => name.normalize('NFC');
const validName = name => name && !/[:\\/\u0000-\u001f\u007f]/.test(name) && name !== '.' && name !== '..';
const newAsset = blob => ({name: normalize(blob.name), video: isVideo(blob), blob});
const catalogOf = list => new Map(list.map(file => [file.name, file]));
const deviceTheme = matchMedia('(prefers-color-scheme: dark)');
function setTheme() {
  const system = deviceTheme.matches ? 'dark' : 'light';
  document.documentElement.dataset.theme = state.theme === 'auto' ? system : state.theme;
  byId('theme').value = state.theme;
}
deviceTheme.addEventListener?.('change', () => {
  setTheme();
  if (state.mode !== 4 || !engine) return;
  engine.appearance(deviceTheme.matches);
  tick();
});

let storage, saveTimer = 0, persisted = new Map(), writes = Promise.resolve(), storeBytes = false;
const transactionDone = tx => new Promise((resolve, reject) => {
  tx.oncomplete = resolve;
  tx.onabort = tx.onerror = () => reject(tx.error);
});
async function restore() {
  storage = await new Promise((resolve, reject) => {
    const req = indexedDB.open('io.github.kodkalcor.wallpaperdesk', 1);
    req.onupgradeneeded = () => {
      req.result.createObjectStore('session');
      req.result.createObjectStore('media');
    };
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
    req.onblocked = () => reject(Error('storage'));
  });
  const tx = storage.transaction(['session', 'media']);
  const settings = tx.objectStore('session').get('current');
  const media = tx.objectStore('media').getAll();
  await transactionDone(tx);
  const rec = settings.result;
  if (!rec) return;
  const custom = media.result.map(value => newAsset(value.bytes instanceof ArrayBuffer ?
    new File([value.bytes], value.name, {type: value.type, lastModified: value.lastModified}) : value));
  const catalog = catalogOf(custom);
  const steps = rec.steps.map(item => ({
    ...item, file: typeof item.file === 'number' ? files[item.file] : catalog.get(item.file)
  }));
  if (steps.some(item => !item.file) || !orders[rec.mode] || (steps.length && !prepare(steps, rec.mode)))
    throw Error('session');
  persisted = catalog;
  files.push(...custom);
  state.steps = steps;
  state.mode = rec.mode;
  state.gain = Math.min(100, Math.max(0, Number(rec.gain) || 0));
  state.index = Math.min(steps.length - 1, Math.max(0, Number(rec.index) || 0));
  state.theme = ['light','dark'].includes(rec.theme) ? rec.theme : 'auto';
  state.saving = true;
  byId('saveLocal').checked = true;
  byId('saved').textContent = 'Сохранённая копия загружена.';
}
async function writeSession() {
  const saving = state.saving;
  const next = saving ? catalogOf(customFiles()) : new Map();
  const updates = [...next].filter(([key, file]) => persisted.get(key) !== file);
  const steps = state.steps.map(s => ({...s, file: s.file.builtin ?? s.file.name}));
  const settings = {steps, mode: state.mode, gain: state.gain, theme: state.theme, index: state.index};

  async function commit() {
    // A few private WebKit profiles allow typed arrays but reject File in
    // IndexedDB. Only use this bounded copy if native blob storage failed.
    const values = new Map();
    if (storeBytes && updates.reduce((n, [, f]) => n + f.blob.size, 0) > 64 * 1024 * 1024)
      throw Error('Large byte copy');
    for (const [name, file] of updates) {
      const blob = file.blob;
      values.set(name, storeBytes ? {name, bytes: await blob.arrayBuffer(), type: blob.type,
                                      lastModified: blob.lastModified} : blob);
    }
    const tx = storage.transaction(['session', 'media'], 'readwrite');
    const info = tx.objectStore('session');
    const media = tx.objectStore('media');
    const done = transactionDone(tx);
    try {
      if (!saving) {
        info.clear();
        media.clear();
      } else {
        for (const [name, value] of values) media.put(value, name);
        for (const name of persisted.keys()) if (!next.has(name)) media.delete(name);
        info.put(settings, 'current');
      }
    } catch (e) {
      tx.abort();
      await done.catch(() => {});
      throw e;
    }
    await done;
  }

  try {
    try { await commit(); }
    catch (e) {
      if (storeBytes || !updates.length || e?.name === 'QuotaExceededError') throw e;
      storeBytes = true;
      await commit();
    }
    persisted = next;
    byId('saved').textContent = saving ? 'Сохранено в этом браузере.' : 'Локальная копия удалена.';
  } catch {
    byId('saved').textContent = saving ?
      'Не удалось сохранить. Проверьте свободное место и доступ к хранилищу.' :
      'Не удалось очистить данные. Повторите попытку.';
    notify(byId('saved').textContent);
  }
}
function persist() {
  clearTimeout(saveTimer);
  saveTimer = 0;
  if (storage) writes = writes.then(writeSession, writeSession);
}
function changed() {
  if (!state.saving) return;
  clearTimeout(saveTimer);
  saveTimer = setTimeout(persist, 220);
}
byId('saveLocal').onchange = e => { state.saving = e.target.checked; persist(); };
byId('theme').onchange = e => { state.theme = e.target.value; setTheme(); changed(); };
addEventListener('pagehide', () => { if (saveTimer) persist(); });

let importing = false;
async function addFiles(input, libraryOnly = false, expectPlan = false) {
  if (importing || !input.length || !engine) return;
  importing = true;
  try {
    const plans = input.filter(f => /\.wdlist$/i.test(f.name));
    if (plans.length > 1 || (expectPlan && !plans.length)) throw Error('Выберите один файл .wdlist и нужные материалы.');
    const media = input.filter(file => !plans.includes(file));
    if (media.length > 512 || (!plans.length && !libraryOnly && state.steps.length + media.length > 512))
      throw Error('В плейлисте может быть до 512 шагов.');
    const existing = catalogOf(customFiles());
    const additions = [];
    const appended = [];
    for (const file of media) {
      const name = normalize(file.name);
      if (!file.size || !isMedia(file) || !validName(name)) throw Error('Не удалось добавить «' + name + '».');
      let asset = existing.get(name);
      if (asset && (asset.blob.lastModified !== file.lastModified || asset.blob.size !== file.size))
        throw Error('Имя «' + name + '» уже занято. Переименуйте файл или уберите старую копию из библиотеки.');
      if (!asset) {
        asset = newAsset(file);
        additions.push(asset);
        existing.set(name, asset);
      }
      appended.push(asset);
    }
    const plan = plans.length ? await parsePlan(plans[0], catalogOf([...files, ...additions])) : null;
    files.push(...additions);
    if (plan) {
      state.steps = plan.steps;
      state.mode = plan.mode;
      state.manual = true;
      panel('player');
      rebuild(-1);
      notify('Открыт плейлист из ' + state.steps.length + ' шагов.');
    } else if (libraryOnly) {
      state.filter = 'all';
      byId('search').value = '';
      renderLibrary();
      notify('Файлов добавлено в библиотеку — ' + additions.length + '.');
    } else addSteps(appended);
    changed();
  } catch (e) {
    notify(e.message || 'Ошибка при чтении файлов.');
  } finally { importing = false; }
}

let toLibrary = false;
function picker(library) {
  toLibrary = library;
  byId('mediaInput').click();
}
byId('open').onclick = () => byId('planInput').click();
byId('export').onclick = savePlan;
byId('add').onclick = () => picker(false);
byId('import').onclick = () => picker(true);
for (const id of ['mediaInput','planInput']) byId(id).onchange = e => {
  const input = e.target;
  const list = [...input.files];
  input.value = '';
  addFiles(list, id === 'mediaInput' && toLibrary, id === 'planInput');
};
addEventListener('dragover', e => {
  if (!e.dataTransfer.types.includes('Files')) return;
  e.preventDefault();
  byId('drop').hidden = false;
});
addEventListener('dragleave', e => { if (!e.relatedTarget) byId('drop').hidden = true; });
addEventListener('drop', e => {
  e.preventDefault();
  byId('drop').hidden = true;
  addFiles([...e.dataTransfer.files], state.panel === 'library');
});

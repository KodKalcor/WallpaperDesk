'use strict';
let media = null, mediaUrl = '', ready = false, wakeTimer, openTimer, releaseTimer;
let suspended = false, position = 0, attempt = 0, canCapture = true;
const display = byId('display');
const screenBox = byId('canvas');
const wallpaper = globalThis.browser?.wallpaper ?? globalThis.chrome?.wallpaper;

function stopMedia() {
  clearTimeout(wakeTimer);
  clearTimeout(openTimer);
  clearTimeout(releaseTimer);
  attempt++;
  if (media) {
    media.onloadeddata = media.onload = media.onerror = null;
    if (media.localName === 'video') {
      media.pause();
      media.removeAttribute('src');
      media.load();
    }
    media.remove();
    media = null;
  }
  if (mediaUrl) URL.revokeObjectURL(mediaUrl);
  mediaUrl = '';
  ready = false;
}

function placeholder(text) {
  byId('placeholder').hidden = !text;
  if (text) byId('placeholder').lastElementChild.textContent = text;
}

function fail() {
  stopMedia();
  const next = engine.skip();
  if (next >= 0) { show(next); return; }
  state.stopped = state.manual = true;
  placeholder('Нет доступных кадров. Проверьте формат файлов.');
  playbackControls();
}

function dimensions() {
  if (!media) return [0, 0];
  return media.localName === 'video' ? [media.videoWidth, media.videoHeight] :
    [media.naturalWidth, media.naturalHeight];
}
function details() {
  const step = selected();
  const file = step?.file;
  const [w, h] = dimensions();
  byId('current').textContent = file ? titleOf(file) : 'Выберите обои';
  const lines = [];
  if (file) {
    lines.push(file.video ? 'Видео' : 'Фото');
    if (w && h) lines.push(w + ' × ' + h);
    if (file.video && media && Number.isFinite(media.duration)) lines.push(Math.ceil(media.duration) + ' с');
  }
  byId('details').textContent = lines.join('  ·  ');
}
function playbackControls() {
  const step = selected(), n = state.steps.length;
  const run = !!step && !state.manual && !state.stopped;
  const label = run ? 'Пауза' : 'Пуск';
  for (const id of ['play','fullPlay']) {
    tool(id, run ? 'pause' : 'play', label + ' (пробел)');
    byId(id).disabled = !step;
  }
  byId('prev').disabled = n < 2 || (state.mode === 2 && state.index <= 0);
  byId('next').disabled = n < 2 || (state.mode === 2 && state.index === n - 1);
  byId('frame').disabled = byId('desktop').disabled = !ready || !canCapture;
  byId('frame').title = canCapture ? 'Сохранить кадр' : 'Браузер ограничил доступ к кадру внешнего видео.';
  byId('counter').hidden = !step;
  byId('counter').textContent = (state.index + 1) + ' / ' + n;
  byId('full').disabled = !step;
}

function tick() {
  clearTimeout(wakeTimer);
  if (!ready || !active()) return;
  const now = performance.now();
  const next = engine.tick(now, local(), 1);
  if (next >= 0) { show(next); return; }
  let wait = engine.wait(now);
  if (wait < 0) return;
  // Only a wall-clock list needs to notice clock adjustments while visible.
  if (state.mode === 3) wait = Math.min(wait, 60000);
  wakeTimer = setTimeout(tick, Math.max(1, wait));
}

function sound() {
  const gain = state.gain;
  byId('volume').value = gain;
  byId('level').value = gain + '%';
  tool('mute', gain ? 'sound' : 'mute', gain ? 'Выключить звук' : 'Включить звук');
  if (gain) state.lastGain = gain;
  if (media?.localName === 'video') {
    media.muted = !active() || gain === 0;
    media.volume = gain / 100;
  }
}

function activity() {
  clearTimeout(wakeTimer);
  clearTimeout(releaseTimer);
  if (suspended && active()) { show(state.index, true); return; }
  playbackControls();
  if (!ready) return;
  const video = media.localName === 'video';
  if (!active()) {
    engine.tick(performance.now(), local(), 0);
    if (video) {
      media.pause();
      sound();
      releaseTimer = setTimeout(() => {
        if (active() || !ready || !media) return;
        try {
          const image = snapshot(1280);
          stopMedia();
          display.replaceChildren(image);
          suspended = true;
          playbackControls();
        } catch { /* An unsupported frame must not interrupt pause. */ }
      }, 30000);
      position = media.currentTime;
    }
    return;
  }
  if (video) {
    const current = media;
    sound();
    if (current.paused) current.play().catch(error => {
      if (current !== media || error.name === 'AbortError' || !active()) return;
      if (error.name === 'NotAllowedError') {
        state.manual = true;
        activity();
        notify('Браузер ждёт нажатия «Пуск».');
      } else fail();
    });
  }
  tick();
}

function show(index, resume = false) {
  stopMedia();
  suspended = false;
  canCapture = true;
  state.index = index;
  state.stopped = false;
  const step = selected();
  display.replaceChildren();
  if (!step) {
    engine.stop();
    state.manual = true;
    placeholder('Добавьте файлы или выберите обои в библиотеке.');
    details(); controls(); playbackControls();
    return;
  }
  const {file} = step;
  const el = document.createElement(file.video ? 'video' : 'img');
  const current = attempt;
  media = el;
  display.className = scales[step.fit];
  placeholder('Подготовка…');
  if (file.video) {
    el.playsInline = true;
    el.muted = true;
    el.loop = true;
    el.preload = 'auto';
  } else {
    el.alt = titleOf(file);
    el.decoding = 'async';
  }
  let localClip = false;
  el.onerror = () => {
    if (current !== attempt) return;
    const fallback = WD.examples[file.builtin]?.local;
    if (!localClip && !ready && file.video && fallback && location.protocol === 'file:') {
      localClip = true;
      el.src = fallback;
      return;
    }
    if (file.blob) notify('Не удалось показать «' + file.name + '». Проверьте поддержку формата.');
    fail();
  };
  const loaded = () => {
    if (current !== attempt || ready) return;
    if (dimensions().some(d => !d)) { fail(); return; }
    clearTimeout(openTimer);
    placeholder('');
    ready = true;
    if (localClip) {
      try { snapshot(2).toDataURL(); }
      catch { canCapture = false; }
    }
    if (file.video && resume && position > 0) {
      try { el.currentTime = position; } catch { /* unseekable local format */ }
    }
    if (!resume) {
      const ms = file.video && Number.isFinite(el.duration) && el.duration <= 86400 ?
        Math.max(1, Math.round(el.duration * 1000)) : 0;
      engine.ready(file.video ? 1 : 0, ms, performance.now(), local());
    }
    if (!file.thumbnail) {
      try { file.thumbnail = snapshot(208).toDataURL('image/jpeg', 0.83); updateThumbs(file); }
      catch { /* keep a generic file-type icon */ }
    }
    details();
    activity();
  };
  if (file.video) el.onloadeddata = loaded;
  else el.onload = loaded;
  display.replaceChildren(el);
  details(); controls(); playbackControls();
  openTimer = setTimeout(() => { if (current === attempt && !ready) fail(); }, 18000);
  mediaUrl = URL.createObjectURL(blobOf(file));
  el.src = mediaUrl;
}

function start(index) {
  if (!state.steps.length) { show(-1); return; }
  if (!prepare(state.steps, state.mode)) { notify('Укажите для каждого шага своё время.'); return; }
  const seed = Math.floor(Math.random() * 4294967296);
  let first = engine.start(state.mode, seed, index, local(), deviceTheme.matches);
  // A manual selection in a daily list lasts until the next clock boundary.
  if (state.mode === 3 && index >= 0) {
    for (let n = 0; first >= 0 && first !== index && n < state.steps.length; n++) first = engine.move(1);
  }
  if (first < 0) { notify('Не удалось начать показ.'); return; }
  show(first);
}
function move(direction) {
  if (!state.steps.length) return;
  const next = engine.move(direction);
  if (next >= 0) show(next);
}
function toggle() {
  if (!state.steps.length) return;
  state.manual = !state.manual;
  if (state.stopped) start(-1);
  else activity();
  changed();
}

function snapshot(max) {
  const [w,h] = dimensions();
  if (!ready || !w || !h) throw Error('Нет кадра');
  const target = document.createElement('canvas');
  const ratio = Math.min(1, max / Math.max(w, h));
  target.width = Math.max(1, Math.round(w * ratio));
  target.height = Math.max(1, Math.round(h * ratio));
  const ctx = target.getContext('2d', {alpha: false});
  ctx.drawImage(media, 0, 0, target.width, target.height);
  return target;
}
async function capture(desktop) {
  if (!ready) return;
  const step = selected();
  try {
    let image = snapshot(4096);
    if (desktop && step.fit === 1) {
      // ChromeOS has no contain layout. Render the letterbox bars once.
      const sheet = document.createElement('canvas');
      const scale = Math.min(devicePixelRatio || 1, 4096 / Math.max(1, screen.width, screen.height));
      sheet.width = Math.max(1, Math.round(screen.width * scale));
      sheet.height = Math.max(1, Math.round(screen.height * scale));
      const ctx = sheet.getContext('2d', {alpha: false});
      const factor = Math.min(sheet.width / image.width, sheet.height / image.height);
      const w = Math.round(image.width * factor), h = Math.round(image.height * factor);
      ctx.drawImage(image, (sheet.width - w) / 2, (sheet.height - h) / 2, w, h);
      image = sheet;
    }
    const blob = await new Promise(resolve => image.toBlob(resolve, 'image/png'));
    if (!blob) throw Error('PNG');
    if (desktop) {
      const data = await blob.arrayBuffer();
      const layout = ['CENTER_CROPPED','STRETCH','STRETCH','CENTER'][step.fit];
      await wallpaper.setWallpaper({data, layout, filename: 'WallpaperDesk.png'});
      notify('Фон ChromeOS обновлён.');
    } else download(blob, titleOf(step.file) + ' — WallpaperDesk.png');
  } catch { notify(desktop ? 'ChromeOS не смогла применить обои.' : 'Не удалось сохранить кадр.'); }
}

let quietTimer;
function reveal() {
  clearTimeout(quietTimer);
  screenBox.classList.remove('quiet');
  if (state.large) quietTimer = setTimeout(() => screenBox.classList.add('quiet'), 2600);
}
function large(value) {
  state.large = value;
  screenBox.classList.toggle('large', value);
  tool('full', value ? 'shrink' : 'expand', value ? 'Свернуть (F)' : 'На весь экран (F)');
  reveal();
}
async function expand() {
  if (!selected()) return;
  if (state.large) {
    large(false);
    if (document.fullscreenElement) await document.exitFullscreen().catch(() => {});
  } else {
    large(true);
    byId('full').blur();
    try { await screenBox.requestFullscreen(); } catch { /* use the entire viewport */ }
  }
}

screenBox.addEventListener('pointermove', reveal);
screenBox.addEventListener('pointerdown', reveal);
screenBox.addEventListener('focusin', reveal);
display.ondblclick = expand;
document.addEventListener('fullscreenchange', () => large(document.fullscreenElement === screenBox));
byId('full').onclick = expand;
byId('frame').onclick = () => capture(false);
if (wallpaper?.setWallpaper) {
  byId('desktop').hidden = false;
  byId('desktop').onclick = () => capture(true);
  document.querySelector('.platform').textContent = 'Кнопка «На рабочий стол» устанавливает текущий кадр как фон ChromeOS.';
}
byId('play').onclick = byId('fullPlay').onclick = toggle;
byId('prev').onclick = () => move(-1);
byId('next').onclick = () => move(1);
byId('volume').oninput = e => { state.gain = Number(e.target.value); sound(); changed(); };
byId('mute').onclick = () => { state.gain = state.gain ? 0 : state.lastGain; sound(); changed(); };
document.addEventListener('visibilitychange', activity);
addEventListener('focus', tick);
addEventListener('pageshow', activity);
addEventListener('keydown', e => {
  if (!engine || byId('prefs').open || state.panel !== 'player' || e.ctrlKey || e.metaKey || e.altKey ||
      e.target.matches('input, select, textarea')) return;
  if (e.key === 'Escape' && state.large) large(false);
  else if (e.code === 'KeyF') expand();
  else if (e.key === 'ArrowLeft') move(-1);
  else if (e.key === 'ArrowRight') move(1);
  else if (e.code === 'Space' && !e.target.matches('button')) toggle();
  else return;
  e.preventDefault();
});

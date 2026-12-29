// Load the actual unpacked extension in a new Chrome for Testing profile.
// The adapter test uses a memory-only API double and never changes the device.
const {chromium} = require('playwright-core');
const path = require('node:path');
const assert = require('node:assert/strict');

(async () => {
  const dir = path.resolve(process.argv[2] || 'out/web/chromeos');
  const context = await chromium.launchPersistentContext('', {
    headless: true, executablePath: chromium.executablePath(),
    args: ['--mute-audio', '--disable-extensions-except=' + dir, '--load-extension=' + dir]
  });
  try {
    const worker = context.serviceWorkers()[0] || await context.waitForEvent('serviceworker', {timeout: 14000});
    const base = worker.url().split('/').slice(0, 3).join('/');
    const manifest = await worker.evaluate(() => chrome.runtime.getManifest());
    assert.deepEqual(manifest.permissions, ['wallpaper']);
    assert.equal(manifest.manifest_version, 3);
    const app = await context.newPage();
    const errors = [];
    app.on('pageerror', err => errors.push(err.message));
    app.on('console', m => { if (m.type() === 'error') errors.push(m.text().slice(0, 180)); });
    await app.goto(base + '/WallpaperDesk.html');
    await app.waitForFunction(() => !document.getElementById('frame').disabled);
    assert.equal(await app.locator('.row').count(), 6);
    await app.addInitScript(() => {
      Object.defineProperty(globalThis, 'browser', {value: {wallpaper: {
        async setWallpaper({data, layout, filename}) {
          const info = new DataView(data);
          window.records.push({layout, filename, magic: info.getUint32(0), width: info.getUint32(16)});
        }
      }}});
      window.records = [];
    });
    await app.reload();
    await app.waitForFunction(() => !document.getElementById('frame').disabled);
    assert.equal(await app.evaluate(() => window.records.length), 0);
    for (let i = 0; i < 4; i++) {
      await app.locator('#fit').selectOption(String(i));
      await app.locator('#desktop').click();
      await app.waitForFunction(n => window.records.length === n, i + 1);
    }
    const records = await app.evaluate(() => window.records);
    assert.deepEqual(records.map(x => x.layout), ['CENTER_CROPPED', 'STRETCH', 'STRETCH', 'CENTER']);
    assert.ok(records.every(x => x.magic === 0x89504e47 && x.width > 0 && x.filename === 'WallpaperDesk.png'));
    assert.deepEqual(errors, []);
    console.log('ChromeOS: MV3 service worker, permissions, CSP, explicit PNG action and 4 layouts (test double) OK');
  } finally { await context.close(); }
})().catch(err => { console.error(err); process.exitCode = 1; });

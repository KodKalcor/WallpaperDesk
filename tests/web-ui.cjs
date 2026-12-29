// Optional browser integration test. Use isolated temporary headless profiles.
// Usage: node tests/web-ui.cjs out/web/WallpaperDesk.html chromium firefox webkit
const { strict: check } = require('node:assert');
const fs = require('node:fs/promises');
const { pathToFileURL } = require('node:url');
const path = require('node:path');
const playwright = require('playwright-core');
const app = pathToFileURL(path.resolve(process.argv[2] || 'out/web/WallpaperDesk.html')).href;
const browsers = process.argv.length > 3 ? process.argv.slice(3) : ['chromium'];
const bytes = (name, data, mimeType = 'text/plain') => ({name, mimeType, buffer: Buffer.from(data)});
const plan = [
  'WallpaperDesk/1\tloop', '1\t07:00\tcontain\tГорное озеро.png',
  '2\t08:00\tcover\tЗакат в пустыне.mp4', '10\t09:00\tcenter\tКлёны под дождём.png', ''
].join('\n');

async function run(brand) {
  const agent = playwright[brand];
  const options = brand === 'chromium' ? {executablePath: agent.executablePath(), args: ['--mute-audio']} : {};
  const browser = await agent.launch({headless: true, ...options});
  const errors = [];
  try {
    console.log(brand, browser.version());
    const page = await browser.newPage({viewport: {width: 1280, height: 900}, locale: 'ru-RU', colorScheme: 'light'});
    page.setDefaultTimeout(7500);
    page.on('pageerror', err => { errors.push(err); console.error(err.message.slice(0, 180)); });
    page.on('request', req => { if (/^https?:/.test(req.url())) errors.push('Unexpected request'); });
    page.on('dialog', dialog => dialog.accept());
    const click = id => page.locator('#' + id).click();
    const text = id => page.locator('#' + id).textContent();
    const media = type => page.waitForFunction(t => !!document.querySelector('#display ' + t) &&
      document.querySelector('#placeholder').hidden, type);
    const choose = (id, value) => page.locator('#' + id).setInputFiles(value);
    const waitFor = (id, value) => page.waitForFunction(([key, val]) =>
      document.getElementById(key).textContent === val, [id, value]);
    async function download(id) {
      const [file] = await Promise.all([page.waitForEvent('download'), click(id)]);
      return fs.readFile(await file.path());
    }

    await page.goto(app, {waitUntil: 'load', timeout: 35000});
    await media('img');
    check.equal(await text('count'), '6');
    check.equal(await text('current'), 'Горное озеро');
    check.equal(await text('level'), '0%');
    const startup = await page.evaluate(() => performance.now());
    console.log('Initial image visible after', startup.toFixed(0), 'ms in automation');
    for (const [width, height] of [[320, 620], [390, 844], [768, 1024], [811, 720], [1280, 900]]) {
      await page.setViewportSize({width,height});
      check.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth),
               'No horizontal scrolling at width ' + width);
    }
    await click('repeat');
    await waitFor('count', '7');
    await click('up');
    check.equal(await text('counter'), '1 / 7');
    await click('down');
    await click('remove');
    check.equal(await text('count'), '6');
    await page.locator('[data-order="3"]').click();
    check.ok(await page.locator('#clock').isVisible());
    await page.locator('#rows .row').first().click();
    await page.locator('#clock').fill('09:00');
    await page.locator('#clock').blur();
    check.equal(await page.locator('#clock').inputValue(), '06:00');
    await page.locator('[data-order="2"]').click();
    check.ok(await page.locator('#prev').isDisabled());

    await click('libraryTab');
    await page.locator('#search').fill('ветер');
    check.equal(await page.locator('.tile').count(), 1);
    await page.locator('.tile').click();
    await click('playerTab');
    check.equal(await text('count'), '7');
    check.equal(await text('current'), 'Морской ветер');
    const themed = plan.replace('loop\n', 'loop\n# WallpaperDesk:theme\n');
    await choose('planInput', bytes('Система.wdlist', themed));
    await waitFor('count', '3');
    await media('img');
    check.equal(await page.locator('[data-order="4"]').getAttribute('aria-pressed'), 'true');
    check.equal((await download('export')).toString('utf8'), themed);
    await click('play');
    await page.waitForTimeout(1250);
    check.equal(await text('counter'), '1 / 3');
    await page.emulateMedia({colorScheme:'dark'});
    await waitFor('counter', '2 / 3');
    await media('video');
    await click('play');
    await page.emulateMedia({colorScheme:'light'});
    await page.waitForTimeout(180);
    check.equal(await text('counter'), '2 / 3');
    await click('play');
    await waitFor('counter', '1 / 3');
    await media('img');
    const session = themed.replace(':theme', ':signin');
    await choose('planInput', bytes('Вход.wdlist', session));
    await page.waitForFunction(() => document.getElementById('durationHint').textContent.includes('Windows'));
    check.equal((await download('export')).toString('utf8'), session);
    await choose('planInput', bytes('Тест.wdlist', plan));
    await page.waitForFunction(() => !document.getElementById('durationHint').textContent.includes('Windows'));
    await waitFor('count', '3');
    await media('img');
    check.equal(await page.locator('#fit').inputValue(), '1');
    check.equal((await download('export')).toString('utf8'), plan);
    const image = await download('frame');
    check.equal(image.toString('hex', 0, 8), '89504e470d0a1a0a');
    check.equal(image.readUInt32BE(16), 1280);
    await choose('planInput', bytes('bad.wdlist', plan.replace('Горное озеро', 'missing')));
    await page.waitForFunction(() => document.querySelector('#toast').textContent.includes('missing'));
    check.equal(await text('count'), '3');

    await click('play');
    await page.waitForFunction(() => document.getElementById('counter').textContent !== '1 / 3');
    await media('video');
    await page.waitForFunction(() => document.querySelector('video')?.currentTime > 0.05);
    await page.locator('#volume').fill('27');
    check.equal(await text('level'), '27%');
    await click('play');
    check.ok(await page.evaluate(() => document.querySelector('video').paused && document.querySelector('video').muted));
    await page.waitForTimeout(2110);
    check.equal(await text('counter'), '2 / 3');
    if (await page.locator('#frame').isEnabled()) {
      const frame = await download('frame');
      check.equal(frame.readUInt32BE(16), 960);
      console.log('Captured a 960px frame from video');
    } else {
      check.ok(await page.evaluate(() => document.querySelector('video').currentSrc.endsWith('/examples/clip3.mp4')));
      console.log('Local MP4 fallback, browser prevents video frame capture');
    }
    await click('play');
    await waitFor('counter', '3 / 3');
    await click('play');
    await media('img');
    await click('full');
    check.ok(await page.locator('#canvas.large').isVisible());
    await click('full');
    check.ok(await page.locator('#canvas.large').count() === 0);
    console.log('Playlists, sound controls, pause/resume and fullscreen OK');

    const custom = bytes('Снимок.png', image, 'image/png');
    await choose('planInput', [bytes('single.wdlist', 'WallpaperDesk/1\tloop\n9\t11:00\tcenter\tСнимок.png\n'), custom]);
    await waitFor('current', 'Снимок');
    await media('img');
    await click('preferences');
    await page.locator('#theme').selectOption('dark');
    check.equal(await page.locator('html').getAttribute('data-theme'), 'dark');
    if (await page.locator('#saveLocal').isEnabled()) {
      await click('saveLocal');
      await waitFor('saved', 'Сохранено в этом браузере.');
      await page.reload({timeout: 30000});
      await media('img');
      await waitFor('current', 'Снимок');
      check.equal(await text('level'), '27%');
      check.equal(await page.locator('html').getAttribute('data-theme'), 'dark');
      await click('preferences');
      await click('saveLocal');
      await waitFor('saved', 'Локальная копия удалена.');
      console.log('IndexedDB round trip and removal OK');
    } else console.log('No file-origin IndexedDB on this browser');
    await click('close');
    await choose('planInput', [bytes('skip.wdlist',
      'WallpaperDesk/1\tloop\n1\t00:00\tcenter\tbroken.png\n1\t00:00\tcover\tМорской ветер.png\n'),
      bytes('broken.png','no pixels','image/png')]);
    await waitFor('current', 'Морской ветер');
    await media('img');
    check.deepEqual(errors, []);
    console.log(brand + ' OK');
  } finally { await browser.close(); }
}

(async () => {
  for (const brand of browsers) try { await run(brand); }
  catch (error) { console.error(brand, error.stack.substring(0, 900)); process.exitCode = 1; }
})();

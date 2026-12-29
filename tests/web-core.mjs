// Run against the packaged C23 payload, without browser libraries or a server.
import fs from 'node:fs';
import assert from 'node:assert/strict';

const wasm = new WebAssembly.Module(fs.readFileSync(process.argv[2] || 'out/web/engine.wasm'));
assert.deepEqual(WebAssembly.Module.imports(wasm), []);
const w = new WebAssembly.Instance(wasm).exports;
w._initialize();
const read = input => {
  const bytes = typeof input === 'string' ? Buffer.from(input) : input;
  const addr = w.buffer(bytes.length);
  assert.ok(addr);
  new Uint8Array(w.memory.buffer, addr, bytes.length).set(bytes);
  return w.parse();
};
const nameAt = i => {
  const mem = new Uint8Array(w.memory.buffer);
  const p = w.path(i);
  return new TextDecoder().decode(mem.subarray(p, mem.indexOf(0, p)));
};
for (const name of ['Day', 'Tour']) {
  const daily = name === 'Day';
  const src = fs.readFileSync(new URL('../examples/' + name + '.wdlist', import.meta.url));
  assert.equal(read(src), 6);
  assert.equal(nameAt(0), 'Горное озеро.png');
  assert.equal(w.field(0, 0), daily ? 0 : 10);
  assert.equal(w.field(0, 1), daily ? 360 : 0);
  assert.equal(w.field(0, 2), 0);
  assert.equal(w.path(6), 0);
  assert.equal(w.mode(), daily ? 3 : 0);
  w.reset();
  for (let i = 0; i < 6; i++)
    assert.equal(w.add(w.field(i, 0), w.field(i, 1), w.field(i, 2)), 1);
  assert.equal(w.valid(3), daily ? 1 : 0);
  assert.equal(w.start(w.mode(), 12, -1, 35999999), daily ? 1 : 0);
  w.release();
  w.ready(0, 0, 500.4, 35999999);
  assert.equal(w.wait(500.4), daily ? 14400001 : 10000);
  if (daily) {
    assert.equal(w.tick(600, 36000000, 0), -1);
    assert.equal(w.wait(605), -1);
    assert.equal(w.tick(660, 66600000, 1), 3);
    w.ready(1, 2300, 670, 66600000);
    assert.equal(w.wait(670), 5400000);
    assert.equal(w.move(-1), 2);
    assert.equal(w.skip(), 1);
  } else {
    assert.equal(w.tick(1000, 0, 0), -1);
    assert.equal(w.wait(2000), -1);
    assert.equal(w.tick(40000, 0, 1), -1);
    assert.equal(w.wait(40000), 9500);
    assert.equal(w.tick(49500, 0, 1), 1);
    w.ready(1, 7250, 50000, 0);
    assert.equal(w.wait(50000), 7250);
  }
  w.stop();
  assert.equal(w.wait(0), -1);
}
const themed = 'WallpaperDesk/1\tloop\n# WallpaperDesk:theme\n1\t00:00\tcover\ta\n1\t00:00\tcover\tb';
assert.equal(read(themed), 2);
assert.equal(w.mode(), 4);
w.reset();
w.add(1, 0, 0);
w.add(1, 0, 0);
assert.equal(w.valid(4), 1);
assert.equal(w.valid(6), 0);
assert.equal(w.start(4, 17, -1, 0, 1), 1);
w.ready(0, 0, 1, 0);
assert.equal(w.wait(1), -1);
assert.equal(w.tick(10000000, 0, 1), -1);
w.appearance(0);
assert.equal(w.tick(10000001, 0, 0), -1);
assert.equal(w.tick(10000002, 0, 1), 0);
assert.equal(read(themed.replace(':theme', ':signin')), 2);
assert.equal(w.mode(), 5);
w.stop();
assert.equal(w.buffer(4194305), 0);
for (const suffix of ['a\0.png', '', 'https://test.invalid/x.jpg', 'x\ty', '\u0001.mp4'])
  assert.equal(read('WallpaperDesk/1\tloop\n4\t07:33\tcontain\t' + suffix), 0);
const prefix = 'WallpaperDesk/1\tdaily\n3\t07:44\tcover\tx.png\n';
assert.equal(read(prefix + '0\t07:44\tcover\ty.png'), 0);
assert.equal(read(prefix + '0\t07:45\tcenter\t猫.mp4'), 2);
assert.equal(nameAt(1), '猫.mp4');
assert.equal(w.field(1, 2), 3);
w.release();
w.reset();
assert.equal(w.add(-1, 0, 0), 0);
assert.equal(w.add(0, 1440, 0), 0);
assert.equal(w.add(0, 0, 4), 0);
for (let i = 0; i < 512; i++) assert.equal(w.add(i, i, 0), 1);
assert.equal(w.add(0, 0, 0), 0);
assert.equal(w.start(1, 7, -1, 0), 7);
const order = new Set([7]);
for (let i = 1; i < 512; i++) order.add(w.move(1));
assert.equal(order.size, 512);
assert.equal(w.start(2, 0, 511, 0), 511);
assert.equal(w.move(1), -1);
assert.equal(w.skip(), -2);
w.stop();
const big = 'WallpaperDesk/1\tloop\n' + '1\t00:00\tcover\tx.png\n'.repeat(512);
for (let i = 0; i < 4; i++) assert.equal(read(big), 512);
const used = w.memory.buffer.byteLength;
for (let i = 0; i < 200; i++) assert.equal(read(big), 512);
assert.equal(w.memory.buffer.byteLength, used);
w.release();
console.log('WebAssembly: timing, theme changes, session metadata, 4 orders, UTF-8, rollback, 512 steps, memory reuse OK');

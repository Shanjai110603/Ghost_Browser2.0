// Runs the fingerprint script in real Chromium: different per site, stable
// within a site, harmless to pages, and hard to notice.
// Run: node tests/ui/fingerprint.test.js
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { chromium } = require('playwright');

const source = fs.readFileSync(path.resolve(__dirname, '../../ui/inject/fingerprint.js'), 'utf8');
const inject = (key, off = []) => `${source.trim()}(${JSON.stringify(key)}, ${JSON.stringify(off)});`;

// Runs inside the page.
const collect = async () => {
  const hash = s => { let h = 0; for (const c of s) h = Math.imul(h ^ c.charCodeAt(0), 16777619) >>> 0; return h; };
  const c = document.createElement('canvas');
  c.width = 200; c.height = 60;
  const x = c.getContext('2d');
  const g = x.createLinearGradient(0, 0, 200, 0);
  g.addColorStop(0, '#f60'); g.addColorStop(1, '#069');
  x.fillStyle = g; x.fillRect(0, 0, 200, 60);
  x.fillStyle = '#123'; x.font = '18px serif'; x.fillText('Fingerprint \u{1F47B}', 4, 30);
  const url = c.toDataURL();
  const audio = new OfflineAudioContext(1, 5000, 44100);
  const o = audio.createOscillator(); o.type = 'triangle'; o.frequency.value = 10000;
  const k = audio.createDynamicsCompressor(); o.connect(k); k.connect(audio.destination); o.start();
  const rendered = await audio.startRendering();
  const data = rendered.getChannelData(0);
  const again = rendered.getChannelData(0);
  return { url: hash(url), same: c.toDataURL() === url, pixels: hash(String(x.getImageData(0, 0, 200, 60).data)), audio: data.reduce((s, v) => s + Math.abs(v), 0), audioSame: data === again || data[4500] === again[4500] };
};

(async () => {
  const server = http.createServer((q, r) => {
    r.setHeader('content-type', 'text/html');
    if (q.url === '/strict') { r.setHeader('content-security-policy', "default-src 'none'"); return r.end('<div class=ad style="display:block">x</div><div class=ad2>y</div><div class=fine>z</div>'); }
    r.end(q.url === '/frame' ? '<p>frame</p>' : `<!DOCTYPE html><title>t</title><body><iframe src="http://frame.test:${server.address().port}/frame"></iframe><iframe id="blank"></iframe></body>`);
  });
  await new Promise(r => server.listen(0, '127.0.0.1', r));
  const at = host => `http://${host}:${server.address().port}/`;
  const browser = await chromium.launch({ args: ['--host-resolver-rules=MAP *.test 127.0.0.1', '--enable-unsafe-swiftshader'] });
  const open = async (host, script) => {
    const context = await browser.newContext();
    if (script) await context.addInitScript(script);
    const page = await context.newPage();
    page.on('pageerror', e => { throw e; });
    await page.goto(at(host));
    return page;
  };
  const [plain, a1, a2, b, otherKey, off] = await Promise.all([
    open('a.test'), open('a.test', inject('k1')), open('a.test', inject('k1')), open('b.test', inject('k1')), open('a.test', inject('k2')), open('www.a.test', inject('k1', ['a.test']))]);
  const [rPlain, rA1, rA2, rB, rKey, rOff] = await Promise.all([plain, a1, a2, b, otherKey, off].map(p => p.evaluate(collect)));

  assert.deepEqual(rA1, rA2, 'the same site gets the same answers');
  for (const field of ['url', 'pixels', 'audio']) {
    assert.equal(new Set([rPlain, rA1, rB, rKey].map(r => r[field])).size, 4, `${field} differs per site and per run`);
    assert.equal(rOff[field], rPlain[field], `${field} is real where protection is off`);
  }
  assert.ok(rA1.same && rA1.audioSame);
  assert.ok(Math.abs(rA1.audio / rPlain.audio - 1) < 1e-3, 'the change in sound is tiny');

  // A frame from another site reports for the site in the address bar.
  const frame = page => page.frames().find(f => f.url().endsWith('/frame'));
  const [inA, inB] = await Promise.all([frame(a1).evaluate(collect), frame(b).evaluate(collect)]);
  assert.equal(inA.url, rA1.url);
  assert.equal(inB.url, rB.url);
  // The classic bypass: a blank frame with untouched functions.
  const blank = await a1.evaluate(() => {
    const w = document.getElementById('blank').contentWindow;
    const fresh = document.body.appendChild(document.createElement('iframe')).contentWindow;
    return [w, fresh].map(f => f.navigator.getBattery === undefined && !String(f.HTMLCanvasElement.prototype.toDataURL).includes('=>'));
  });
  assert.deepEqual(blank, [true, true]);

  const safe = await a1.evaluate(async () => {
    const c = document.createElement('canvas');
    c.width = c.height = 8;
    const x = c.getContext('2d');
    const read = () => [...x.getImageData(0, 0, 8, 8).data];
    const flat = {};
    for (const [colour, rgb] of [['#ff0000', [255, 0, 0]], ['#ffffff', [255, 255, 255]], ['#000000', [0, 0, 0]]]) {
      x.fillStyle = colour; x.fillRect(0, 0, 8, 8);
      flat[colour] = read().every((v, i) => v === [...rgb, 255][i % 4]);
    }
    x.fillStyle = '#6a8fb3'; x.fillRect(0, 0, 8, 8);
    const first = read();
    const uniform = first.every((v, i) => v === first[i % 4]);
    const close = first.every((v, i) => Math.abs(v - [0x6a, 0x8f, 0xb3, 255][i % 4]) <= 1);
    for (let i = 0; i < 20; i++) x.putImageData(x.getImageData(0, 0, 8, 8), 0, 0);
    const stable = String(read()) === String(first);

    const blob = await new Promise(r => c.toBlob(r));
    const off = new OffscreenCanvas(8, 8); off.getContext('2d').drawImage(c, 0, 0);
    const offBlob = await off.convertToBlob({ type: 'image/png' });

    const gl = document.createElement('canvas').getContext('webgl');
    let webgl = null;
    if (gl) {
      gl.clearColor(0.3, 0.5, 0.7, 1); gl.clear(gl.COLOR_BUFFER_BIT);
      const px = new Uint8Array(4); gl.readPixels(0, 0, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px);
      webgl = { info: gl.getExtension('WEBGL_debug_renderer_info'), listed: gl.getSupportedExtensions().includes('WEBGL_debug_renderer_info'), name: gl.getParameter(0x9246), pixel: Math.abs(px[0] - 77) <= 1 && px[3] === 255, works: gl.getParameter(gl.MAX_TEXTURE_SIZE) > 0 };
    }

    const f = HTMLCanvasElement.prototype.toDataURL;
    let wrongThis = '', wrongStack = '';
    try { f.call({}); } catch (e) { wrongThis = e.constructor.name + e.message; wrongStack = e.stack; }
    const frame = document.body.appendChild(document.createElement('iframe'));
    return {
      flat, uniform, close, stable, blob: blob.size > 0, offBlob: offBlob.type, webgl,
      native: String(f), nativeToString: Function.prototype.toString.toString(), name: f.name, length: f.length, wrongThis,
      empty: (() => { const e = document.createElement('canvas'); e.width = 0; return e.toDataURL(); })(),
      names: Object.getOwnPropertyNames(window).filter(n => /ghost|finger|seed|noise/i.test(n)),
      ownProps: Object.keys(HTMLCanvasElement.prototype).includes('toDataURL'), battery: 'getBattery' in navigator, frame: !!frame,
    };
  });
  assert.deepEqual(safe.flat, { '#ff0000': true, '#ffffff': true, '#000000': true }, 'pure colours are exact');
  assert.ok(safe.uniform && safe.close && safe.stable, 'flat areas stay flat and writing back does not drift');
  assert.ok(safe.blob && safe.offBlob === 'image/png');
  assert.ok(safe.webgl, 'WebGL must run for this test');
  assert.deepEqual(safe.webgl, { info: null, listed: false, name: null, pixel: true, works: true });
  assert.equal(safe.native, 'function toDataURL() { [native code] }');
  assert.equal(safe.nativeToString, 'function toString() { [native code] }');
  assert.deepEqual([safe.name, safe.length, safe.empty], ['toDataURL', 0, 'data:,']);
  assert.match(safe.wrongThis, /^TypeErrorIllegal invocation|^TypeError/);
  assert.deepEqual(safe.names, []);
  assert.equal(safe.battery, false);

  // Ad boxes are hidden, even where the page allows no inline styles.
  const hide = fs.readFileSync(path.resolve(__dirname, '../../ui/inject/hide.js'), 'utf8').trim();
  const strict = await browser.newPage();
  await strict.goto(at('a.test') + 'strict');
  await strict.evaluate(`${hide}(${JSON.stringify('.ad{display:none!important}\n:no-such-thing(.x){display:none!important}\n.ad2{display:none!important}\n')});`);
  assert.deepEqual(await strict.evaluate(() => ['ad', 'ad2', 'fine'].map(c => getComputedStyle(document.querySelector('.' + c)).display)), ['none', 'none', 'block'], 'an unknown selector costs only its own rule');

  // Speed on a large canvas
  const ms = await a1.evaluate(() => {
    const c = document.createElement('canvas'); c.width = 1920; c.height = 1080;
    const x = c.getContext('2d', { willReadFrequently: true });
    for (let i = 0; i < 500; i++) { x.fillStyle = `hsl(${i},50%,50%)`; x.fillRect(Math.random() * 1900, Math.random() * 1000, 200, 200); }
    const t = performance.now(); x.getImageData(0, 0, 1920, 1080); return performance.now() - t;
  });
  await browser.close();
  server.close();
  console.log(`fingerprint tests passed (1920x1080 read: ${ms.toFixed(0)} ms)`);
})().catch(e => { console.error(e); process.exit(1); });

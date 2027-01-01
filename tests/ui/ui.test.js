// Drives the real toolbar page in Chromium with a stand-in for the browser.
// Run: node tests/ui/ui.test.js [screenshot-folder]
const assert = require('node:assert/strict');
const path = require('node:path');
const { chromium } = require('playwright');

const tab = (id, over = {}) => ({ id, mode: 'normal', page: 'web', url: `https://site${id}.test/`, host: `site${id}.test`, title: `Site ${id}`,
  favicon: '', security: 'secure', loading: false, canGoBack: false, canGoForward: false, audible: false, muted: false, zoom: 100, ...over });
const state = (tabs, active, over = {}) => ({ type: 'state', tabs, active, permission: null, find: { matches: 0, active: 0 }, ...over });

(async () => {
  const browser = await chromium.launch();
  const shots = process.argv[2];
  const open = async options => {
    const page = await browser.newPage({ viewport: { width: 1100, height: 640 }, deviceScaleFactor: shots ? 2 : 1, ...options });
    page.on('pageerror', e => { throw e; });
    await page.addInitScript(() => {
      const listeners = [];
      window.sent = [];
      Object.defineProperty(window, 'chrome', { value: { webview: { postMessage: m => window.sent.push(m), addEventListener: (_, f) => listeners.push(f) } } });
      window.receive = data => listeners.forEach(f => f({ data }));
    });
    await page.goto('file://' + path.resolve(__dirname, '../../ui/index.html'));
    return page;
  };
  const push = (page, s) => page.evaluate(d => window.receive(d), s);
  const take = (page, cmd) => page.evaluate(c => { const m = window.sent.filter(x => x.cmd === c); window.sent = []; return m; }, cmd);

  const page = await open();
  assert.equal((await take(page, 'ready')).length, 1);

  // Navigation and the address bar
  await push(page, state([tab(1), tab(2)], 1));
  assert.equal(await page.inputValue('#address'), 'https://site1.test/');
  await page.fill('#address', 'hello world');
  await push(page, state([tab(1, { title: 'Changed' }), tab(2)], 1));
  assert.equal(await page.inputValue('#address'), 'hello world', 'typing is not overwritten');
  await page.press('#address', 'Enter');
  assert.deepEqual(await take(page, 'navigate'), [{ cmd: 'navigate', text: 'hello world' }]);
  await page.fill('#address', 'draft');
  await push(page, state([tab(1), tab(2)], 2));
  assert.equal(await page.inputValue('#address'), 'https://site2.test/', 'switching tabs drops the draft');

  // Website text is never treated as HTML
  await push(page, state([tab(1, { title: '<img src=x onerror=alert(1)>', url: 'https://a.test/"><script>' })], 1));
  assert.equal(await page.locator('.tab .title').innerText(), '<img src=x onerror=alert(1)>');
  assert.equal(await page.locator('.tab img').count(), 1);

  // Security label only shows what the browser reported
  for (const [value, text] of [['secure', 'Secure'], ['notSecure', 'Not secure'], ['dangerous', 'Certificate error']]) {
    await push(page, state([tab(1, { security: value })], 1));
    assert.equal(await page.innerText('#security'), text);
  }
  await push(page, state([tab(1, { security: 'unknown' })], 1));
  assert.equal(await page.isVisible('#security'), false);

  // Tabs: activate, close, middle click, drag
  await push(page, state([tab(1), tab(2), tab(3)], 1));
  await page.evaluate(() => { window.sent = []; });
  await page.locator('.tab').nth(1).click();
  assert.deepEqual(await take(page, 'activateTab'), [{ cmd: 'activateTab', tab: 2 }]);
  await page.locator('.tab .close').nth(2).click();
  assert.deepEqual(await take(page, 'closeTab'), [{ cmd: 'closeTab', tab: 3 }]);
  await page.locator('.tab').nth(0).click({ button: 'middle' });
  assert.deepEqual(await take(page, 'closeTab'), [{ cmd: 'closeTab', tab: 1 }]);
  const box = await page.locator('.tab').nth(0).boundingBox();
  await page.mouse.move(box.x + 30, box.y + 10);
  await page.mouse.down();
  await page.mouse.move(box.x + box.width * 1.7, box.y + 10, { steps: 8 });
  await page.mouse.up();
  assert.deepEqual(await take(page, 'moveTab'), [{ cmd: 'moveTab', tab: 1, index: 1 }]);

  // Permission prompt and layout report
  const before = await page.evaluate(() => document.getElementById('chrome').offsetHeight);
  await push(page, state([tab(1)], 1, { permission: { request: 9, origin: 'https://a.test', kind: 'camera' } }));
  assert.equal(await page.innerText('#permission-text'), 'https://a.test wants to use your camera.');
  await page.waitForFunction(h => window.sent.some(m => m.cmd === 'layout' && m.height > h), before);
  await page.click('#permission-deny');
  assert.deepEqual(await take(page, 'answerPermission'), [{ cmd: 'answerPermission', request: 9, allow: false }]);

  // Find bar
  await push(page, state([tab(1)], 1));
  await page.evaluate(() => window.receive({ type: 'openFind' }));
  await page.fill('#find-text', 'ghost');
  assert.deepEqual((await take(page, 'find')).at(-1), { cmd: 'find', text: 'ghost' });
  await push(page, state([tab(1)], 1, { find: { matches: 4, active: 2 } }));
  assert.equal(await page.innerText('#find-count'), '2 of 4');
  await page.press('#find-text', 'Enter');
  assert.equal((await take(page, 'findNext')).length, 1);
  await page.press('#find-text', 'Shift+Enter');
  assert.equal((await page.evaluate(() => window.sent.map(m => m.cmd))).join(), 'findPrevious');
  await page.press('#find-text', 'Escape');
  assert.equal(await page.isVisible('#find'), false);

  // New tab page opens modes
  await push(page, state([tab(1, { page: 'newtab', url: '', title: '' })], 1));
  await page.click('[data-mode=isolated]');
  assert.deepEqual(await take(page, 'newTab'), [{ cmd: 'newTab', mode: 'isolated' }]);

  // Many tabs must not overflow the window
  await push(page, state(Array.from({ length: 20 }, (_, i) => tab(i + 1)), 3));
  assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth && document.getElementById('new-tab').getBoundingClientRect().right <= innerWidth));

  if (shots) {
    const demo = [tab(1, { title: 'Example Domain' }), tab(2, { title: 'Video site', audible: true }), tab(3, { mode: 'stealth', title: 'Search results' }), tab(4, { mode: 'isolated', page: 'newtab', url: '', title: '' })];
    for (const scheme of ['light', 'dark']) {
      const p = await open({ colorScheme: scheme });
      await push(p, state(demo, 4));
      await p.screenshot({ path: path.join(shots, `newtab-${scheme}.png`) });
      await push(p, state([tab(1, { title: 'Example Domain', security: 'notSecure', loading: true, zoom: 125, canGoBack: true }), ...demo.slice(1)], 1, { permission: { request: 1, origin: 'https://meet.test', kind: 'camera' } }));
      await p.evaluate(() => window.receive({ type: 'openFind' }));
      await p.locator('#chrome').screenshot({ path: path.join(shots, `toolbar-${scheme}.png`) });
    }
  }
  await browser.close();
  console.log('ui tests passed');
})().catch(e => { console.error(e); process.exit(1); });

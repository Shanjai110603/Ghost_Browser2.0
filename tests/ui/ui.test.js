// Drives the real toolbar page in Chromium with a stand-in for the browser.
// Run: node tests/ui/ui.test.js [screenshot-folder]
const assert = require('node:assert/strict');
const path = require('node:path');
const { chromium } = require('playwright');

const tab = (id, over = {}) => ({ id, mode: 'normal', page: 'web', url: `https://site${id}.test/`, host: `site${id}.test`, title: `Site ${id}`,
  favicon: '', security: 'secure', loading: false, canGoBack: false, canGoForward: false, audible: false, muted: false, zoom: 100, blocked: 0, ...over });
const state = (tabs, active, over = {}) => ({ type: 'state', tabs, active, permission: null, protection: { site: 'site1.test', on: true }, find: { matches: 0, active: 0 }, tor: { state: 'off', progress: 0, summary: '', problem: '' }, passwords: { usable: true, busy: false, usesPassword: true, waiting: false, state: 'none', matches: [] }, bookmarked: false, downloads: { active: 0, percent: -1 }, ...over });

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

  // Suggestions: overlay height, keyboard, no stale answers
  await push(page, state([tab(1)], 1, { bookmarked: true }));
  assert.equal(await page.getAttribute('#star', 'aria-pressed'), 'true');
  await page.fill('#address', 'gh');
  await page.waitForFunction(() => window.sent.some(m => m.cmd === 'suggest' && m.text === 'gh'));
  await push(page, { type: 'suggestions', text: 'old', items: [{ url: 'https://x.test/', title: 'x', bookmarked: false }] });
  assert.equal(await page.isVisible('#suggestions'), false);
  await push(page, { type: 'suggestions', text: 'gh', items: [{ url: 'https://ghost.test/', title: '<b>Ghost</b>', bookmarked: true }, { url: 'https://gh.test/', title: '', bookmarked: false }] });
  assert.ok((await take(page, 'layout')).at(-1).overlay > 40);
  await page.press('#address', 'ArrowDown');
  assert.equal(await page.inputValue('#address'), 'https://ghost.test/');
  await page.press('#address', 'ArrowUp');
  assert.equal(await page.inputValue('#address'), 'gh');
  await page.press('#address', 'ArrowUp');
  await page.press('#address', 'Enter');
  assert.deepEqual(await take(page, 'navigate'), [{ cmd: 'navigate', text: 'https://gh.test/' }]);
  assert.equal(await page.isVisible('#suggestions'), false);
  await push(page, state([tab(1, { mode: 'stealth' })], 1));
  assert.equal(await page.isVisible('#star'), false, 'private tabs cannot be bookmarked');

  // Risky download prompt
  await push(page, state([tab(1)], 1, { permission: { request: 3, origin: 'https://a.test', kind: 'riskyDownload', detail: 'setup.exe' } }));
  assert.match(await page.innerText('#permission-text'), /setup\.exe.*can run programs/);
  assert.equal(await page.innerText('#permission-allow'), 'Keep');

  await push(page, state([tab(1)], 1, { permission: { request: 4, origin: '', kind: 'dns', detail: '' } }));
  assert.match(await page.innerText('#permission-text'), /^Encrypted DNS/);

  // Shield
  await push(page, state([tab(1, { blocked: 7 })], 1));
  await take(page, 'layout');
  await page.click('#shield');
  assert.match(await page.innerText('#shield-panel'), /on for site1\.test[^]*7 requests/);
  assert.ok((await take(page, 'layout')).at(-1).overlay > 40, 'the panel covers the page');
  await page.click('#shield-toggle');
  assert.deepEqual(await take(page, 'setProtection'), [{ cmd: 'setProtection', text: 'site1.test', allow: false }]);
  assert.equal(await page.isVisible('#shield-panel'), false);
  await push(page, state([tab(1)], 1, { protection: { site: 'site1.test', on: false } }));
  await page.click('#shield');
  await page.press('#shield-toggle', 'Escape');
  assert.equal(await page.isVisible('#shield-panel'), false);
  await push(page, state([tab(1)], 1, { protection: { site: '', on: true } }));
  assert.equal(await page.isVisible('#shield'), false);

  // History
  const built = (name, over = {}) => state([tab(1, { page: name, url: '', title: '' })], 1, over);
  await push(page, built('history'));
  assert.deepEqual(await take(page, 'loadHistory'), [{ cmd: 'loadHistory', text: '', index: 0 }]);
  const now = Math.floor(Date.now() / 1000);
  await push(page, { type: 'history', query: '', offset: 0, more: true, items: [{ url: 'https://a.test/', title: '<i>A</i>', time: now }, { url: 'https://b.test/', title: 'B', time: now - 5 * 86400 }] });
  assert.equal(await page.locator('#history-list h2').count(), 2);
  assert.equal(await page.locator('#history-list .link span').first().innerText(), '<i>A</i>');
  await page.click('#history-more');
  assert.deepEqual(await take(page, 'loadHistory'), [{ cmd: 'loadHistory', text: '', index: 2 }]);
  await page.locator('#history-list .small').first().click();
  assert.deepEqual(await take(page, 'removeHistory'), [{ cmd: 'removeHistory', text: 'https://a.test/' }]);
  await page.locator('#history-list .link').first().click({ modifiers: ['Control'] });
  assert.deepEqual(await take(page, 'openUrl'), [{ cmd: 'openUrl', text: 'https://b.test/', background: true }]);

  // Bookmarks: search, edit, remove
  await push(page, built('bookmarks'));
  await push(page, { type: 'bookmarks', items: [{ id: 4, url: 'https://a.test/', title: 'Alpha', folder: '' }, { id: 5, url: 'https://b.test/', title: 'Beta', folder: 'Work' }] });
  await page.fill('#bookmarks-search', 'work');
  assert.equal(await page.locator('#bookmarks-list .item').count(), 1);
  await page.locator('#bookmarks-list .small').first().click();
  await page.fill('#bookmarks-list form input >> nth=0', 'Beta 2');
  await page.press('#bookmarks-list form input >> nth=0', 'Enter');
  assert.deepEqual(await take(page, 'editBookmark'), [{ cmd: 'editBookmark', request: 5, text: 'Beta 2', name: 'Work' }]);
  await push(page, { type: 'changed', what: 'bookmarks' });
  assert.equal((await take(page, 'loadBookmarks')).length, 1);

  // Downloads
  const dl = (id, over) => ({ id, name: `file${id}.zip`, from: 'https://a.test', mode: 'normal', state: 'active', received: 512000, total: 1024000, time: now, ...over });
  await push(page, built('downloads', { downloads: { active: 1, percent: 50 } }));
  await push(page, { type: 'downloads', items: [dl(2), dl(1, { state: 'done', mode: 'stealth' })] });
  assert.equal(await page.locator('#downloads-list .download').count(), 2);
  assert.equal(await page.isVisible('#downloads-button'), true);
  await page.click('[aria-label="Cancel file2.zip"]');
  assert.deepEqual(await take(page, 'downloadAction'), [{ cmd: 'downloadAction', request: 2, name: 'cancel' }]);
  await push(page, { type: 'downloads', items: [] });
  assert.equal(await page.locator('#downloads-list .empty').count(), 1);

  // Settings
  const settings = { type: 'settings', version: 'Ghost Browser 2.0', engines: [{ id: 'duckduckgo', name: 'DuckDuckGo' }, { id: 'brave', name: 'Brave Search' }],
    values: { search: 'brave', restoreTabs: true, saveHistory: false, askDownload: false, historyDays: '30', blockAds: true, fingerprint: true, dns: 'quad9', torBridge: 'none', torBridgeLines: '', savePasswords: true, vaultLockMinutes: '15' },
    privacy: { listsUpdated: 0, rules: 137602, updating: false, dns: 'encrypted' } };
  await push(page, built('settings'));
  await push(page, settings);
  assert.equal(await page.inputValue('[data-setting=search]'), 'brave');
  assert.equal(await page.isChecked('[data-setting=saveHistory]'), false);
  await page.check('[data-setting=saveHistory]');
  assert.deepEqual(await take(page, 'setSetting'), [{ cmd: 'setSetting', name: 'saveHistory', text: 'true' }]);
  assert.match(await page.innerText('#dns-status'), /^On\./);
  await page.selectOption('[data-setting=dns]', 'system');
  assert.deepEqual(await take(page, 'setSetting'), [{ cmd: 'setSetting', name: 'dns', text: 'system' }]);
  await page.click('#lists-update');
  assert.equal((await take(page, 'updateLists')).length, 1);
  await page.click('#clear-run');
  assert.deepEqual(await take(page, 'clearData'), [{ cmd: 'clearData', hours: 1, history: true, downloads: false, siteData: false, cache: true }]);
  await push(page, { type: 'notice', text: 'Done' });
  assert.equal(await page.isEnabled('#clear-run'), true);

  await page.selectOption('[data-setting=torBridge]', 'custom');
  assert.deepEqual(await take(page, 'setSetting'), [{ cmd: 'setSetting', name: 'torBridge', text: 'custom' }]);
  assert.equal(await page.isVisible('#bridge-lines'), false);
  await push(page, { ...settings, values: { ...settings.values, torBridge: 'custom' } });
  await page.fill('#bridge-lines', ' 192.0.2.1:443\n');
  await page.click('#bridge-form button');
  assert.deepEqual(await take(page, 'setSetting'), [{ cmd: 'setSetting', name: 'torBridgeLines', text: '192.0.2.1:443' }]);

  // Tor tabs: progress, failure, ready
  const tor = (over, page = 'newtab') => state([tab(1, { mode: 'tor', page, url: page === 'tor' ? 'https://a.test/' : '', title: '' })], 1, { tor: { state: 'starting', progress: 0, summary: '', problem: '', ...over } });
  await push(page, tor({ progress: 45, summary: 'Asking for relay <b>descriptors</b>' }));
  assert.equal(await page.isVisible('#newtab'), false);
  assert.equal(await page.innerText('#tor-text'), 'Asking for relay <b>descriptors</b>');
  assert.equal(await page.inputValue('#address'), '');
  await push(page, tor({ progress: 45 }, 'tor'));
  assert.equal(await page.inputValue('#address'), 'https://a.test/');
  assert.equal(await page.isVisible('#tor-retry'), false);
  await push(page, tor({ state: 'failed', problem: 'Tor stopped unexpectedly.' }, 'tor'));
  assert.equal(await page.innerText('#tor-text'), 'Tor stopped unexpectedly.');
  await page.click('#tor-retry');
  assert.equal((await take(page, 'restartTor')).length, 1);
  await push(page, tor({ state: 'ready', progress: 100 }));
  assert.match(await page.innerText('#newtab'), /^Tor tab[^]*not Tor Browser/);
  assert.equal(await page.innerText('#mode'), 'Tor');
  await page.evaluate(() => { window.sent = []; });
  await page.click('#new-tab');
  assert.deepEqual(await take(page, 'newTab'), [{ cmd: 'newTab', mode: 'tor' }], 'the + button stays in Tor');

  // Passwords: the panel over a page
  const vault = (over = {}) => ({ usable: true, busy: false, usesPassword: true, waiting: false, state: 'open', matches: [], ...over });
  await push(page, state([tab(1)], 1, { passwords: vault({ state: 'locked' }) }));
  await page.click('#key');
  await page.fill('#key-master', 'secret words');
  await page.press('#key-master', 'Enter');
  assert.deepEqual(await take(page, 'unlockVault'), [{ cmd: 'unlockVault', secret: 'secret words' }]);
  assert.equal(await page.inputValue('#key-master'), '');
  await push(page, { type: 'wrongPassword', text: 'That password is not correct.' });
  assert.equal(await page.innerText('#key-text'), 'That password is not correct.');
  await push(page, state([tab(1)], 1, { passwords: vault({ matches: [{ id: 5, username: '<b>me</b>' }] }) }));
  assert.equal(await page.innerText('#key-matches .name'), '<b>me</b>');
  await page.evaluate(() => { window.sent = []; });
  await page.click('#key-matches button >> nth=0');
  assert.deepEqual(await take(page, 'fillPassword'), [{ cmd: 'fillPassword', request: 5 }]);
  assert.equal(await page.isVisible('#key-panel'), false);
  await page.click('#key');
  await page.click('#key-generate');
  assert.deepEqual(await take(page, 'generatePassword'), [{ cmd: 'generatePassword', index: 20, allow: true }]);
  await push(page, { type: 'generated', id: 0, text: 'Abc' });
  assert.deepEqual(await take(page, 'fillNewPassword'), [{ cmd: 'fillNewPassword', secret: 'Abc' }]);
  await push(page, state([tab(1)], 1, { passwords: vault({ usable: false }) }));
  assert.equal(await page.isVisible('#key'), false);
  await push(page, state([tab(1)], 1, { permission: { request: 8, origin: 'https://a.test', kind: 'savePassword', detail: 'me' } }));
  assert.equal(await page.innerText('#permission-text'), 'Save the password for “me” on https://a.test?');
  await take(page, 'layout');
  await push(page, { type: 'notice', text: 'Saved' });
  assert.ok((await take(page, 'layout')).at(-1).overlay > 20, 'a notice is visible above a web page');

  // Passwords: the page
  await push(page, built('passwords', { passwords: vault({ state: 'none' }) }));
  await push(page, { type: 'passwords', items: [] });
  await page.fill('#setup-first', 'short');
  await page.click('#setup-save');
  assert.match(await page.innerText('#notice'), /10 characters/);
  await page.fill('#setup-first', 'four random words');
  await page.fill('#setup-second', 'four random wordz');
  await page.click('#setup-save');
  assert.equal((await take(page, 'setVaultLock')).length, 0);
  await page.fill('#setup-second', 'four random words');
  await page.click('#setup-save');
  assert.deepEqual(await take(page, 'setVaultLock'), [{ cmd: 'setVaultLock', secret: 'four random words' }]);
  await push(page, built('passwords', { passwords: vault() }));
  const logins = [{ id: 1, origin: 'https://www.mail.test', username: 'me@mail.test', changed: now }, { id: 2, origin: 'https://bank.test', username: '', changed: now }];
  await push(page, { type: 'passwords', items: logins });
  assert.equal(await page.isVisible('#passwords-setup'), false);
  assert.match(await page.locator('#passwords-list .item').first().innerText(), /^bank\.test/);
  await page.click('[aria-label="Show me@mail.test on https://www.mail.test"]');
  assert.deepEqual(await take(page, 'showPassword'), [{ cmd: 'showPassword', request: 1 }]);
  await push(page, { type: 'password', id: 1, text: '<i>pw</i>' });
  assert.equal(await page.innerText('code[data-id="1"]'), '<i>pw</i>');
  await page.click('#passwords-add');
  await page.fill('#edit-site', 'shop.test');
  await page.fill('#edit-name', 'me');
  await page.click('#edit-generate');
  await push(page, { type: 'generated', id: 0, text: 'Xy7' });
  await page.click('#password-edit .primary');
  assert.deepEqual(await take(page, 'savePassword'), [{ cmd: 'savePassword', request: 0, text: 'https://shop.test', name: 'me', secret: 'Xy7' }]);
  await push(page, built('passwords', { passwords: vault({ state: 'locked' }) }));
  assert.equal(await page.isVisible('#passwords-list'), false);
  assert.equal(await page.locator('code').count(), 0, 'locking removes what was shown');

  // Many tabs must not overflow the window
  await push(page, state(Array.from({ length: 20 }, (_, i) => tab(i + 1)), 3));
  assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth && document.getElementById('new-tab').getBoundingClientRect().right <= innerWidth));

  if (shots) {
    const demo = [tab(1, { title: 'Example Domain' }), tab(2, { title: 'Video site', audible: true }), tab(3, { mode: 'stealth', title: 'Search results' }), tab(4, { mode: 'isolated', page: 'newtab', url: '', title: '' })];
    for (const scheme of ['light', 'dark']) {
      const p = await open({ colorScheme: scheme });
      await push(p, state(demo, 4));
      await p.screenshot({ path: path.join(shots, `newtab-${scheme}.png`) });
      await push(p, state([tab(1, { title: 'Example Domain', security: 'notSecure', loading: true, zoom: 125, canGoBack: true, blocked: 12 }), ...demo.slice(1)], 1, { permission: { request: 1, origin: 'https://meet.test', kind: 'camera' } }));
      await p.evaluate(() => window.receive({ type: 'openFind' }));
      await p.locator('#chrome').screenshot({ path: path.join(shots, `toolbar-${scheme}.png`) });
      await push(p, tor({ progress: 45, summary: 'Asking for relay descriptors' }));
      await p.screenshot({ path: path.join(shots, `tor-${scheme}.png`) });
      await push(p, tor({ state: 'ready' }));
      await p.screenshot({ path: path.join(shots, `tor-ready-${scheme}.png`) });
      const show = async (name, message, over) => {
        await push(p, built(name, over));
        await push(p, message);
        await p.screenshot({ path: path.join(shots, `${name}-${scheme}.png`) });
      };
      const marks = ['News', 'Mail', 'Music', 'Maps', 'Recipes'].map((t, i) => ({ id: i + 1, url: `https://www.${t.toLowerCase()}.test/`, title: t, folder: i > 2 ? 'Home / Cooking' : '' }));
      await show('newtab', { type: 'bookmarks', items: marks });
      await show('bookmarks', { type: 'bookmarks', items: marks });
      await show('history', { type: 'history', query: '', offset: 0, more: true, items: marks.map((m, i) => ({ ...m, title: `${m.title} front page`, time: now - i * 30000 })) });
      await show('downloads', { type: 'downloads', items: [dl(3), dl(2, { state: 'done' }), dl(1, { state: 'failed', mode: 'isolated' })] }, { downloads: { active: 1, percent: 50 } });
      await show('passwords', { type: 'passwords', items: logins }, { passwords: vault() });
      await show('passwords', { type: 'passwords', items: [] }, { passwords: vault({ state: 'none' }) });
      await p.screenshot({ path: path.join(shots, `setup-${scheme}.png`) });
      await show('passwords', { type: 'passwords', items: logins }, { passwords: vault() });
      await push(p, state([tab(1)], 1, { passwords: vault({ matches: [{ id: 1, username: 'me@mail.test' }] }) }));
      await p.click('#key');
      await p.screenshot({ path: path.join(shots, `key-${scheme}.png`) });
      await show('settings', { ...settings, values: { ...settings.values, torBridge: 'custom', torBridgeLines: '' } });
      await p.locator('#tor-section').screenshot({ path: path.join(shots, `bridges-${scheme}.png`) });
      await p.fill('#address', 'ma');
      await push(p, { type: 'suggestions', text: 'ma', items: [{ ...marks[1], bookmarked: true }, { ...marks[3], title: 'Maps and directions for everywhere', bookmarked: false }] });
      await p.screenshot({ path: path.join(shots, `suggest-${scheme}.png`) });
    }
  }
  await browser.close();
  console.log('ui tests passed');
})().catch(e => { console.error(e); process.exit(1); });

// Drives the sign-in script in real Chromium with the same DevTools calls the
// browser makes. Run: node tests/ui/login.test.js
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { chromium } = require('playwright');

const source = `(${fs.readFileSync(path.resolve(__dirname, '../../ui/inject/login.js'), 'utf8')})`;
const pages = {
  '/plain': '<form action="/next"><input name=q type=search><input name=user><input type=password name=p><input type=checkbox><button>Go</button></form>',
  '/app': `<div><input type=email id=e><input type=password id=p><button type=button id=eye onclick="p.type = p.type === 'text' ? 'password' : 'text'">Show</button><button type=button onclick="setTimeout(() => this.parentNode.remove(), 300)" id=go>Go</button></div>`,
  '/change': '<form action="/next"><input name=user value=anna><input type=password id=old><input type=password id=a autocomplete=new-password><input type=password id=b autocomplete=new-password><button>Change</button></form>',
  '/shadow': '<div id=h></div><script>h.attachShadow({mode:"open"}).innerHTML = "<input id=u><input type=password id=p>"</script>',
  '/first': '<input name=search><form><input name=login_id></form>',
  '/hidden': '<form><input name=user style="opacity:0"><input type=password style="opacity:0"><input type=password style="display:none"></form>',
  '/next': 'next', '/csp': '<form action="/next"><input name=user><input type=password><button>Go</button></form>',
};

(async () => {
  const server = http.createServer((q, r) => {
    r.setHeader('content-type', 'text/html');
    if (q.url.startsWith('/csp')) r.setHeader('content-security-policy', "default-src 'none'");
    r.end('<!DOCTYPE html>' + (pages[q.url.split('?')[0]] ?? ''));
  });
  await new Promise(r => server.listen(0, '127.0.0.1', r));
  const origin = `http://127.0.0.1:${server.address().port}`;
  const browser = await chromium.launch();
  const page = await browser.newPage();
  const cdp = await page.context().newCDPSession(page);
  let events = [], world = 0;
  cdp.on('Runtime.bindingCalled', e => { if (e.name === 'ghostLogin' && e.executionContextId === world) events.push(JSON.parse(e.payload)); });
  const run = async (...args) => {
    const { frameTree } = await cdp.send('Page.getFrameTree');
    world = (await cdp.send('Page.createIsolatedWorld', { frameId: frameTree.frame.id, worldName: 'ghost' })).executionContextId;
    if (args[0] === 'watch') await cdp.send('Runtime.addBinding', { name: 'ghostLogin', executionContextId: world });
    const { result } = await cdp.send('Runtime.callFunctionOn', { executionContextId: world, functionDeclaration: source, returnByValue: true, arguments: args.map(value => ({ value })) });
    return result.value;
  };
  const open = async name => { await page.goto(origin + name); events = []; assert.equal(await run('watch', origin), 'watching'); };
  const settle = () => page.waitForTimeout(150);

  // An ordinary form, sent with Enter
  await open('/plain');
  assert.deepEqual(await page.evaluate(() => [typeof ghostLogin, typeof ghostKnown]), ['undefined', 'undefined'], 'the page sees nothing');
  await page.fill('[name=q]', 'other');
  await page.fill('[name=user]', 'anna');
  await page.locator('[name=p]').pressSequentially('hunter2');
  await page.press('[name=p]', 'Enter');
  await page.waitForURL('**/next*');
  assert.deepEqual(events.map(e => [e.step, e.username, e.password, e.origin]), [['attempt', 'anna', 'hunter2', origin]]);

  // The page's own code can't pretend that someone signed in
  await open('/plain');
  await page.evaluate(() => { const p = document.querySelector('[name=p]'); p.value = 'fake'; p.dispatchEvent(new Event('input', { bubbles: true })); p.form.addEventListener('submit', e => e.preventDefault()); p.form.requestSubmit(); });
  await settle();
  assert.deepEqual(events, []);

  // An app without a form: "show password" must not look like success
  await open('/app');
  await page.fill('#e', 'a@b.test');
  await page.locator('#p').pressSequentially('pw1');
  await page.click('#eye');
  await page.waitForTimeout(600);
  assert.ok(events.every(e => e.step === 'attempt'), 'still on the form');
  await page.press('#p', 'End');
  await page.locator('#p').pressSequentially('2');
  await page.click('#go');
  await page.waitForTimeout(900);
  assert.equal(events.at(-1).step, 'done');
  assert.deepEqual([events.at(-2).username, events.at(-2).password], ['a@b.test', 'pw12']);

  // Changing a password reports the new one
  await open('/change');
  await page.locator('#old').pressSequentially('old');
  assert.equal(await run('new', origin, '', 'Fresh-1'), 'filled');
  assert.deepEqual(await page.evaluate(() => ['old', 'a', 'b'].map(id => document.getElementById(id).value)), ['old', 'Fresh-1', 'Fresh-1']);
  await page.click('button');
  await page.waitForURL('**/next*');
  assert.deepEqual([events[0].username, events[0].password], ['anna', 'Fresh-1']);

  // Filling: fields, events, and only on the right site
  await open('/plain');
  await page.evaluate(() => { window.heard = []; document.addEventListener('input', e => heard.push(e.target.name)); });
  assert.equal(await run('fill', 'https://other.test', 'anna', 'pw'), 'moved');
  assert.equal(await page.inputValue('[name=p]'), '');
  assert.equal(await run('fill', origin, 'anna', 'pw'), 'filled');
  assert.deepEqual(await page.evaluate(() => [document.querySelector('[name=q]').value, document.querySelector('[name=user]').value, document.querySelector('[name=p]').value, heard.join()]), ['', 'anna', 'pw', 'user,p']);
  await page.click('button');
  await page.waitForURL('**/next*');
  assert.deepEqual(events, [], 'a filled login is not offered again');

  await open('/shadow');
  assert.equal(await run('fill', origin, 'anna', 'pw'), 'filled');
  assert.deepEqual(await page.evaluate(() => ['u', 'p'].map(id => h.shadowRoot.getElementById(id).value)), ['anna', 'pw']);
  await open('/first');
  assert.equal(await run('fill', origin, 'anna', 'pw'), 'username');
  assert.deepEqual(await page.evaluate(() => [...document.querySelectorAll('input')].map(e => e.value)), ['', 'anna']);
  await open('/hidden');
  assert.equal(await run('fill', origin, 'anna', 'pw'), 'none', 'invisible fields get nothing');
  await open('/next');
  assert.equal(await run('fill', origin, 'anna', 'pw'), 'none');
  await open('/csp');
  await page.locator('[type=password]').pressSequentially('x');
  await page.click('button');
  await settle();
  assert.equal(events.length, 1, 'works on pages with a strict policy');

  await browser.close();
  server.close();
  console.log('login tests passed');
})().catch(e => { console.error(e); process.exit(1); });

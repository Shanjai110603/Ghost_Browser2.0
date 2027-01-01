'use strict';
// The toolbar page. It only draws the state the browser sends and reports what
// the user did. Page titles and addresses come from websites, so they are
// always inserted as text, never as HTML.

const $ = id => document.getElementById(id);
const host = window.chrome.webview;
const send = (cmd, data = {}) => host.postMessage({ cmd, ...data });

const PERMISSIONS = {
  camera: 'use your camera', microphone: 'use your microphone', geolocation: 'know your location',
  notifications: 'show notifications', clipboard: 'read your clipboard', downloads: 'download several files',
  files: 'read and change files you pick', midi: 'use your MIDI devices', windows: 'manage windows on your screens',
  autoplay: 'play sound automatically', network: 'connect to devices on your local network',
};
const SECURITY = {
  notSecure: ['Not secure', 'This connection is not encrypted. Others can read or change what you send.'],
  dangerous: ['Certificate error', "This site's identity could not be verified. Do not enter private information."],
};
const MODES = {
  normal: ['New tab', 'Search the web or type an address.'],
  stealth: ['Stealth tab', 'Cookies, cache and history from Stealth tabs are kept in memory and dropped when the last one closes. Websites and your network can still see your visits.'],
  isolated: ['Isolated tab', 'This tab shares nothing with your other tabs. Its folder is deleted when you close it. Websites and your network can still see your visits.'],
  tor: ['Tor tab', 'Websites see the address of a Tor server instead of yours. This is not Tor Browser: sites can still recognise your browser by its fingerprint. If being identified would put you in danger, use Tor Browser.'],
};
const MODE_LABELS = { stealth: 'Stealth', isolated: 'Isolated', tor: 'Tor' };
const PAGES = { history: 'History', bookmarks: 'Bookmarks', downloads: 'Downloads', settings: 'Settings', passwords: 'Passwords' };
const builtIn = tab => tab.page === 'newtab' || tab.page in PAGES;
const RELOAD_ICON = $('reload-path').getAttribute('d');
const STOP_ICON = 'm4 4 8 8M12 4l-8 8';

let state = { tabs: [], active: 0, permission: null, protection: { site: '', on: true }, find: { matches: 0, active: 0 }, tor: { state: 'off', progress: 0, summary: '', problem: '' }, passwords: { usable: false, busy: false, usesPassword: false, waiting: false, state: 'none', matches: [] }, bookmarked: false, downloads: { active: 0, percent: -1 } };
let editing = false;      // the user changed the address text
let shownTab = 0;
let shownPage = '';
const active = () => state.tabs.find(t => t.id === state.active);

// ── Tabs ─────────────────────────────────────────────────────
function icon(path) {
  const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  svg.setAttribute('viewBox', '0 0 16 16');
  const p = document.createElementNS('http://www.w3.org/2000/svg', 'path');
  p.setAttribute('d', path);
  svg.append(p);
  return svg;
}

function createTab(id) {
  const el = document.createElement('div');
  el.setAttribute('role', 'tab');
  el.dataset.id = id;
  const dot = Object.assign(document.createElement('span'), { className: 'dot' });
  const img = Object.assign(document.createElement('img'), { alt: '', hidden: true });
  img.draggable = false;
  const title = Object.assign(document.createElement('span'), { className: 'title' });
  const mute = Object.assign(document.createElement('button'), { className: 'mini mute', tabIndex: -1 });
  const close = Object.assign(document.createElement('button'), { className: 'mini close', tabIndex: -1, title: 'Close tab (Ctrl+W)' });
  close.setAttribute('aria-label', 'Close tab');
  close.append(icon('m3 3 10 10M13 3 3 13'));
  mute.append(icon('M2.5 6v4H5l3.5 3V3L5 6zM11 6a3 3 0 0 1 0 4M13 4a6 6 0 0 1 0 8'));
  el.append(dot, img, title, mute, close);

  close.addEventListener('click', () => send('closeTab', { tab: id }));
  mute.addEventListener('click', () => send('toggleMute', { tab: id }));
  el.addEventListener('pointerdown', e => {
    if (e.target.closest('button')) return;
    if (e.button === 1) e.preventDefault();
    if (e.button !== 0) return;
    send('activateTab', { tab: id });
    el.setPointerCapture(e.pointerId);
  });
  el.addEventListener('pointermove', e => {
    if (!el.hasPointerCapture(e.pointerId)) return;
    const items = [...$('tabs').children];
    const from = items.indexOf(el);
    // Cross the middle of a neighbour to swap places with it.
    const to = items.findIndex((other, i) => {
      const r = other.getBoundingClientRect();
      const middle = r.left + r.width / 2;
      return i < from ? e.clientX < middle : i > from && e.clientX > middle && (i === items.length - 1 || e.clientX < items[i + 1].getBoundingClientRect().left + items[i + 1].getBoundingClientRect().width / 2);
    });
    if (to >= 0 && el.dataset.target !== String(to)) {
      el.dataset.target = to;
      send('moveTab', { tab: id, index: to });
    }
  });
  el.addEventListener('lostpointercapture', () => delete el.dataset.target);
  el.addEventListener('auxclick', e => { if (e.button === 1) send('closeTab', { tab: id }); });
  el.addEventListener('contextmenu', e => { e.preventDefault(); send('tabMenu', { tab: id }); });
  el.addEventListener('keydown', e => {
    if (e.target === el && (e.key === 'Enter' || e.key === ' ')) { e.preventDefault(); send('activateTab', { tab: id }); }
  });
  return el;
}

function renderTabs() {
  const box = $('tabs');
  const existing = new Map([...box.children].map(el => [Number(el.dataset.id), el]));
  state.tabs.forEach((tab, i) => {
    const el = existing.get(tab.id) ?? createTab(tab.id);
    existing.delete(tab.id);
    if (box.children[i] !== el) box.insertBefore(el, box.children[i] ?? null);
    const selected = tab.id === state.active;
    const title = tab.title || (tab.page === 'newtab' ? MODES[tab.mode][0] : PAGES[tab.page] ?? tab.url) || 'Loading';
    el.className = `tab ${tab.mode}${tab.loading ? ' loading' : ''}`;
    el.setAttribute('aria-selected', selected);
    el.tabIndex = selected ? 0 : -1;
    el.title = title;
    const [dot, img, text, mute] = el.children;
    text.textContent = title;
    const showIcon = Boolean(tab.favicon) && !tab.loading;
    if (showIcon && img.getAttribute('src') !== tab.favicon) img.src = tab.favicon;
    img.hidden = !showIcon;
    dot.hidden = showIcon;
    mute.hidden = !tab.audible && !tab.muted;
    mute.style.opacity = tab.muted ? .4 : 1;
    mute.title = tab.muted ? 'Unmute tab' : 'Mute tab';
    mute.setAttribute('aria-label', mute.title);
  });
  existing.forEach(el => el.remove());
  const first = box.firstElementChild;
  const narrow = Boolean(first) && first.offsetWidth < 90;
  for (const el of box.children) el.classList.toggle('narrow', narrow);
}

// ── Toolbar ──────────────────────────────────────────────────
function renderToolbar(tab) {
  const address = $('address');
  if (tab.id !== shownTab) { editing = false; shownTab = tab.id; }
  const shown = builtIn(tab) ? '' : tab.url;
  if (!editing && address.value !== shown) address.value = shown;
  if (document.activeElement !== address) address.scrollLeft = 0;  // keep the site name visible

  $('back').disabled = !tab.canGoBack;
  $('forward').disabled = !tab.canGoForward;
  $('reload').disabled = builtIn(tab);
  const canBookmark = tab.mode === 'normal' && tab.page === 'web' && /^https?:/.test(tab.url);
  const { site, on } = state.protection;
  const count = tab.blocked > 999 ? '999+' : String(tab.blocked);
  $('shield').hidden = !site;
  $('shield').classList.toggle('off', !on);
  $('shield').title = on ? `Protection is on. ${count} blocked on this page.` : 'Protection is off for this site.';
  $('shield').setAttribute('aria-label', $('shield').title);
  $('shield-count').textContent = on && tab.blocked ? count : '';
  $('shield-title').textContent = `Protection is ${on ? 'on' : 'off'} for ${site}`;
  $('shield-text').textContent = on ? `${count} ${tab.blocked === 1 ? 'request' : 'requests'} blocked on this page. If something looks broken, turn protection off for this site.`
    : 'Ads and trackers can load here, and this site gets your real device readings.';
  $('shield-toggle').textContent = on ? 'Turn off and reload' : 'Turn on and reload';
  $('shield-toggle').className = on ? 'outline' : 'primary';
  if (!site && !$('shield-panel').hidden) showShield(false);
  $('key').hidden = !state.passwords.usable;
  $('key').classList.toggle('found', state.passwords.matches.length > 0);
  if (!$('key-panel').hidden) renderKey();
  if (!state.passwords.usable && !state.passwords.waiting) showKey(false);
  $('star').hidden = !canBookmark;
  $('star').setAttribute('aria-pressed', state.bookmarked);
  $('star').title = state.bookmarked ? 'Remove bookmark (Ctrl+D)' : 'Bookmark this page (Ctrl+D)';
  $('star').setAttribute('aria-label', $('star').title);
  const { active: running, percent } = state.downloads;
  $('downloads-button').hidden = running === 0;
  $('downloads-button').title = `${running} download${running === 1 ? '' : 's'} running (Ctrl+J)`;
  $('downloads-progress').style.width = `${percent < 0 ? 100 : percent}%`;
  $('reload-path').setAttribute('d', tab.loading ? STOP_ICON : RELOAD_ICON);
  $('reload').title = tab.loading ? 'Stop' : 'Reload (Ctrl+R)';
  $('reload').setAttribute('aria-label', tab.loading ? 'Stop' : 'Reload');

  const warning = tab.page === 'web' && SECURITY[tab.security];
  const secure = tab.page === 'web' && tab.security === 'secure';
  const security = $('security');
  security.hidden = !warning && !secure;
  security.className = tab.security;
  security.textContent = warning ? warning[0] : 'Secure';
  security.title = warning ? warning[1] : 'The connection is encrypted and the certificate is valid. This does not mean the site is trustworthy.';

  $('mode').hidden = tab.mode === 'normal';
  $('mode').className = tab.mode;
  $('mode').textContent = MODE_LABELS[tab.mode] ?? '';
  $('zoom').hidden = tab.zoom === 100;
  $('zoom').textContent = `${tab.zoom}%`;
}

let shownVault = '';
function renderPage(tab) {
  const wasHidden = $('newtab').hidden;
  // A Tor tab shows how far Tor is until it can be used.
  const waiting = tab.mode === 'tor' && (tab.page === 'tor' || (tab.page === 'newtab' && state.tor.state !== 'ready'));
  $('tor').hidden = !waiting;
  if (waiting) renderTor();
  $('newtab').hidden = tab.page !== 'newtab' || waiting;
  $('crashed').hidden = tab.page !== 'crashed';
  for (const name in PAGES) $(name).hidden = tab.page !== name;
  $('newtab-title').textContent = MODES[tab.mode][0];
  $('newtab-text').textContent = MODES[tab.mode][1];
  if (wasHidden) $('search').value = '';
  const key = `${tab.id} ${tab.page}`;
  if (key !== shownPage) { shownPage = key; loadPage(tab); }
  // The list follows at once when the vault opens or locks.
  const vault = JSON.stringify([tab.page === 'passwords', state.passwords.state, state.passwords.busy, state.passwords.usesPassword]);
  if (vault !== shownVault) { shownVault = vault; vaultChanged(); }
}

function renderTor() {
  const { state: now, progress, summary, problem } = state.tor;
  const failed = now === 'failed';
  $('tor-title').textContent = failed ? 'Tor is not running' : 'Connecting to Tor';
  $('tor-progress').hidden = failed;
  $('tor-progress').value = progress;
  $('tor-text').textContent = failed ? problem : problem ? `There is a problem: ${problem}` : summary || 'Starting';
  $('tor-hint').textContent = failed ? 'Tor tabs stay closed to the internet until it runs again.'
    : 'Nothing loads until Tor is ready. If this takes longer than a minute, your network may be blocking Tor. A bridge can help.';
  $('tor-retry').hidden = !failed;
}

function renderBars() {
  const ask = state.permission;
  $('permission').hidden = !ask;
  if (ask) {
    const risky = ask.kind === 'riskyDownload', dns = ask.kind === 'dns', update = ask.kind === 'updatePassword', save = update || ask.kind === 'savePassword';
    $('permission-text').textContent = save
      ? `${update ? 'Update' : 'Save'} the password ${ask.detail ? `for “${ask.detail}” ` : ''}on ${ask.origin}?`
      : dns
      ? 'Encrypted DNS can’t be reached, so websites won’t open. Use normal DNS until you restart the browser? Your network will then see which sites you look up.'
      : risky
      ? `“${ask.detail}” from ${ask.origin || 'this page'} can run programs on your PC. Keep it only if you trust where it came from.`
      : `${ask.origin || 'This page'} wants to ${PERMISSIONS[ask.kind] ?? 'use a restricted feature'}.`;
    $('permission-allow').textContent = update ? 'Update' : save ? 'Save' : dns ? 'Use normal DNS' : risky ? 'Keep' : 'Allow once';
    $('permission-deny').textContent = dns || save ? 'Not now' : risky ? 'Discard' : 'Block';
  }
  const { matches, active: at } = state.find;
  $('find-count').textContent = !$('find-text').value ? '' : matches > 0 ? `${at} of ${matches}` : 'No matches';
}

function render() {
  const tab = active();
  renderTabs();
  renderBars();
  if (!tab) return;
  if (tab.page !== 'web') closeFind();
  renderToolbar(tab);
  renderPage(tab);
}

// ── Messages from the browser ────────────────────────────────
function openFind() {
  $('find').hidden = false;
  $('find-text').focus();
  $('find-text').select();
}
function closeFind() {
  if ($('find').hidden) return;
  $('find').hidden = true;
  send('closeFind');
}
host.addEventListener('message', ({ data }) => {
  switch (data.type) {
    case 'state':
      if (data.active !== state.active) { state = data; closeFind(); showShield(false); showKey(false); } else state = data;
      render();
      break;
    case 'focusAddress': $('address').focus(); $('address').select(); break;
    case 'openFind': openFind(); break;
    case 'openKey': showKey(true); break;
    case 'wrongPassword': keyError(data.text); break;
    case 'suggestions': showSuggestions(data); break;
    default: pageMessage(data);
  }
});

// ── Input ────────────────────────────────────────────────────
const clicks = {
  'new-tab': () => send('newTab', { mode: ['stealth', 'tor'].includes(active()?.mode) ? active().mode : 'normal' }),
  back: () => send('back'),
  forward: () => send('forward'),
  reload: () => send(active()?.loading ? 'stop' : 'reload'),
  star: () => send('toggleBookmark'),
  key: () => showKey($('key-panel').hidden),
  'key-generate': () => { wanted = 'page'; send('generatePassword', { index: 20, allow: true }); },
  'key-manage': () => { showKey(false); send('openPage', { name: 'passwords' }); },
  shield: () => showShield($('shield-panel').hidden),
  'shield-settings': () => { showShield(false); send('openPage', { name: 'settings' }); },
  'shield-toggle': () => { send('setProtection', { text: state.protection.site, allow: !state.protection.on }); showShield(false); },
  'downloads-button': () => send('openPage', { name: 'downloads' }),
  menu: () => send('menu'),
  zoom: () => send('zoomReset'),
  'find-previous': () => send('findPrevious'),
  'find-close': closeFind,
  'crashed-reload': () => send('reload'),
  'tor-retry': () => send('restartTor'),
  'tor-settings': () => send('openPage', { name: 'settings' }),
};
for (const [id, handler] of Object.entries(clicks)) $(id).addEventListener('click', handler);
for (const b of document.querySelectorAll('[data-mode]')) b.addEventListener('click', () => send('newTab', { mode: b.dataset.mode }));

const answer = allow => () => { if (state.permission) send('answerPermission', { request: state.permission.request, allow }); };
$('permission-allow').addEventListener('click', answer(true));
$('permission-deny').addEventListener('click', answer(false));

const address = $('address');
// Suggestions come only from this PC: bookmarks and history. Nothing is sent
// to a search engine while typing.
let suggestions = [], chosen = -1, suggestTimer = 0, typed = '';
function closeSuggestions() {
  clearTimeout(suggestTimer);
  suggestions = [];
  chosen = -1;
  $('suggestions').hidden = true;
  reportLayout();
}
function showSuggestions({ text, items }) {
  if (document.activeElement !== address || text !== address.value || !editing) return;
  typed = text;
  suggestions = items;
  chosen = -1;
  $('suggestions').replaceChildren(...items.map((item, i) => {
    const row = document.createElement('div');
    row.className = 'suggestion';
    row.setAttribute('role', 'option');
    const kind = Object.assign(document.createElement('span'), { className: 'kind', textContent: item.bookmarked ? '★' : '' });
    const title = Object.assign(document.createElement('span'), { className: 'title', textContent: item.title || item.url });
    const url = Object.assign(document.createElement('span'), { className: 'url', textContent: item.url });
    row.append(kind, title, url);
    row.addEventListener('mousedown', e => e.preventDefault());  // keep the focus
    row.addEventListener('click', () => go(suggestions[i].url));
    return row;
  }));
  $('suggestions').hidden = items.length === 0;
  reportLayout();
}
function choose(step) {
  const count = suggestions.length + 1;
  chosen = (chosen + 1 + step + count) % count - 1;
  [...$('suggestions').children].forEach((row, i) => row.setAttribute('aria-selected', i === chosen));
  address.value = chosen < 0 ? typed : suggestions[chosen].url;
}
function go(text) {
  closeSuggestions();
  if (!text.trim()) return;
  editing = false;
  send('navigate', { text });
}
address.addEventListener('input', () => {
  editing = true;
  clearTimeout(suggestTimer);
  if (!address.value.trim()) return closeSuggestions();
  suggestTimer = setTimeout(() => send('suggest', { text: address.value }), 60);
});
address.addEventListener('blur', () => { address.scrollLeft = 0; closeSuggestions(); });
address.addEventListener('keydown', e => {
  if ((e.key === 'ArrowDown' || e.key === 'ArrowUp') && suggestions.length) {
    e.preventDefault();
    choose(e.key === 'ArrowDown' ? 1 : -1);
    return;
  }
  if (e.key !== 'Escape') return;
  if (suggestions.length) {
    address.value = typed;
    closeSuggestions();
    return;
  }
  editing = false;
  render();
  if (active()?.page === 'web') send('focusPage'); else address.select();
});
let pressedWhileFocused = true;
address.addEventListener('mousedown', () => { pressedWhileFocused = document.activeElement === address; });
address.addEventListener('mouseup', () => { if (!pressedWhileFocused && address.selectionStart === address.selectionEnd) address.select(); });
$('address-form').addEventListener('submit', e => {
  e.preventDefault();
  go(address.value);
});
$('search-form').addEventListener('submit', e => {
  e.preventDefault();
  if ($('search').value.trim()) send('navigate', { text: $('search').value });
});

$('find-text').addEventListener('input', () => send('find', { text: $('find-text').value }));
$('find').addEventListener('submit', e => { e.preventDefault(); send('findNext'); });
$('find').addEventListener('keydown', e => {
  if (e.key === 'Escape') { closeFind(); send('focusPage'); }
  if (e.key === 'Enter' && e.shiftKey) { e.preventDefault(); send('findPrevious'); }
});
document.addEventListener('contextmenu', e => e.preventDefault());
document.addEventListener('dragover', e => e.preventDefault());
document.addEventListener('drop', e => e.preventDefault());

// The panel covers the top of the web page, like the suggestions.
function showShield(open) {
  if ($('shield-panel').hidden === !open) return;
  $('shield-panel').hidden = !open;
  $('shield').setAttribute('aria-expanded', open);
  if (open) { closeSuggestions(); $('shield-toggle').focus(); }
  reportLayout();
}
addEventListener('blur', () => { showShield(false); showKey(false); });
document.addEventListener('pointerdown', e => { if (!e.target.closest('#shield-panel, #shield')) showShield(false); if (!e.target.closest('#key-panel, #key, #notice')) showKey(false); });
document.addEventListener('keydown', e => { if (e.key === 'Escape' && !$('shield-panel').hidden) { showShield(false); send('focusPage'); } });
document.addEventListener('keydown', e => { if (e.key === 'Escape' && !$('key-panel').hidden) { showKey(false); send('focusPage'); } });

// ── Passwords of the page in front ───────────────────────────
let wanted = '';  // who asked for a generated password
function renderKey() {
  const { state: vault, usesPassword, busy, waiting, matches, usable } = state.passwords;
  const open = vault === 'open';
  $('key-text').textContent = busy ? 'Unlocking' : {
    none: 'You have no saved passwords yet. Choose how to lock them first.',
    locked: waiting ? 'Unlock your passwords to save this one.' : 'Your passwords are locked.',
    damaged: 'The password file is damaged and can’t be opened.',
    open: matches.length ? '' : 'No saved password for this site.',
  }[vault];
  $('key-text').hidden = !$('key-text').textContent;
  $('key-unlock').hidden = vault !== 'locked' || busy;
  $('key-master').hidden = !usesPassword;
  $('key-generate').hidden = !usable;
  $('key-manage').textContent = vault === 'none' ? 'Set up' : 'All passwords';
  $('key-matches').replaceChildren(...(open ? matches : []).map(m => {
    const row = Object.assign(document.createElement('div'), { className: 'item' });
    const name = Object.assign(document.createElement('span'), { className: 'name', textContent: m.username || 'No user name' });
    const act = (label, cmd, data) => {
      const b = Object.assign(document.createElement('button'), { className: 'small outline', textContent: label });
      b.setAttribute('aria-label', `${label} ${name.textContent}`);
      b.addEventListener('click', () => { send(cmd, data); if (cmd === 'fillPassword') showKey(false); });
      return b;
    };
    row.append(name, act('Fill in', 'fillPassword', { request: m.id }), act('Copy password', 'copyPassword', { request: m.id, secret: '' }));
    return row;
  }));
  reportLayout();
}
function showKey(open) {
  if ($('key-panel').hidden === !open) return;
  $('key-panel').hidden = !open;
  $('key').setAttribute('aria-expanded', open);
  $('key-master').value = '';
  if (open) { closeSuggestions(); showShield(false); renderKey(); ($('key-unlock').hidden || $('key-master').hidden ? $('key-panel').querySelector('button:not([hidden])') : $('key-master'))?.focus(); }
  reportLayout();
}
function keyError(text) {
  if ($('key-panel').hidden) return showNotice(text);
  $('key-text').textContent = text;
  $('key-text').hidden = false;
  $('key-master').focus();
  reportLayout();
}
$('key-unlock').addEventListener('submit', e => { e.preventDefault(); send('unlockVault', { secret: $('key-master').value }); $('key-master').value = ''; });

// The browser places web pages below the toolbar, so it needs its height.
function reportLayout() {
  const overlay = Math.max(...['suggestions', 'shield-panel', 'key-panel', 'notice'].map(id => $(id).hidden ? 0 : Math.ceil($(id).getBoundingClientRect().height)));
  send('layout', { height: Math.ceil($('chrome').getBoundingClientRect().height), overlay });
}
new ResizeObserver(reportLayout).observe($('chrome'));

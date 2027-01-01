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
};
const RELOAD_ICON = $('reload-path').getAttribute('d');
const STOP_ICON = 'm4 4 8 8M12 4l-8 8';

let state = { tabs: [], active: 0, permission: null, find: { matches: 0, active: 0 } };
let editing = false;      // the user changed the address text
let shownTab = 0;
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
    const title = tab.title || (tab.page === 'newtab' ? MODES[tab.mode][0] : tab.url) || 'Loading';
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
  const shown = tab.page === 'newtab' ? '' : tab.url;
  if (!editing && address.value !== shown) address.value = shown;
  if (document.activeElement !== address) address.scrollLeft = 0;  // keep the site name visible

  $('back').disabled = !tab.canGoBack;
  $('forward').disabled = !tab.canGoForward;
  $('reload').disabled = tab.page === 'newtab';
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
  $('mode').textContent = tab.mode === 'stealth' ? 'Stealth' : 'Isolated';
  $('zoom').hidden = tab.zoom === 100;
  $('zoom').textContent = `${tab.zoom}%`;
}

function renderPage(tab) {
  const wasHidden = $('newtab').hidden;
  $('newtab').hidden = tab.page !== 'newtab';
  $('crashed').hidden = tab.page !== 'crashed';
  $('newtab-title').textContent = MODES[tab.mode][0];
  $('newtab-text').textContent = MODES[tab.mode][1];
  if (wasHidden) $('search').value = '';
}

function renderBars() {
  const ask = state.permission;
  $('permission').hidden = !ask;
  if (ask) $('permission-text').textContent = `${ask.origin || 'This page'} wants to ${PERMISSIONS[ask.kind] ?? 'use a restricted feature'}.`;
  const { matches, active: at } = state.find;
  $('find-count').textContent = !$('find-text').value ? '' : matches > 0 ? `${at} of ${matches}` : 'No matches';
}

function render() {
  const tab = active();
  renderTabs();
  renderBars();
  if (!tab) return;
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
      if (data.active !== state.active) { state = data; closeFind(); } else state = data;
      render();
      break;
    case 'focusAddress': $('address').focus(); $('address').select(); break;
    case 'openFind': openFind(); break;
  }
});

// ── Input ────────────────────────────────────────────────────
const clicks = {
  'new-tab': () => send('newTab', { mode: active()?.mode === 'stealth' ? 'stealth' : 'normal' }),
  back: () => send('back'),
  forward: () => send('forward'),
  reload: () => send(active()?.loading ? 'stop' : 'reload'),
  menu: () => send('menu'),
  zoom: () => send('zoomReset'),
  'find-previous': () => send('findPrevious'),
  'find-close': closeFind,
  'crashed-reload': () => send('reload'),
};
for (const [id, handler] of Object.entries(clicks)) $(id).addEventListener('click', handler);
for (const b of document.querySelectorAll('[data-mode]')) b.addEventListener('click', () => send('newTab', { mode: b.dataset.mode }));

const answer = allow => () => { if (state.permission) send('answerPermission', { request: state.permission.request, allow }); };
$('permission-allow').addEventListener('click', answer(true));
$('permission-deny').addEventListener('click', answer(false));

const address = $('address');
address.addEventListener('input', () => { editing = true; });
address.addEventListener('blur', () => { address.scrollLeft = 0; });
address.addEventListener('keydown', e => {
  if (e.key !== 'Escape') return;
  editing = false;
  render();
  if (active()?.page === 'web') send('focusPage'); else address.select();
});
let pressedWhileFocused = true;
address.addEventListener('mousedown', () => { pressedWhileFocused = document.activeElement === address; });
address.addEventListener('mouseup', () => { if (!pressedWhileFocused && address.selectionStart === address.selectionEnd) address.select(); });
$('address-form').addEventListener('submit', e => {
  e.preventDefault();
  if (!address.value.trim()) return;
  editing = false;
  send('navigate', { text: address.value });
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

// The browser places web pages below the toolbar, so it needs its height.
new ResizeObserver(() => send('layout', { height: Math.ceil($('chrome').getBoundingClientRect().height) })).observe($('chrome'));
addEventListener('resize', render);
send('ready');

'use strict';
// The built-in pages: history, bookmarks, downloads and settings. Shares the
// helpers of ui.js. All website text is inserted as text, never as HTML.

const el = (tag, className, text) => Object.assign(document.createElement(tag), { className: className ?? '', textContent: text ?? '' });
const button = (label, className, onClick, name) => {
  const b = el('button', className, label);
  if (name) b.setAttribute('aria-label', `${label} ${name}`);
  b.addEventListener('click', onClick);
  return b;
};
const MAX_ROWS = 1000;
let allBookmarks = [], lastDay = '', historyCount = 0;

function loadPage(tab) {
  switch (tab.page) {
    case 'newtab': if (tab.mode === 'normal') send('loadBookmarks', { index: 8 }); else $('newtab-bookmarks').hidden = true; break;
    case 'history': $('history-search').value = ''; loadHistory(); break;
    case 'bookmarks': send('loadBookmarks', { index: 50000 }); break;
    case 'downloads': send('loadDownloads'); break;
    case 'settings': send('loadSettings'); break;
    case 'passwords': send('loadPasswords'); break;
  }
}

// Left click opens here, middle or Ctrl+click in a new tab behind this one.
function link(item) {
  const b = el('button', 'link');
  b.title = item.url;
  b.append(el('span', '', item.title || item.url), el('span', 'url', item.url));
  b.addEventListener('click', e => e.ctrlKey ? send('openUrl', { text: item.url, background: true }) : send('navigate', { text: item.url }));
  b.addEventListener('auxclick', e => { if (e.button === 1) send('openUrl', { text: item.url, background: true }); });
  b.addEventListener('mousedown', e => { if (e.button === 1) e.preventDefault(); });
  return b;
}

// ── History ──────────────────────────────────────────────────
const loadHistory = (index = 0) => send('loadHistory', { text: $('history-search').value, index });
const dayName = date => {
  const days = Math.round((new Date().setHours(0, 0, 0, 0) - new Date(date).setHours(0, 0, 0, 0)) / 864e5);
  return days === 0 ? 'Today' : days === 1 ? 'Yesterday' : date.toLocaleDateString(undefined, { weekday: 'long', day: 'numeric', month: 'long', year: 'numeric' });
};
function showHistory({ query, offset, items, more }) {
  if (query !== $('history-search').value) return;  // an older search
  const list = $('history-list');
  if (offset === 0) { list.replaceChildren(); lastDay = ''; historyCount = 0; }
  historyCount += items.length;
  for (const item of items) {
    const date = new Date(item.time * 1000);
    const day = dayName(date);
    if (day !== lastDay) { list.append(el('h2', '', day)); lastDay = day; }
    const row = el('div', 'item');
    row.append(el('span', 'time', date.toLocaleTimeString(undefined, { hour: '2-digit', minute: '2-digit' })), link(item),
      button('Remove', 'small', () => { send('removeHistory', { text: item.url }); row.remove(); historyCount--; }, item.title || item.url));
    list.append(row);
  }
  if (!list.children.length) list.append(el('p', 'empty', query ? 'Nothing in your history matches.' : 'Pages you visit in Normal tabs appear here.'));
  $('history-more').hidden = !more;
}
let searchTimer = 0;
$('history-search').addEventListener('input', () => { clearTimeout(searchTimer); searchTimer = setTimeout(loadHistory, 120); });
$('history-more').addEventListener('click', () => loadHistory(historyCount));
$('history-clear').addEventListener('click', () => send('openPage', { name: 'settings' }));

// ── Bookmarks ────────────────────────────────────────────────
function bookmarkRow(item) {
  const row = el('div', 'item');
  const show = () => row.replaceChildren(link(item), button('Edit', 'small', edit, item.title), button('Remove', 'small', () => send('removeBookmark', { request: item.id }), item.title));
  const edit = () => {
    const form = el('form');
    const title = Object.assign(el('input'), { type: 'text', value: item.title, maxLength: 200, required: true });
    const folder = Object.assign(el('input'), { type: 'text', value: item.folder, maxLength: 500, placeholder: 'Folder (optional)' });
    title.setAttribute('aria-label', 'Name');
    folder.setAttribute('aria-label', 'Folder');
    const save = el('button', 'small outline', 'Save');
    const cancel = Object.assign(button('Cancel', 'small', show), { type: 'button' });
    form.append(title, folder, save, cancel);
    form.addEventListener('submit', e => {
      e.preventDefault();
      if (title.value.trim()) send('editBookmark', { request: item.id, text: title.value.trim(), name: folder.value.trim() });
    });
    form.addEventListener('keydown', e => { if (e.key === 'Escape') show(); });
    row.replaceChildren(form);
    title.focus();
  };
  show();
  return row;
}
function showBookmarks() {
  const words = $('bookmarks-search').value.toLowerCase().split(/\s+/).filter(Boolean);
  const found = allBookmarks.filter(b => { const text = `${b.title} ${b.url} ${b.folder}`.toLowerCase(); return words.every(w => text.includes(w)); });
  const rows = [];
  let folder = '';
  for (const item of found.slice(0, MAX_ROWS)) {
    if (item.folder !== folder) { folder = item.folder; rows.push(el('h2', '', folder)); }
    rows.push(bookmarkRow(item));
  }
  if (found.length > MAX_ROWS) rows.push(el('p', 'hint', `Showing the first ${MAX_ROWS} of ${found.length}. Search to find the others.`));
  if (!found.length) rows.push(el('p', 'empty', words.length ? 'No bookmarks match.' : 'Press Ctrl+D on a page to bookmark it, or import bookmarks from another browser.'));
  $('bookmarks-list').replaceChildren(...rows);
}
function showTiles(items) {
  $('newtab-bookmarks').hidden = !items.length;
  $('newtab-bookmarks').replaceChildren(...items.slice(0, 8).map(item => {
    const b = el('button');
    b.title = item.url;
    b.append(el('strong', '', item.title), el('span', '', item.url.replace(/^https?:\/\/(www\.)?/, '').split('/')[0]));
    b.addEventListener('click', e => e.ctrlKey ? send('openUrl', { text: item.url, background: true }) : send('navigate', { text: item.url }));
    return b;
  }));
}
$('bookmarks-search').addEventListener('input', showBookmarks);
$('bookmarks-import').addEventListener('click', () => send('importBookmarks'));
$('bookmarks-export').addEventListener('click', () => send('exportBookmarks'));

// ── Downloads ────────────────────────────────────────────────
function size(bytes) {
  const units = ['B', 'KB', 'MB', 'GB', 'TB'];
  let i = 0;
  while (bytes >= 1000 && i < units.length - 1) { bytes /= 1024; i++; }
  return `${i && bytes < 10 ? bytes.toFixed(1) : Math.round(bytes)} ${units[i]}`;
}
const downloadRows = new Map();
function showDownloads(items) {
  const list = $('downloads-list');
  list.querySelector('.empty')?.remove();
  const gone = new Set(downloadRows.keys());
  items.forEach((d, i) => {
    gone.delete(d.id);
    let row = downloadRows.get(d.id);
    if (!row) {
      const info = el('div', 'info');
      info.append(el('div', 'name'), el('div', 'status'), Object.assign(el('progress'), { max: 100 }));
      const box = el('div', 'item download');
      const actions = el('div');
      box.append(info, actions);
      row = { box, actions, state: '' };
      downloadRows.set(d.id, row);
    }
    if (list.children[i] !== row.box) list.insertBefore(row.box, list.children[i] ?? null);
    const [name, status, progress] = row.box.firstChild.children;
    const running = d.state === 'active' || d.state === 'paused';
    const amount = d.total > 0 ? `${size(d.received)} of ${size(d.total)}` : size(d.received);
    const text = { active: amount, paused: `Paused, ${amount}`, done: size(d.received), cancelled: 'Cancelled', failed: 'Failed' }[d.state];
    name.textContent = d.name;
    status.textContent = [text, d.from, d.mode === 'normal' ? '' : 'Private tab'].filter(Boolean).join(' · ');
    progress.hidden = !running;
    if (d.total > 0) progress.value = Math.min(100, d.received / d.total * 100); else progress.removeAttribute('value');
    // Rebuilt only when the state changes, so a click never misses.
    if (row.state !== d.state) {
      row.state = d.state;
      const act = (label, action) => button(label, 'small', () => send('downloadAction', { request: d.id, name: action }), d.name);
      row.actions.replaceChildren(...{
        active: [act('Pause', 'pause'), act('Cancel', 'cancel')],
        paused: [act('Resume', 'resume'), act('Cancel', 'cancel')],
        done: [act('Open', 'open'), act('Show in folder', 'show'), act('Remove from list', 'remove')],
      }[d.state] ?? [act('Remove from list', 'remove')]);
    }
  });
  for (const id of gone) { downloadRows.get(id).box.remove(); downloadRows.delete(id); }
  if (!items.length) list.append(el('p', 'empty', 'Files you download appear here.'));
  $('downloads-clear').disabled = !items.some(d => d.state !== 'active' && d.state !== 'paused');
}
$('downloads-clear').addEventListener('click', () => send('clearDownloads'));

// ── Passwords ────────────────────────────────────────────────
let allPasswords = [], editingId = -1, changingLock = false;  // id 0 adds a new one
function vaultChanged() {
  if (state.passwords.state !== 'open') { allPasswords = []; editingId = -1; changingLock = false; $('edit-secret').value = ''; }
  showPasswords();
}
function showPasswords() {
  const { state: vault, usesPassword, busy } = state.passwords;
  const open = vault === 'open', setup = vault === 'none' || (open && changingLock);
  $('passwords-text').textContent = busy ? 'One moment' : {
    none: 'Saved passwords are encrypted on this PC and never sent anywhere. Choose how to lock them.',
    locked: 'Your passwords are locked.', damaged: 'The password file is damaged and can’t be opened. You can delete it and start again.', open: '',
  }[vault];
  $('passwords-text').hidden = !$('passwords-text').textContent;
  $('passwords-setup').hidden = !setup || busy;
  $('setup-cancel').hidden = vault === 'none';
  $('passwords-unlock').hidden = vault !== 'locked' || busy;
  $('passwords-master').hidden = !usesPassword;
  $('password-edit').hidden = !open || editingId < 0;
  for (const id of ['passwords-search', 'passwords-add', 'passwords-lock', 'passwords-list', 'change-row']) $(id).hidden = !open || setup;
  $('delete-row').hidden = vault === 'none';
  $('lock-kind').textContent = usesPassword ? 'With your master password.' : 'With your Windows account.';
  const words = $('passwords-search').value.toLowerCase().split(/\s+/).filter(Boolean);
  const found = allPasswords.filter(p => words.every(w => `${p.origin} ${p.username}`.toLowerCase().includes(w))).sort((a, b) => a.origin.replace(/^\w+:\/\/(www\.)?/, '').localeCompare(b.origin.replace(/^\w+:\/\/(www\.)?/, '')));
  const rows = found.slice(0, MAX_ROWS).map(p => {
    const row = el('div', 'item');
    const label = `${p.username || 'no user name'} on ${p.origin}`;
    const info = el('div', 'login');
    info.append(el('span', '', p.origin.replace('https://', '')), el('span', 'url', p.username || 'No user name'));
    const secret = el('code');
    secret.dataset.id = p.id;
    secret.hidden = true;
    row.append(info, secret,
      button('Show', 'small', e => { if (secret.hidden) send('showPassword', { request: p.id }); else { secret.hidden = true; secret.textContent = ''; } e.target.textContent = secret.hidden && e.target.textContent === 'Hide' ? 'Show' : 'Hide'; }, label),
      button('Copy', 'small', () => send('copyPassword', { request: p.id, secret: '' }), label), button('Edit', 'small', () => editPassword(p), label), button('Remove', 'small', () => send('removePassword', { request: p.id }), label));
    return row;
  });
  if (found.length > MAX_ROWS) rows.push(el('p', 'hint', `Showing the first ${MAX_ROWS} of ${found.length}. Search to find the others.`));
  if (!found.length) rows.push(el('p', 'empty', words.length ? 'No passwords match.' : 'Sign in to a website and the browser offers to save the password.'));
  $('passwords-list').replaceChildren(...rows);
}
function showSecret({ id, text }) {
  const box = $('passwords-list').querySelector(`code[data-id="${id}"]`);
  if (box) { box.textContent = text; box.hidden = false; }
}
function useGenerated(text) {
  if (!text) return showNotice('No password could be generated.');
  if (wanted === 'page') { send('fillNewPassword', { secret: text }); showKey(false); }
  else { $('edit-secret').value = text; $('edit-secret').type = 'text'; }
  wanted = '';
}
function editPassword(p) {
  editingId = p.id;
  $('edit-site').value = p.origin;
  $('edit-name').value = p.username;
  $('edit-secret').value = '';
  $('edit-secret').type = 'password';
  $('edit-secret').required = !p.id;
  $('edit-secret').placeholder = p.id ? 'Leave empty to keep it' : '';
  showPasswords();
  $('edit-site').focus();
}
function closeEdit() { editingId = -1; $('edit-secret').value = ''; showPasswords(); }
$('passwords-search').addEventListener('input', showPasswords);
$('passwords-add').addEventListener('click', () => editPassword({ id: 0, origin: '', username: '' }));
$('passwords-lock').addEventListener('click', () => send('lockVault'));
$('passwords-delete').addEventListener('click', () => send('deleteVault'));
$('passwords-unlock').addEventListener('submit', e => { e.preventDefault(); send('unlockVault', { secret: $('passwords-master').value }); $('passwords-master').value = ''; });
$('lock-change').addEventListener('click', () => { changingLock = true; showPasswords(); });
const closeSetup = () => { changingLock = false; $('setup-first').value = $('setup-second').value = ''; showPasswords(); };
$('setup-cancel').addEventListener('click', closeSetup);
for (const r of document.querySelectorAll('[name=lock]')) r.addEventListener('change', () => { $('setup-fields').hidden = r.value !== 'password'; });
$('passwords-setup').addEventListener('submit', e => {
  e.preventDefault();
  let secret = '';
  if (document.querySelector('[name=lock]:checked').value === 'password') {
    secret = $('setup-first').value;
    if (secret.length < 10) return showNotice('Use at least 10 characters. Four or more random words work well.');
    if (secret !== $('setup-second').value) return showNotice('The two passwords are not the same.');
  }
  send('setVaultLock', { secret });
  closeSetup();
});
$('edit-generate').addEventListener('click', () => { wanted = 'edit'; send('generatePassword', { index: 20, allow: true }); });
$('edit-cancel').addEventListener('click', closeEdit);
$('password-edit').addEventListener('submit', e => {
  e.preventDefault();
  const site = $('edit-site').value.trim();
  send('savePassword', { request: editingId, text: site.includes('://') ? site : `https://${site}`, name: $('edit-name').value.trim(), secret: $('edit-secret').value });
  closeEdit();
});

// ── Settings ─────────────────────────────────────────────────
const DNS_STATUS = {
  encrypted: 'On. Your network can’t read or change the names you look up, but it can usually still tell which sites you connect to.',
  system: 'Off. Your network sees every site name you look up.',
  restart: 'Restart the browser to turn this on.',
  proxy: 'Not used, because Windows is set to use a proxy.',
  fallback: 'Could not be reached. Using normal DNS until you restart.',
};
function showSettings({ engines, values, version, privacy }) {
  $('lists-status').textContent = `${privacy.rules.toLocaleString()} rules, ` + (privacy.listsUpdated ? `updated ${new Date(privacy.listsUpdated * 1000).toLocaleDateString()}` : 'as included with the browser');
  $('lists-update').disabled = privacy.updating;
  $('lists-update').textContent = privacy.updating ? 'Updating' : 'Update now';
  $('dns-status').textContent = DNS_STATUS[privacy.dns] ?? '';
  document.querySelector('[data-setting=search]').replaceChildren(...engines.map(e => Object.assign(el('option', '', e.name), { value: e.id })));
  for (const input of document.querySelectorAll('[data-setting]')) {
    const value = values[input.dataset.setting];
    if (input.type === 'checkbox') input.checked = value; else input.value = value;
  }
  $('bridge-form').hidden = values.torBridge !== 'custom';
  if (document.activeElement !== $('bridge-lines')) $('bridge-lines').value = values.torBridgeLines;
  $('version').textContent = version;
}
for (const input of document.querySelectorAll('[data-setting]'))
  input.addEventListener('change', () => send('setSetting', { name: input.dataset.setting, text: String(input.type === 'checkbox' ? input.checked : input.value) }));
$('bridge-form').addEventListener('submit', e => { e.preventDefault(); send('setSetting', { name: 'torBridgeLines', text: $('bridge-lines').value.trim() }); });
$('lists-update').addEventListener('click', () => send('updateLists'));
$('clear-run').addEventListener('click', () => {
  const picked = { history: $('clear-history').checked, downloads: $('clear-downloads').checked, siteData: $('clear-site-data').checked, cache: $('clear-cache').checked };
  if (!Object.values(picked).some(Boolean)) return showNotice('Choose what to clear first.');
  $('clear-run').disabled = true;
  send('clearData', { hours: Number($('clear-hours').value), ...picked });
});

// ── Messages ─────────────────────────────────────────────────
let noticeTimer = 0;
function showNotice(text) {
  $('notice').textContent = text;
  $('notice').hidden = false;
  reportLayout();
  clearTimeout(noticeTimer);
  noticeTimer = setTimeout(() => { $('notice').hidden = true; reportLayout(); }, 5000);
}
function pageMessage(data) {
  const tab = active();
  switch (data.type) {
    case 'history': showHistory(data); break;
    case 'bookmarks':
      if (tab?.page === 'newtab' && tab.mode === 'normal') showTiles(data.items);
      if (tab?.page === 'bookmarks') { allBookmarks = data.items; showBookmarks(); }
      break;
    case 'downloads': showDownloads(data.items); break;
    case 'settings': showSettings(data); break;
    case 'passwords': allPasswords = data.items; showPasswords(); break;
    case 'password': showSecret(data); break;
    case 'generated': useGenerated(data.text); break;
    case 'notice': $('clear-run').disabled = false; showNotice(data.text); break;
    case 'changed': if (tab?.page === data.what) { if (data.what === 'history') loadHistory(); else loadPage(tab); } break;
  }
}

addEventListener('resize', render);
send('ready');

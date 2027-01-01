// Finds sign-in forms. Runs in a world of its own that the page can't see or
// change, in the top page only. `report` is given to the watcher by the browser.
function (action, origin, username, password) {
  'use strict';
  if (location.origin !== origin) return 'moved';
  const known = globalThis.ghostKnown ??= new Set();  // password fields, even while shown as text
  const all = (selector, root = document, out = []) => {
    for (const e of root.querySelectorAll('*')) {
      if (e.matches(selector)) out.push(e);
      if (e.shadowRoot) all(selector, e.shadowRoot, out);
    }
    return out;
  };
  const visible = e => {
    const r = e.getBoundingClientRect();
    return e.isConnected && r.width > 8 && r.height > 8 && e.checkVisibility({ opacityProperty: true, visibilityProperty: true });
  };
  const passwords = () => all('input').filter(e => (e.type === 'password' || known.has(e)) && visible(e));
  const isName = e => ['text', 'email', 'tel'].includes(e.type) && !known.has(e);
  const hint = (e, word) => e.autocomplete.split(' ').includes(word);
  const nameFor = field => {
    const names = all('input').filter(e => isName(e) && e.form === field.form && visible(e));
    const before = names.filter(e => e.compareDocumentPosition(field) & Node.DOCUMENT_POSITION_FOLLOWING);
    return names.find(e => hint(e, 'username')) ?? before.at(-1);
  };
  const put = (e, value) => {
    e.focus();
    e.value = value;
    e.dispatchEvent(new InputEvent('input', { bubbles: true, composed: true, inputType: 'insertReplacementText', data: value }));
    e.dispatchEvent(new Event('change', { bubbles: true }));
  };
  const editable = e => !e.disabled && !e.readOnly;

  if (action === 'fill') {
    const fields = passwords().filter(editable);
    const field = fields.find(e => e === document.activeElement) ?? fields.find(e => !hint(e, 'new-password')) ?? fields[0];
    if (field) {
      const name = nameFor(field);
      if (name && username && editable(name)) put(name, username);
      known.add(field);
      put(field, password);
      return 'filled';
    }
    // Some sites ask for the user name first, on a page of its own.
    const names = all('input').filter(e => isName(e) && visible(e) && editable(e));
    const name = names.find(e => hint(e, 'username')) ?? names.find(e => e.type === 'email' || hint(e, 'email') || /user|login|email/i.test(`${e.name} ${e.id}`));
    if (!name || !username) return 'none';
    put(name, username);
    return 'username';
  }

  if (action === 'new') {
    const fields = passwords().filter(editable);
    const marked = fields.filter(e => hint(e, 'new-password'));
    const targets = marked.length ? marked : fields.filter(e => !e.value);
    for (const e of targets) { known.add(e); put(e, password); }
    globalThis.ghostTouched = targets.length > 0;
    return targets.length ? 'filled' : 'none';
  }

  // action === 'watch'
  if (globalThis.ghostWatching) return 'watching';
  globalThis.ghostWatching = true;
  const report = globalThis.ghostLogin;
  let last = '', timer = 0;
  const attempt = () => {
    if (!globalThis.ghostTouched) return;
    const fields = passwords().filter(e => e.value);
    if (!fields.length) return;
    // When a password is being changed, the new one comes last.
    const field = fields.find(e => hint(e, 'new-password')) ?? fields.at(-1);
    const text = JSON.stringify({ step: 'attempt', origin: location.origin, username: nameFor(field)?.value ?? '', password: field.value });
    if (text !== last) report(last = text);
    // Signed in without loading a new page: the form goes away.
    clearInterval(timer);
    let checks = 0;
    timer = setInterval(() => {
      const gone = !visible(field);
      if (gone) { report(JSON.stringify({ step: 'done' })); globalThis.ghostTouched = false; last = ''; }
      if (gone || ++checks > 60) clearInterval(timer);
    }, 250);
  };
  // Only what a person did counts, not what the page's own code pretends.
  const target = e => e.composedPath()[0];
  addEventListener('input', e => {
    const field = target(e);
    if (e.isTrusted && field instanceof HTMLInputElement && (field.type === 'password' || known.has(field))) { known.add(field); globalThis.ghostTouched = true; }
  }, true);
  addEventListener('submit', attempt, true);
  addEventListener('keydown', e => { if (e.isTrusted && e.key === 'Enter' && target(e) instanceof HTMLInputElement) attempt(); }, true);
  addEventListener('click', e => { if (e.isTrusted && e.composedPath().some(x => x instanceof Element && x.matches('button, input[type=submit], input[type=button], input[type=image], [role=button], a'))) attempt(); }, true);
  return 'watching';
}

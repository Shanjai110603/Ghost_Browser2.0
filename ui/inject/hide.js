// Runs in the page once its document exists. Hides ad boxes with a style sheet
// that is not part of the page's own HTML. The browser appends ("css").
(function (css) {
  'use strict';
  const sheet = new CSSStyleSheet();
  sheet.replaceSync(css);
  document.adoptedStyleSheets = [...document.adoptedStyleSheets, sheet];
})

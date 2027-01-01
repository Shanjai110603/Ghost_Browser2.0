// Runs in every page and frame before the page's own code. Makes the readings
// that fingerprinting scripts collect differ from site to site, while staying
// the same within one site for as long as the browser runs.
//
// Only copies handed to the page are changed, never the page's own canvas or
// the sound it plays. Nothing is added to the page's global scope.
//
// The browser appends ("secret key", ["sites", "where", "this", "is", "off"]).
(function (key, off) {
  'use strict';
  const { apply, get, getPrototypeOf, getOwnPropertyDescriptor, defineProperty } = Reflect;
  const call = Function.prototype.call;
  const bind = fn => call.bind(fn);
  const has = bind(WeakSet.prototype.has), add = bind(WeakSet.prototype.add);
  const mapGet = bind(WeakMap.prototype.get), mapSet = bind(WeakMap.prototype.set);
  const charCode = bind(String.prototype.charCodeAt), endsWith = bind(String.prototype.endsWith);
  const then = bind(Promise.prototype.then);

  // The site in the address bar, also when this is a frame inside it.
  const parents = location.ancestorOrigins;
  let site = location.host;
  if (parents && parents.length) { try { site = new URL(parents[parents.length - 1]).host; } catch { /* opaque origin */ } }
  const name = site.split(':')[0];
  for (let i = 0; i < off.length; i++) if (name === off[i] || endsWith(name, '.' + off[i])) return;

  let a = 0x9E3779B9, b = 0x243F6A88;
  const text = key + '|' + name;
  for (let i = 0; i < text.length; i++) {
    a = Math.imul(a ^ charCode(text, i), 0x85EBCA6B); a ^= a >>> 13;
    b = Math.imul(b + charCode(text, i) + a, 0xC2B2AE35); b ^= b >>> 16;
  }
  const seedA = a | 1, seedB = b | 0;

  // ── Replacing functions without leaving traces ──────────────
  const originals = new WeakMap();
  function wrap(native, handler) {
    const proxy = new Proxy(native, { apply: (target, self, args) => handler(target, self, args) });
    mapSet(originals, proxy, native);
    return proxy;
  }
  function hook(owner, property, handler) {
    const d = owner && getOwnPropertyDescriptor(owner, property);
    if (!d || !d.configurable) return;
    const field = d.value ? 'value' : 'get';
    d[field] = wrap(d[field], handler);
    defineProperty(owner, property, d);
  }
  hook(Function.prototype, 'toString', (native, self, args) => apply(native, mapGet(originals, self) ?? self, args));
  const proto = type => typeof globalThis[type] === 'function' ? globalThis[type].prototype : undefined;

  // ── Canvas ──────────────────────────────────────────────────
  // Changes only the lowest bit of a colour, and always in the same way for
  // the same colour. Flat areas stay flat, reading twice gives the same
  // answer, and writing a reading back changes nothing more. Pure black, white
  // and transparent are left alone.
  function blur(data) {
    let last = -1, flip = 0;
    for (let i = 0; i < data.length; i += 4) {
      if (data[i + 3] === 0) continue;
      const r = data[i] >> 1, g = data[i + 1] >> 1, b = data[i + 2] >> 1;
      const colour = r << 14 | g << 7 | b;
      if (colour !== last) {
        last = colour;
        flip = Math.imul(colour ^ seedB, seedA);
        flip = Math.imul(flip ^ flip >>> 15, 0x2C1B3C6D);
        flip ^= flip >>> 13;
      }
      if (r !== 0 && r !== 127) data[i] = r << 1 | (flip & 1);
      if (g !== 0 && g !== 127) data[i + 1] = g << 1 | (flip >> 1 & 1);
      if (b !== 0 && b !== 127) data[i + 2] = b << 1 | (flip >> 2 & 1);
    }
  }
  const context2d = proto('CanvasRenderingContext2D'), offscreen2d = proto('OffscreenCanvasRenderingContext2D');
  const readPixels2d = context2d && bind(context2d.getImageData), writePixels2d = context2d && bind(context2d.putImageData), draw = context2d && bind(context2d.drawImage);
  const canvasContext = proto('HTMLCanvasElement') && bind(HTMLCanvasElement.prototype.getContext);
  const create = bind(Document.prototype.createElement);
  const is8bit = image => image.data instanceof Uint8ClampedArray;

  for (const p of [context2d, offscreen2d])
    hook(p, 'getImageData', (native, self, args) => {
      const image = apply(native, self, args);
      if (is8bit(image)) blur(image.data);
      return image;
    });

  // A changed copy of a canvas, or null to use the original.
  const Canvas = globalThis.HTMLCanvasElement, Offscreen = globalThis.OffscreenCanvas;
  function copyOf(canvas) {
    try {
      const { width, height } = canvas;
      if (!width || !height) return null;
      const copy = create(document, 'canvas');
      copy.width = width;
      copy.height = height;
      const context = canvasContext(copy, '2d', { willReadFrequently: true });
      draw(context, canvas, 0, 0);
      const image = readPixels2d(context, 0, 0, width, height);
      blur(image.data);
      writePixels2d(context, image, 0, 0);
      return copy;
    } catch { return null; }  // such as a canvas with another site's image: the original then refuses too
  }
  for (const method of ['toDataURL', 'toBlob'])
    hook(proto('HTMLCanvasElement'), method, (native, self, args) => apply(native, (self instanceof Canvas && copyOf(self)) || self, args));
  const toBlob = Canvas && bind(Canvas.prototype.toBlob);
  hook(proto('OffscreenCanvas'), 'convertToBlob', (native, self, args) => {
    const copy = self instanceof Offscreen && copyOf(self);
    if (!copy) return apply(native, self, args);
    const options = args[0] ?? {};
    return new Promise((resolve, reject) => toBlob(copy, blob => blob ? resolve(blob) : reject(new DOMException('Encoding failed', 'EncodingError')), options.type, options.quality));
  });

  // ── WebGL ───────────────────────────────────────────────────
  // The graphics card's name is withheld, as if the browser didn't offer it.
  // An invented name would contradict the card's other properties.
  for (const p of [proto('WebGLRenderingContext'), proto('WebGL2RenderingContext')]) {
    hook(p, 'getExtension', (native, self, args) => String(args[0]).toLowerCase() === 'webgl_debug_renderer_info' ? null : apply(native, self, args));
    hook(p, 'getSupportedExtensions', (native, self, args) => {
      const list = apply(native, self, args);
      return list && list.filter(x => x !== 'WEBGL_debug_renderer_info');
    });
    hook(p, 'getParameter', (native, self, args) => args[0] === 0x9245 || args[0] === 0x9246 ? null : apply(native, self, args));
    hook(p, 'readPixels', (native, self, args) => {
      const result = apply(native, self, args);
      const pixels = args[6];
      // RGBA with one byte per channel; other formats are rare and left alone.
      if (args[4] === 0x1908 && args[5] === 0x1401 && (pixels instanceof Uint8Array || pixels instanceof Uint8ClampedArray)) {
        const start = (args[7] ?? 0) * pixels.BYTES_PER_ELEMENT;
        blur(pixels.subarray(start, start + Math.abs(args[2] * args[3] * 4)));
      }
      return result;
    });
  }

  // ── Audio ───────────────────────────────────────────────────
  // Fingerprinting renders a sound silently and reads the numbers. Those get a
  // tiny site-specific change in volume, far below what anyone can hear. Sound
  // the page plays is untouched.
  const gain = 1 + ((seedB >>> 8) % 2000 + 1) * 1e-7;
  const changed = new WeakSet();
  const channel = proto('AudioBuffer') && bind(AudioBuffer.prototype.getChannelData);
  function adjust(buffer) {
    if (!buffer || has(changed, buffer)) return buffer;
    add(changed, buffer);
    for (let c = 0; c < buffer.numberOfChannels; c++) {
      const data = channel(buffer, c);
      for (let i = 0; i < data.length; i++) data[i] *= gain;
    }
    return buffer;
  }
  hook(proto('OfflineAudioContext'), 'startRendering', (native, self, args) => then(apply(native, self, args), adjust));
  hook(proto('OfflineAudioCompletionEvent'), 'renderedBuffer', (native, self, args) => adjust(apply(native, self, args)));
  for (const method of ['getFloatFrequencyData', 'getFloatTimeDomainData'])
    hook(proto('AnalyserNode'), method, (native, self, args) => {
      apply(native, self, args);
      const data = args[0];
      for (let i = 0; i < data.length; i++) data[i] *= gain;
    });

  // ── Battery ─────────────────────────────────────────────────
  // Charge level and timing can link visits. Firefox and Safari don't have it.
  if (globalThis.Navigator) delete Navigator.prototype.getBattery;
})

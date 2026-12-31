// What can be worked out from the text alone, without VS Code or the compiler.
'use strict';
const path = require('path');

/** The line with the inside of strings and the comment blanked out. The outer quotes stay. */
function bare(line) {
  let out = '', i = 0;
  // One entry per string we are in; its value counts braces of the open `{...}`.
  const open = [];
  while (i < line.length) {
    const c = line[i], text = open.length && open[open.length - 1] === 0;
    if (text) {
      if (c === '\\') { out += '  '; i += 2; continue; }
      if ((c === '{' || c === '}') && line[i + 1] === c) { out += '  '; i += 2; continue; }
      if (c === '"') open.pop();
      else if (c === '{') open[open.length - 1] = 1;
      out += open.length ? ' ' : '"';
    } else {
      if (c === '#') return out;
      if (c === '"') { out += open.length ? ' ' : '"'; open.push(0); }
      else if (open.length && (c === '{' || c === '}')) {
        open[open.length - 1] += c === '{' ? 1 : -1;
        out += ' ';
      } else out += open.length ? ' ' : c;
    }
    i++;
  }
  return out;
}

/** Functions, views, styles, types and tests, with the lines they span. */
function symbols(text) {
  const found = [], lines = text.split(/\r?\n/);
  let depth = 0, now = null, doc = [];
  lines.forEach((line, n) => {
    const code = bare(line);
    if (depth === 0) {
      const m = /^\s*(extern\s+fn|fn|view|style|struct|enum)\s+([A-Za-z_]\w*)/.exec(code) || /^\s*(test)\s+"([^"]*)"/.exec(line);
      if (m) {
        now = { kind: m[1].startsWith('extern') ? 'fn' : m[1], name: m[2], line: n, column: line.indexOf(m[2]), end: n, fields: [], doc: doc.join('\n') };
        now.head = line.trim().replace(/\s*\{\s*(#.*)?$/, '').replace(/\s*\{.*\}\s*$/, '');
        const inside = /\{(.*)\}/.exec(code);
        if (now.kind === 'struct' && inside) for (const f of inside[1].split(',')) field(now, f);
        found.push(now);
      }
    } else if (depth === 1 && now && now.kind === 'struct') field(now, code);
    else if (depth === 1 && now && now.kind === 'enum') {
      const v = /^\s*([a-z_]\w*)/.exec(code);
      if (v) now.fields.push({ name: v[1], type: line.trim() });
    }
    for (const c of code) {
      if ('{(['.includes(c)) depth++;
      else if ('})]'.includes(c)) depth = Math.max(0, depth - 1);
    }
    if (now) now.end = n;
    if (depth === 0) now = null;
    const note = /^\s*#\s?(.*)/.exec(line);
    if (note) doc.push(note[1]); else doc = [];
  });
  return found;
}

function field(to, code) {
  const m = /^\s*([A-Za-z_]\w*)\s*:\s*(.+?)\s*,?\s*$/.exec(code);
  if (m) to.fields.push({ name: m[1], type: m[2] });
}

/** Files that the text imports, as written. */
function imports(text) {
  return [...text.matchAll(/^\s*import\s+"([^"]+)"/gm)].map(m => /\.[^/\\]+$/.test(m[1]) ? m[1] : m[1] + '.rev');
}

/** The file an import means: one next to it, or the nearest package of that name. */
function locate(folder, name, exists) {
  const near = path.resolve(folder, name), plain = /^([a-z][a-z0-9_-]*)\.rev$/.exec(name);
  if (!plain || exists(near)) return near;
  for (let d = path.resolve(folder); ; d = path.dirname(d)) {
    for (const f of [name, 'lib.rev']) {
      const p = path.join(d, 'packages', plain[1], f);
      if (exists(p)) return p;
    }
    if (d === path.dirname(d)) return near;
  }
}

/** The call that the end of `before` is inside: its name, argument number and, if it is on one, the property. */
function call(before) {
  const code = before.split(/\r?\n/).map((l, i, all) => i + 1 < all.length ? bare(l) : bare(l).padEnd(l.length)).join('\n');
  let depth = 0, commas = 0, from = code.length;
  for (let i = code.length - 1; i >= 0; i--) {
    const c = code[i];
    if (')]}'.includes(c)) depth++;
    else if ('([{'.includes(c)) {
      if (depth > 0) { depth--; continue; }
      if (c !== '(') return null;
      const m = /(style\s+|view\s+|fn\s+|app\b)?\s*([A-Za-z_]\w*)?\s*$/.exec(code.slice(0, i));
      const name = m && (m[2] || (m[1] || '').trim());
      if (!name) return null;
      const p = /^\s*([A-Za-z_]\w*)\s*:\s*\w*$/.exec(code.slice(from));
      return { name, define: /^(style|view|fn)/.test(m[1] || '') ? m[1].trim() : '', index: commas, property: p ? p[1] : '' };
    } else if (c === ',' && depth === 0) {
      if (!commas++) from = i + 1;
    }
    if (depth === 0 && !commas) from = i;
  }
  return null;
}

/** Four spaces for each bracket that is open at the start of a line. */
function format(text) {
  const eol = text.includes('\r\n') ? '\r\n' : '\n';
  // Brackets opened on one line indent what follows once, however many there are.
  const steps = [];
  // The line before ended with an operator.
  let more = false;
  return text.split(/\r?\n/).map(line => {
    const code = bare(line), trimmed = line.trim();
    const closing = /^[\s})\]]*/.exec(code)[0].replace(/\s/g, '').length;
    let level = steps.reduce((n, s) => n + s, 0);
    let opened = 0;
    for (let i = 0; i < closing; i++) level -= steps[steps.length - 1 - i] || 0;
    for (const c of code) {
      if ('{(['.includes(c)) { steps.push(opened ? 0 : 1); opened++; }
      else if ('})]'.includes(c)) { if (steps.pop() === 1 && opened && steps.length) opened = Math.max(0, opened - 1); else if (opened) opened--; }
    }
    if (more) level++;
    if (code.trim()) more = /([-+*\/%&|^=<>]|\b(and|or|not))$/.test(code.trim());
    return trimmed ? '    '.repeat(Math.max(0, level)) + trimmed : '';
  }).join(eol);
}

module.exports = { bare, symbols, imports, locate, call, format };

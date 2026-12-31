// REV for VS Code. Errors and names come from the compiler, so they are always right.
'use strict';
const vscode = require('vscode');
const { spawn } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');
const text = require('./text');
const { Session } = require('./debug');

const LANG = { language: 'rev', scheme: 'file' };
const ELEMENT_HELP = {
  app: 'The window. Its block describes what is shown and runs again after every event.',
  column: 'Children from top to bottom.', row: 'Children from left to right.', stack: 'Children on top of each other.',
  grid: 'Equal columns, filled row by row: `grid(columns: 3)`.', scroll: 'A column that scrolls when it does not fit.',
  text: 'Any printable value. Wraps, or is cut to `lines`.', button: 'A button. Put `on click { }` in its block.',
  input: 'Edits a `str` variable: `input(mut name, hint: "Name")`.', slider: 'Changes a number: `slider(mut volume, min: 0, max: 1)`.',
  canvas: 'Free drawing with `line`, `circle` and `triangle`.', space: 'Takes up free space.',
  image: 'A picture: `image("sky.jpg", fit: cover)`.', icon: 'An SVG path: `icon("M4 12h16")`.',
  hover: 'How it looks while the pointer is on it.', press: 'How it looks while held down.', focus: 'How it looks while it has the keyboard.',
  enter: 'Where a new element starts from.', leave: 'Where an element goes once it is no longer shown.', loop: 'Goes there and back for ever.'
};
const KEYWORDS = ['and', 'break', 'continue', 'else', 'enum', 'extern', 'false', 'fn', 'for', 'if', 'import', 'in', 'let', 'match', 'mut', 'not',
  'or', 'own', 'return', 'spawn', 'struct', 'true', 'unsafe', 'var', 'while', 'view', 'style', 'on', 'bundle', 'test'];
const TYPES = ['bool', 'str', 'int', 'float', 'i8', 'i16', 'i32', 'i64', 'u8', 'u16', 'u32', 'u64', 'f32', 'Option', 'Result', 'Map', 'Task'];

let words = null;
let told = false;
let errors;

function rev() {
  const config = vscode.workspace.getConfiguration('rev').get('path');
  if (config) return config;
  const exe = process.platform === 'win32' ? 'rev.exe' : 'rev';
  const folders = (vscode.workspace.workspaceFolders || []).map(f => path.join(f.uri.fsPath, 'target', 'release'));
  const dirs = (process.env.PATH || process.env.Path || '').split(path.delimiter).filter(d => path.isAbsolute(d));
  const found = [...dirs, ...folders].map(d => path.join(d, exe)).find(p => fs.existsSync(p));
  if (found) return found;
  if (!told) {
    told = true;
    vscode.window.showWarningMessage('REV was not found. Set where rev is to get errors, suggestions and Run.', 'Open setting').then(pick => {
      if (pick) vscode.commands.executeCommand('workbench.action.openSettings', 'rev.path');
    });
  }
  return null;
}

/** Runs rev without a shell. Gives its output, or null if it could not start. */
function ask(args, options = {}) {
  const exe = rev();
  if (!exe) return Promise.resolve(null);
  return new Promise(done => {
    const child = spawn(exe, args, { cwd: options.cwd, windowsHide: true });
    const out = [], err = [];
    const timer = setTimeout(() => child.kill(), options.timeout || 20000);
    child.on('error', () => { clearTimeout(timer); done(null); });
    child.stdout.on('data', d => out.push(d));
    child.stderr.on('data', d => err.push(d));
    child.stdin.on('error', () => { });
    child.on('close', code => { clearTimeout(timer); done({ code, out: Buffer.concat(out).toString(), err: Buffer.concat(err).toString() }); });
    child.stdin.end(options.input || '');
  });
}

async function known() {
  if (!words) {
    const o = await ask(['words']);
    try { words = JSON.parse(o.out); } catch { return null; }
  }
  return words;
}

// ---- errors ----

/** Which files each open document last reported on, to clear them again. */
const reported = new Map();

async function check(doc) {
  if (doc.languageId !== 'rev' || doc.uri.scheme !== 'file' || !vscode.workspace.isTrusted) return;
  const version = doc.version, content = doc.getText();
  const o = await ask(['check', '--json', '--stdin', doc.uri.fsPath], { cwd: path.dirname(doc.uri.fsPath), input: content });
  if (!o || doc.isClosed || doc.version !== version) return;
  let result;
  try { result = JSON.parse(o.out); } catch { return; }
  const byFile = new Map([[doc.uri.toString(), []]]);
  const main = Buffer.from(content);
  for (const d of result.diagnostics) {
    let uri = doc.uri, range = new vscode.Range(0, 0, 0, 1);
    if (d.start !== null) {
      let bytes = main, line = d.line - 1;
      if (d.file) {
        uri = vscode.Uri.file(path.resolve(path.dirname(doc.uri.fsPath), d.file));
        try { bytes = fs.readFileSync(uri.fsPath); } catch { bytes = Buffer.alloc(0); }
      }
      // The compiler counts bytes and VS Code counts UTF-16 units.
      const lineStart = bytes.lastIndexOf(10, d.start - 1) + 1;
      const from = d.start === 0 ? 0 : bytes.subarray(lineStart, d.start).toString().length;
      const word = bytes.subarray(d.start, d.end).toString().split(/\r?\n/)[0];
      range = new vscode.Range(line, from, line, from + Math.max(1, word.length));
    }
    const shown = new vscode.Diagnostic(range, d.message + (d.help ? '\n' + d.help : ''), vscode.DiagnosticSeverity.Error);
    shown.source = 'rev';
    shown.code = d.code;
    const key = uri.toString();
    byFile.set(key, [...(byFile.get(key) || []), shown]);
  }
  for (const old of reported.get(doc.uri.toString()) || []) if (!byFile.has(old)) errors.delete(vscode.Uri.parse(old));
  reported.set(doc.uri.toString(), [...byFile.keys()]);
  for (const [key, list] of byFile) errors.set(vscode.Uri.parse(key), list);
}

// ---- names ----

/** Everything defined in a document and the files it imports. */
async function defined(doc) {
  const all = [], seen = new Set();
  const visit = (file, content) => {
    if (seen.has(file) || seen.size > 200) return;
    seen.add(file);
    for (const s of text.symbols(content)) all.push({ ...s, file });
    for (const i of text.imports(content)) {
      const next = text.locate(path.dirname(file), i, fs.existsSync);
      const open = vscode.workspace.textDocuments.find(d => d.uri.fsPath.toLowerCase() === next.toLowerCase());
      try { visit(next, open ? open.getText() : fs.readFileSync(next, 'utf8')); } catch { /* the compiler reports it */ }
    }
  };
  visit(doc.uri.fsPath, doc.getText());
  return all;
}

const signature = f => `${f.name}(${f.params.join(', ')})` + (f.returns ? ` -> ${f.returns}` : '');
const code = s => new vscode.MarkdownString().appendCodeblock(s, 'rev');

async function complete(doc, at) {
  const w = await known();
  const line = doc.lineAt(at).text.slice(0, at.character);
  const K = vscode.CompletionItemKind;
  const item = (name, kind, detail, insert) => {
    const i = new vscode.CompletionItem(name, kind);
    if (detail) i.detail = detail;
    if (insert) i.insertText = new vscode.SnippetString(insert);
    return i;
  };
  if (line.includes('#') && text.bare(line).length < line.length) return [];
  const names = await defined(doc);
  if (/\bon\s+\w*$/.test(line) && w) {
    return w.events.map(e => item(e, K.Event, '', e === 'key' ? 'key("${1:space}") { $0 }' : e === 'tick' ? 'tick(${1:1000}) { $0 }' : `${e} { $0 }`));
  }
  if (/[\w\])]\.\w*$/.test(line) && !/\d\.\w*$/.test(line)) {
    const fields = names.filter(s => s.kind === 'struct').flatMap(s => s.fields.map(f => item(f.name, K.Field, `${f.type}  (${s.name})`)));
    const ways = ['len', 'push', 'pop', 'remove', 'clear', 'reserve', 'sort', 'reverse', 'get_or', 'set', 'get', 'has', 'del', 'keys'];
    const once = new Map(fields.map(f => [f.label, f]));
    return [...once.values(), ...ways.filter(n => !once.has(n)).map(n => item(n, K.Method, '', `${n}($0)`))];
  }
  const from = Math.max(0, at.line - 40);
  const inside = text.call(doc.getText(new vscode.Range(from, 0, at.line, at.character)));
  const out = [];
  if (inside && w) {
    const styled = inside.define === 'style' || inside.name === 'app' || w.elements.includes(inside.name) || w.states.includes(inside.name);
    if (styled) {
      const kind = inside.name === 'loop' && w.loop[inside.property] || w.properties[inside.property];
      if (inside.property === 'style') return names.filter(s => s.kind === 'style').map(s => item(s.name, K.Class, s.head));
      if (Array.isArray(kind)) return kind.map(v => item(v, K.EnumMember));
      if (kind === 'flag') return ['true', 'false'].map(v => item(v, K.Value));
      if (!inside.property) {
        const all = { ...w.properties, ...(inside.name === 'loop' ? w.loop : {}) };
        for (const [name, k] of Object.entries(all)) out.push(item(name, K.Property, Array.isArray(k) ? k.join(' ') : k, `${name}: `));
        out.push(item('style', K.Property, 'a style', 'style: '), item('key', K.Property, 'text that names this element', 'key: '));
      }
    }
    const type = names.find(s => s.kind === 'struct' && s.name === inside.name);
    if (type && !inside.property) for (const f of type.fields) out.push(item(f.name, K.Field, f.type, `${f.name}: `));
  }
  for (const s of names) {
    if (s.kind === 'test' || s.kind === 'style') continue;
    const type = s.kind === 'struct' || s.kind === 'enum';
    const i = item(s.name, type ? K.Struct : K.Function, s.head, type ? undefined : `${s.name}($0)`);
    if (s.doc) i.documentation = s.doc;
    out.push(i);
  }
  if (w) {
    const mine = new Set(names.map(s => s.name));
    for (const f of w.functions) if (!mine.has(f.name)) out.push(item(f.name, K.Function, signature(f), `${f.name}(${f.params.length ? '$0' : ''})`));
    for (const n of w.general) if (!w.functions.some(f => f.name === n)) out.push(item(n, K.Function, 'built in', n === 'none' ? n : `${n}($0)`));
    for (const n of [...w.elements, ...w.states, ...w.shapes]) out.push(item(n, K.Class, ELEMENT_HELP[n] || 'drawing in a canvas'));
  }
  // Names used nearby, such as variables.
  const seen = new Set(out.map(i => i.label)), near = doc.getText(new vscode.Range(Math.max(0, at.line - 200), 0, at.line, 0));
  for (const m of near.matchAll(/\b(?:let|var|for|mut|own)\s+([a-z_]\w*)|\b([a-z_]\w*)\s*:\s*(?:\[|[A-Z]|str\b|int\b|float\b|bool\b)/g)) {
    const name = m[1] || m[2];
    if (!seen.has(name)) { seen.add(name); out.push(item(name, K.Variable)); }
  }
  for (const k of KEYWORDS) out.push(item(k, K.Keyword));
  for (const t of TYPES) out.push(item(t, K.TypeParameter));
  return out;
}

async function hover(doc, at) {
  const range = doc.getWordRangeAtPosition(at, /[A-Za-z_]\w*/);
  if (!range) return;
  const name = doc.getText(range), before = doc.lineAt(at).text.slice(0, range.end.character);
  if (text.bare(before + '.').slice(-1) !== '.') return;
  const mine = (await defined(doc)).find(s => s.name === name && s.kind !== 'test');
  if (mine) {
    const shown = code(mine.kind === 'struct' ? `struct ${name} {\n${mine.fields.map(f => `    ${f.name}: ${f.type}`).join('\n')}\n}` : mine.head);
    if (mine.doc) shown.appendMarkdown('\n').appendText(mine.doc);
    return new vscode.Hover(shown, range);
  }
  const w = await known(), after = doc.lineAt(at).text.slice(range.end.character);
  if (!w) return;
  if (/^\s*:/.test(after) && w.properties[name]) {
    const k = w.properties[name];
    return new vscode.Hover(code(`${name}: ${Array.isArray(k) ? k.join(' | ') : k}`), range);
  }
  const f = w.functions.find(x => x.name === name);
  if (ELEMENT_HELP[name] && !(f && !/^\s*[({]\s*mut\b/.test(after))) return new vscode.Hover(new vscode.MarkdownString(ELEMENT_HELP[name]), range);
  if (f) return new vscode.Hover(code('fn ' + signature(f)), range);
}

async function help(doc, at) {
  const inside = text.call(doc.getText(new vscode.Range(Math.max(0, at.line - 40), 0, at.line, at.character)));
  if (!inside || inside.define) return;
  const w = await known();
  const mine = (await defined(doc)).find(s => s.name === inside.name && (s.kind === 'fn' || s.kind === 'view'));
  const theirs = w && w.functions.find(f => f.name === inside.name);
  if (!mine && (!theirs || w.elements.includes(inside.name))) return;
  const label = mine ? mine.head : signature(theirs);
  const list = mine ? (/\((.*)\)/.exec(label) || ['', ''])[1].split(/,\s*(?![^\[]*\])/).filter(Boolean) : theirs.params;
  const info = new vscode.SignatureInformation(label, mine && mine.doc);
  let from = label.indexOf('(') + 1;
  for (const p of list) {
    const start = label.indexOf(p, from);
    info.parameters.push(new vscode.ParameterInformation([start, start + p.length]));
    from = start + p.length;
  }
  const shown = new vscode.SignatureHelp();
  shown.signatures = [info];
  shown.activeParameter = inside.index;
  return shown;
}

function outline(doc) {
  const S = vscode.SymbolKind;
  const kinds = { fn: S.Function, view: S.Interface, style: S.Constant, struct: S.Struct, enum: S.Enum, test: S.Event };
  return text.symbols(doc.getText()).map(s => {
    const whole = new vscode.Range(s.line, 0, s.end, doc.lineAt(s.end).text.length);
    const name = new vscode.Range(s.line, Math.max(0, s.column), s.line, Math.max(0, s.column) + s.name.length);
    return new vscode.DocumentSymbol(s.name || 'test', s.kind, kinds[s.kind], whole, name);
  });
}

async function define(doc, at) {
  const range = doc.getWordRangeAtPosition(at, /[A-Za-z_]\w*/);
  const line = doc.lineAt(at).text, file = /^\s*import\s+"([^"]+)"/.exec(line);
  if (file) return new vscode.Location(vscode.Uri.file(text.locate(path.dirname(doc.uri.fsPath), text.imports(line)[0], fs.existsSync)), new vscode.Position(0, 0));
  if (!range) return;
  const s = (await defined(doc)).find(x => x.name === doc.getText(range) && x.kind !== 'test');
  if (s) return new vscode.Location(vscode.Uri.file(s.file), new vscode.Position(s.line, s.column));
}

// ---- colours ----

function colors(doc) {
  const out = [];
  for (let n = 0; n < doc.lineCount; n++) {
    for (const m of text.bare(doc.lineAt(n).text).matchAll(/\b0x([0-9a-fA-F]{8}|[0-9a-fA-F]{6})\b/g)) {
      const v = parseInt(m[1], 16), alpha = m[1].length === 8 ? v >>> 24 : 0;
      const c = new vscode.Color((v >> 16 & 255) / 255, (v >> 8 & 255) / 255, (v & 255) / 255, (alpha || 255) / 255);
      out.push(new vscode.ColorInformation(new vscode.Range(n, m.index, n, m.index + m[0].length), c));
    }
  }
  return out;
}

function write(c) {
  const hex = v => Math.round(v * 255).toString(16).padStart(2, '0');
  // Alpha 0 would mean solid in REV, so the least is 1.
  const alpha = c.alpha >= 1 ? '' : hex(Math.max(c.alpha, 1 / 255));
  return [new vscode.ColorPresentation(`0x${alpha}${hex(c.red)}${hex(c.green)}${hex(c.blue)}`)];
}

// ---- commands ----

async function current() {
  const editor = vscode.window.activeTextEditor;
  if (!editor || editor.document.languageId !== 'rev') return null;
  if (!await editor.document.save() && editor.document.isDirty) return null;
  return editor.document;
}

async function start(command, extra = [], options = []) {
  const doc = await current(), exe = rev();
  if (!doc || !exe) return;
  const folder = path.dirname(doc.uri.fsPath);
  const run = new vscode.ProcessExecution(exe, [command, ...options, doc.uri.fsPath, ...extra], { cwd: folder });
  const task = new vscode.Task({ type: 'rev', command }, vscode.workspace.workspaceFolders ? vscode.TaskScope.Workspace : vscode.TaskScope.Global, `${[command, ...options].join(' ')} ${path.basename(doc.uri.fsPath)}`, 'rev', run, []);
  task.presentationOptions = { reveal: vscode.TaskRevealKind.Always, panel: vscode.TaskPanelKind.Dedicated, clear: true };
  // The first task in a new window can end before its terminal is ready. Its
  // program was then never started, so it is safe to try once more.
  let started = false;
  const watch = [
    vscode.tasks.onDidStartTaskProcess(e => { if (e.execution.task.name === task.name && e.processId) started = true; }),
    vscode.tasks.onDidEndTaskProcess(e => {
      if (e.execution.task.name !== task.name) return;
      watch.forEach(w => w.dispose());
      if (!started && e.exitCode === undefined) vscode.tasks.executeTask(task);
    })
  ];
  return vscode.tasks.executeTask(task);
}

// ---- debugging ----

/** Fills in what a launch.json leaves out, also when there is none. */
async function configure(folder, config) {
  if (!config.type) Object.assign(config, { type: 'rev', request: 'launch', name: 'Debug' });
  if (!config.program) {
    const doc = await current();
    if (!doc) return vscode.window.showErrorMessage('Open a .rev file to debug.').then(() => undefined);
    config.program = doc.uri.fsPath;
  } else await vscode.workspace.saveAll(false);
  return config;
}

function adapter() {
  const exe = rev();
  if (!exe) throw Error('REV was not found. Set rev.path.');
  const sent = new vscode.EventEmitter();
  const session = new Session(m => sent.fire(m), { rev: exe, gdb: vscode.workspace.getConfiguration('rev').get('gdb') || 'gdb' });
  return new vscode.DebugAdapterInlineImplementation({
    onDidSendMessage: sent.event, handleMessage: m => { session.handle(m); }, dispose: () => { session.stop(); sent.dispose(); }
  });
}

const previews = new Map();
async function draw(doc) {
  const p = previews.get(doc.uri.toString());
  if (!p) return;
  if (p.busy) { p.again = true; return; }
  p.busy = true;
  const shot = path.join(os.tmpdir(), `rev-preview-${process.pid}-${p.id}.png`);
  const o = await ask(['inspect', doc.uri.fsPath, '--shot', shot], { cwd: path.dirname(doc.uri.fsPath), timeout: 60000 });
  let body = '';
  try {
    if (o && o.code === 0) body = `<img src="data:image/png;base64,${fs.readFileSync(shot).toString('base64')}">`;
    fs.unlinkSync(shot);
  } catch { /* shown as text */ }
  const safe = t => t.replace(/&/g, '&amp;').replace(/</g, '&lt;');
  if (!body) body = `<pre>${safe(o ? o.err || 'This program has no window.' : 'REV could not be started.')}</pre>`;
  p.busy = false;
  if (!previews.has(doc.uri.toString())) return;
  p.panel.webview.html = `<!doctype html><meta charset="utf-8"><meta http-equiv="Content-Security-Policy" content="default-src 'none'; img-src data:; style-src 'unsafe-inline'">
<style>body{padding:16px;margin:0}img{max-width:100%;display:block;margin:auto}pre{white-space:pre-wrap}</style>${body}`;
  p.shown = body.startsWith('<img');
  if (p.again) { p.again = false; draw(doc); }
}

async function preview() {
  const doc = await current();
  if (!doc) return;
  const key = doc.uri.toString();
  if (previews.has(key)) previews.get(key).panel.reveal(undefined, true);
  else {
    const panel = vscode.window.createWebviewPanel('rev.preview', path.basename(doc.uri.fsPath) + ' picture', { viewColumn: vscode.ViewColumn.Beside, preserveFocus: true }, {});
    previews.set(key, { panel, id: previews.size, busy: false });
    panel.onDidDispose(() => previews.delete(key));
  }
  await draw(doc);
  return (previews.get(key) || {}).shown;
}

async function create() {
  const where = await vscode.window.showOpenDialog({ canSelectFolders: true, canSelectFiles: false, openLabel: 'Put it here' });
  const exe = rev();
  if (!where || !exe) return;
  const name = await vscode.window.showInputBox({ prompt: 'Name of the new app', validateInput: v => /^[\w][\w -]*$/.test(v) ? null : 'Use letters, digits, spaces, - and _' });
  if (!name) return;
  const dir = path.join(where[0].fsPath, name);
  const o = await ask(['new', dir, '--app']);
  if (!o || o.code !== 0) return vscode.window.showErrorMessage(o ? o.err.trim() : 'REV could not be started.');
  await vscode.window.showTextDocument(vscode.Uri.file(path.join(dir, 'main.rev')));
}

function lenses(doc) {
  if (!vscode.workspace.isTrusted) return [];
  const out = [], all = text.symbols(doc.getText());
  const add = (s, title, command) => out.push(new vscode.CodeLens(new vscode.Range(s.line, 0, s.line, 0), { title, command }));
  const main = all.find(s => s.kind === 'fn' && s.name === 'main');
  if (main) {
    add(main, '$(play) Run', 'rev.run');
    add(main, '$(debug-alt) Debug', 'rev.debug');
    if (/^\s*app\s*\(/m.test(doc.getText())) { add(main, '$(zap) Run live', 'rev.live'); add(main, 'Picture', 'rev.preview'); }
  }
  const test = all.find(s => s.kind === 'test');
  if (test) add(test, '$(beaker) Run all tests', 'rev.test');
  return out;
}

function activate(context) {
  errors = vscode.languages.createDiagnosticCollection('rev');
  const waiting = new Map();
  const soon = doc => {
    if (doc.languageId !== 'rev') return;
    clearTimeout(waiting.get(doc));
    waiting.set(doc, setTimeout(() => { waiting.delete(doc); check(doc); }, 250));
  };
  const L = vscode.languages, W = vscode.workspace, C = vscode.commands;
  context.subscriptions.push(errors,
    W.onDidOpenTextDocument(check), W.onDidChangeTextDocument(e => soon(e.document)),
    W.onDidSaveTextDocument(saved => {
      // Another file may import the one that was saved.
      for (const doc of W.textDocuments) if (doc.languageId === 'rev') check(doc);
      for (const key of previews.keys()) {
        const doc = W.textDocuments.find(d => d.uri.toString() === key);
        if (doc && saved.languageId === 'rev') draw(doc);
      }
    }),
    W.onDidCloseTextDocument(doc => {
      clearTimeout(waiting.get(doc));
      waiting.delete(doc);
      for (const key of reported.get(doc.uri.toString()) || []) errors.delete(vscode.Uri.parse(key));
      reported.delete(doc.uri.toString());
    }),
    W.onDidChangeConfiguration(e => { if (e.affectsConfiguration('rev')) { words = null; told = false; W.textDocuments.forEach(check); } }),
    W.onDidGrantWorkspaceTrust(() => W.textDocuments.forEach(check)),
    L.registerCompletionItemProvider(LANG, { provideCompletionItems: complete }, '.', '(', ' ', ':'),
    L.registerHoverProvider(LANG, { provideHover: hover }),
    L.registerSignatureHelpProvider(LANG, { provideSignatureHelp: help }, '(', ','),
    L.registerDocumentSymbolProvider(LANG, { provideDocumentSymbols: outline }),
    L.registerDefinitionProvider(LANG, { provideDefinition: define }),
    L.registerColorProvider(LANG, { provideDocumentColors: colors, provideColorPresentations: write }),
    L.registerCodeLensProvider(LANG, { provideCodeLenses: lenses }),
    L.registerDocumentFormattingEditProvider(LANG, {
      provideDocumentFormattingEdits(doc) {
        const old = doc.getText(), now = text.format(old);
        return old === now ? [] : [vscode.TextEdit.replace(new vscode.Range(0, 0, doc.lineCount, 0), now)];
      }
    }),
    C.registerCommand('rev.run', () => start('run')), C.registerCommand('rev.test', () => start('test')),
    C.registerCommand('rev.debug', () => vscode.debug.startDebugging(undefined, { type: 'rev', request: 'launch', name: 'Debug' })),
    vscode.debug.registerDebugConfigurationProvider('rev', { resolveDebugConfiguration: configure }),
    vscode.debug.registerDebugAdapterDescriptorFactory('rev', { createDebugAdapterDescriptor: adapter }),
    C.registerCommand('rev.live', () => start('run', [], ['--live'])),
    C.registerCommand('rev.build', async () => {
      const editor = vscode.window.activeTextEditor;
      if (!editor) return;
      return start('build', ['-o', editor.document.uri.fsPath.replace(/\.rev$/, '') + (process.platform === 'win32' ? '.exe' : '')]);
    }),
    C.registerCommand('rev.preview', preview), C.registerCommand('rev.new', create));
  W.textDocuments.forEach(check);
}

module.exports = { activate, deactivate() { } };

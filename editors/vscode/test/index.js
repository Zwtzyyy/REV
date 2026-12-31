// Runs inside a real VS Code: see README.md for the command.
'use strict';
const assert = require('assert');
const vscode = require('vscode');
const fs = require('fs');
const os = require('os');
const path = require('path');
const text = require('../text');

const wait = ms => new Promise(r => setTimeout(r, ms));
async function until(what, f, seconds = 10) {
  for (let i = 0; i < seconds * 10; i++) { const v = await f(); if (v) return v; await wait(100); }
  throw Error('waited too long for ' + what);
}

exports.run = async () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'rev-vscode-')), log = [];
  const step = async (name, f) => { await f(); log.push('ok ' + name); };
  try {
    fs.writeFileSync(path.join(dir, 'other.rev'), '# Twice as much.\nfn double(n: int) -> int {\n    return n * 2\n}\nstyle pill(fill: 0x202020)\n');
    const source = 'import "other.rev"\n\nstruct Song {\n    name: str\n    plays: int\n}\n\nfn main() {\n    let s = Song(name: "é", plays: 1)\n    app("Hi", width: 300, height: 200, fill: 0xff8800) {\n        text("é{s.name}", size: double(9))\n    }\n}\n';
    const file = path.join(dir, 'main.rev');
    fs.writeFileSync(file, source);
    await vscode.workspace.getConfiguration('rev').update('path', process.env.REV_TEST_EXE, vscode.ConfigurationTarget.Global);
    const doc = await vscode.workspace.openTextDocument(file);
    const editor = await vscode.window.showTextDocument(doc);
    const uri = doc.uri;
    const put = async content => { await editor.edit(e => e.replace(new vscode.Range(0, 0, doc.lineCount, 0), content)); };
    const at = (needle, extra = 0) => doc.positionAt(doc.getText().indexOf(needle) + needle.length + extra);
    const ask = (command, ...args) => vscode.commands.executeCommand('vscode.execute' + command, uri, ...args);
    const offered = async needle => (await ask('CompletionItemProvider', at(needle))).items.map(i => typeof i.label === 'string' ? i.label : i.label.label);

    await step('errors while typing, without saving', async () => {
      await wait(500);
      assert.deepStrictEqual(vscode.languages.getDiagnostics(uri), []);
      await put(source.replace('"é{s.name}", size', '"é", bad: 1, size'));
      const [d] = await until('an error', () => { const l = vscode.languages.getDiagnostics(uri); return l.length && l; });
      assert.strictEqual(doc.getText(d.range), 'bad', d.message);
      await put(source);
      await until('no errors', () => !vscode.languages.getDiagnostics(uri).length);
    });
    await step('an error in an import is shown there', async () => {
      const other = path.join(dir, 'other.rev'), good = fs.readFileSync(other, 'utf8');
      fs.writeFileSync(other, good.replace('n * 2', '"no"'));
      await put(source + '\n');
      const [d] = await until('an error', () => { const l = vscode.languages.getDiagnostics(vscode.Uri.file(other)); return l.length && l; });
      assert.strictEqual(d.range.start.line, 2);
      fs.writeFileSync(other, good);
      await put(source);
      await until('no errors', () => !vscode.languages.getDiagnostics(vscode.Uri.file(other)).length);
    });
    await step('suggestions fit the place', async () => {
      assert((await offered('height: 200, ')).includes('radius'));
      assert((await offered('s.')).includes('plays'));
      const all = await offered('fill: 0xff8800) {\n        ');
      for (const n of ['double', 'column', 'read_file', 'Song', 'main']) assert(all.includes(n), n);
      await put(source.replace('size: double(9)', 'style: '));
      assert.deepStrictEqual((await offered('style: ')).filter(n => n !== 'Style').slice(0, 1), ['pill']);
      await put(source.replace('size: double(9)', 'ease: '));
      assert((await offered('ease: ')).includes('spring'));
      await put(source);
    });
    await step('hover, definition and outline', async () => {
      const [h] = await ask('HoverProvider', at('size: dou'));
      const shown = h.contents.map(c => c.value).join();
      assert(shown.includes('double(n: int) -> int') && shown.includes('Twice'), shown);
      const [d] = await ask('DefinitionProvider', at('size: dou'));
      assert(d.uri.fsPath.endsWith('other.rev') && d.range.start.line === 1);
      assert.deepStrictEqual((await ask('DocumentSymbolProvider')).map(s => s.name), ['Song', 'main']);
      const s = await ask('SignatureHelpProvider', at('double('));
      assert(s.signatures[0].label.includes('double(n: int)'));
    });
    await step('colours', async () => {
      const c = await ask('DocumentColorProvider');
      assert(c.length === 1 && Math.round(c[0].color.green * 255) === 0x88);
    });
    await step('formatting', async () => {
      await put(source.replace(/^ +/gm, ''));
      await until('the format', async () => {
        await vscode.commands.executeCommand('editor.action.formatDocument');
        return doc.getText() === source;
      });
      assert.strictEqual(text.format(source), source);
    });
    await step('a picture of the app', async () => assert.strictEqual(await vscode.commands.executeCommand('rev.preview'), true));
    await step('tests run', async () => {
      await vscode.window.showTextDocument(doc, vscode.ViewColumn.One);
      const active = vscode.window.activeTextEditor;
      await active.edit(e => e.insert(new vscode.Position(doc.lineCount - 1, 0), '\ntest "two" {\n    assert(double(2) == 4)\n    let _ = write_file("ran.txt", "yes")\n}\n'));
      await vscode.commands.executeCommand('rev.test');
      // A new compiler has nothing built yet, so this can take a while.
      await until('the tests to run', () => fs.existsSync(path.join(dir, 'ran.txt')), 30);
    });
    await step('debugging', async () => {
      const small = path.join(dir, 'small.rev');
      fs.writeFileSync(small, 'fn main() {\n    let name = "Zoë"\n    print(name)\n}\n');
      const opened = await vscode.workspace.openTextDocument(small);
      await vscode.window.showTextDocument(opened, vscode.ViewColumn.One);
      vscode.debug.addBreakpoints([new vscode.SourceBreakpoint(new vscode.Location(opened.uri, new vscode.Position(2, 0)))]);
      await vscode.commands.executeCommand('rev.debug');
      const frame = await until('a stop', () => vscode.debug.activeStackItem && vscode.debug.activeStackItem.frameId && vscode.debug.activeStackItem, 20);
      const { result } = await frame.session.customRequest('evaluate', { expression: 'name', frameId: frame.frameId });
      assert.strictEqual(result, '"Zoë"');
      await frame.session.customRequest('continue', { threadId: frame.threadId });
      await until('the end', () => !vscode.debug.activeDebugSession);
    });
  } catch (e) {
    log.push('FAILED ' + (e.stack || e));
    throw e;
  } finally {
    if (process.env.REV_TEST_LOG) fs.writeFileSync(process.env.REV_TEST_LOG, log.join('\n') + '\n');
  }
};

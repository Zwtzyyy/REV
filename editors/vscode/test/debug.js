// Debugs a real program without VS Code: node editors/vscode/test/debug.js path/to/rev
'use strict';
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { Session, read } = require('../debug');

const SOURCE = `import "other.rev"
struct Song {
    name: str
    plays: int
}
enum Shape {
    dot
    box(size: int, name: str)
}
fn note(mut songs: [Song], by: int) {
    songs[0].plays += by
    print("noted")
}
fn main() {
    var total = 0
    var songs = [Song(name: "Zoë", plays: 1), Song(name: "a name too long to fit inside", plays: 2)]
    var ages: Map[str, int] = Map()
    ages.set("ada", 36)
    let shape = Shape.box(3, "x")
    let maybe = "12".parse_int()
    for i in 0..3 {
        total += double(i)
    }
    note(mut songs, 5)
    print(total, songs[0].plays, ages.len(), maybe.get_or(0))
    match shape { dot { } box(a, b) { print(a, b) } }
    let empty: [int] = []
    print(empty[total])
}
`;

let said = '';
async function main(rev) {
  assert.deepStrictEqual(read('a="x\\"y\\303\\253",b=[c={d="1"},c={d="2"}],e={}'), { a: 'x"yë', b: [{ d: '1' }, { d: '2' }], e: {} });
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'rev-debug-é-')), file = path.join(dir, 'main.rev');
  fs.writeFileSync(file, SOURCE);
  fs.writeFileSync(path.join(dir, 'other.rev'), 'fn double(n: int) -> int {\n    let twice = n * 2\n    return twice\n}\n');
  const events = [], answers = new Map(), waiting = [];
  let seq = 1, output = '';
  const s = new Session(m => {
    if (m.type === 'response') return answers.get(m.request_seq)(m);
    if (m.event === 'output') { output += m.body.output; said = output; }
    const i = waiting.findIndex(w => w.event === m.event);
    if (i >= 0) waiting.splice(i, 1)[0].done(m.body); else events.push(m);
  }, { rev });
  const ask = (command, args) => new Promise((yes, no) => {
    const timer = setTimeout(() => no(Error('no answer to ' + command)), 30000);
    answers.set(seq, m => { clearTimeout(timer); m.success ? yes(m.body) : no(Error(m.message)); });
    s.handle({ type: 'request', seq: seq++, command, arguments: args });
  });
  const next = event => {
    const i = events.findIndex(e => e.event === event);
    if (i >= 0) return Promise.resolve(events.splice(i, 1)[0].body);
    return new Promise((done, no) => { const timer = setTimeout(() => no(Error('no ' + event + '\n' + output)), 15000); waiting.push({ event, done: b => { clearTimeout(timer); done(b); } }); });
  };
  const line = text => SOURCE.split('\n').findIndex(l => l.includes(text)) + 1;
  const where = async () => {
    const { threadId } = await next('stopped'), { stackFrames } = await ask('stackTrace', { threadId });
    const { scopes } = await ask('scopes', { frameId: stackFrames[0].id });
    const { variables } = await ask('variables', { variablesReference: scopes[0].variablesReference });
    return { threadId, frames: stackFrames, all: variables, vars: Object.fromEntries(variables.map(v => [v.name, v.value])), scope: scopes[0].variablesReference };
  };
  try {
    await ask('initialize', {});
    await ask('launch', { program: file });
    await next('initialized');
    const { breakpoints } = await ask('setBreakpoints', { source: { path: file }, breakpoints: [{ line: line('total += double') }, { line: line('print(total,') }] });
    assert(breakpoints.every(b => b.verified), JSON.stringify(breakpoints));
    await ask('configurationDone');

    let w = await where();
    assert.strictEqual(w.frames[0].line, line('total += double'));
    assert.deepStrictEqual(w.vars, { total: '0', songs: '2 items', ages: '1 entries', shape: 'box(3, "x")', maybe: 'some(12)', i: '0' });
    const inside = async name => (await ask('variables', { variablesReference: w.all.find(v => v.name === name).variablesReference })).variables;
    const songs = await inside('songs');
    assert.deepStrictEqual((await ask('variables', { variablesReference: songs[0].variablesReference })).variables.map(v => v.name + v.value), ['name"Zoë"', 'plays1']);
    assert.deepStrictEqual((await inside('ages')).map(v => v.name + v.value), ['"ada"36']);
    assert.strictEqual((await ask('evaluate', { frameId: w.frames[0].id, expression: 'songs[1].name' })).result, '"a name too long to fit inside"');
    await assert.rejects(ask('evaluate', { frameId: w.frames[0].id, expression: 'nothing' }), /no nothing/);

    // Into another file, over a line, and out again.
    await ask('stepIn', { threadId: w.threadId });
    w = await where();
    assert.deepStrictEqual([w.frames.map(f => f.name), path.basename(w.frames[0].source.path), w.vars], [['double', 'main'], 'other.rev', { n: '0' }]);
    await ask('next', { threadId: w.threadId });
    w = await where();
    assert.deepStrictEqual([w.frames[0].line, w.vars], [3, { n: '0', twice: '0' }]);
    await ask('stepOut', { threadId: w.threadId });
    w = await where();
    assert.strictEqual(w.frames[0].name, 'main');

    await ask('setVariable', { variablesReference: w.scope, name: 'total', value: '100' });
    await ask('setBreakpoints', { source: { path: file }, breakpoints: [{ line: line('print("noted")') }, { line: line('print(total,') }] });
    await ask('continue', { threadId: w.threadId });
    w = await where();
    assert.deepStrictEqual([w.frames[0].name, w.vars], ['note', { songs: '2 items', by: '5' }]);
    await ask('continue', { threadId: w.threadId });
    w = await where();
    assert(!('empty' in w.vars), 'shown before it has a value');

    // It stops where the mistake is.
    await ask('continue', { threadId: w.threadId });
    const stop = await next('stopped');
    assert.strictEqual(stop.reason, 'exception');
    assert(/index/.test(stop.text), stop.text);
    const { stackFrames } = await ask('stackTrace', { threadId: stop.threadId });
    assert.strictEqual(stackFrames[0].line, line('print(empty[total])'));
    assert(/noted\n/.test(output) && / 6 1 12\n/.test(output) && /3 x\n/.test(output), output);
    await ask('continue', { threadId: stop.threadId });
    assert.strictEqual((await next('exited')).exitCode, 101);
    await next('terminated');
    console.log('ok debugging');

    // A program that runs on can be paused and ended. Reading input must not take gdb's.
    fs.writeFileSync(file, 'fn main() {\n    let _ = input("")\n    var n = 1\n    while n > 0 {\n        n = n % 1000 + 1\n    }\n}\n');
    const p = new Session(m => m.type === 'response' ? answers.get(m.request_seq)(m) : events.push(m), { rev });
    const ask2 = (command, args) => new Promise((yes, no) => { answers.set(seq, m => m.success ? yes(m.body) : no(Error(m.message))); p.handle({ type: 'request', seq: seq++, command, arguments: args }); });
    const wait2 = async event => { for (let i = 0; i < 100; i++) { const e = events.findIndex(e => e.event === event); if (e >= 0) return events.splice(e, 1)[0].body; await new Promise(r => setTimeout(r, 100)); } throw Error('no ' + event); };
    events.length = 0;
    await ask2('launch', { program: file });
    await ask2('configurationDone');
    await new Promise(r => setTimeout(r, 1000));
    await ask2('pause', { threadId: 1 });
    const paused = await wait2('stopped');
    assert.strictEqual(paused.reason, 'pause');
    const pid = p.pid;
    await ask2('disconnect', {});
    await new Promise(r => setTimeout(r, 700));
    assert.throws(() => process.kill(pid, 0), 'the program is still there');
    console.log('ok pausing and ending');
  } finally {
    s.stop();
    setTimeout(() => fs.rmSync(dir, { recursive: true, force: true }), 300);
  }
}
main(path.resolve(process.argv[2])).catch(e => { console.error(e, said); process.exitCode = 1; setTimeout(() => process.exit(1), 2500); });

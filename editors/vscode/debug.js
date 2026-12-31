// Debugging: speaks VS Code's debug protocol on one side and gdb's on the other.
// `rev build --map` says which lines, variables and types the program has.
'use strict';
const { spawn } = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');

/** Reads what follows `^done,` and the like: name="text",name={...},name=[...]. */
function read(s) {
  let i = 0;
  const value = () => {
    if (s[i] === '"') {
      // gdb writes bytes that are not ASCII in octal.
      const bytes = [];
      for (i++; i < s.length && s[i] !== '"'; i++) {
        if (s[i] !== '\\') { bytes.push(...Buffer.from(String.fromCodePoint(s.codePointAt(i)))); if (s.codePointAt(i) > 0xffff) i++; continue; }
        const octal = /^[0-7]{3}/.exec(s.slice(i + 1, i + 4));
        if (octal) { bytes.push(parseInt(octal[0], 8)); i += 3; continue; }
        i++;
        bytes.push(...Buffer.from({ n: '\n', t: '\t', r: '\r', e: '\x1b', a: '\x07', b: '\b', f: '\f', v: '\v' }[s[i]] || s[i] || ''));
      }
      i++;
      return Buffer.from(bytes).toString();
    }
    if (s[i] === '{') { i++; const o = pairs('}'); i++; return o; }
    if (s[i] === '[') {
      i++;
      const list = [];
      while (i < s.length && s[i] !== ']') {
        // A list may name its items: [frame={...},frame={...}].
        const name = /^[\w-]+=/.exec(s.slice(i, i + 40));
        if (name) i += name[0].length;
        list.push(value());
        if (s[i] === ',') i++;
      }
      i++;
      return list;
    }
    i++;
    return '';
  };
  const pairs = end => {
    const o = {};
    while (i < s.length && s[i] !== end) {
      const eq = s.indexOf('=', i);
      if (eq < 0) break;
      const name = s.slice(i, eq);
      i = eq + 1;
      o[name] = value();
      if (s[i] === ',') i++;
    }
    return o;
  };
  return pairs('');
}

const RECORD = /(\d*)(\^(?:done|running|error|exit|connected)|\*(?:stopped|running)|=[a-z]+-[a-z-]+)(?=,|$)(.*)$/;
const quote = s => '"' + s.replace(/[\\"]/g, '\\$&') + '"';
const MOST = 200;

class Session {
  /** `send` takes messages for the editor. `rev` and `gdb` are the programs to start. */
  constructor(send, { rev, gdb = 'gdb' }) {
    Object.assign(this, { sendRaw: send, rev, gdb, seq: 1, token: 1, waiting: new Map(), refs: [], frames: [], stops: new Map(), lines: '', running: false, over: false });
  }

  send(m) { this.sendRaw({ seq: this.seq++, ...m }); }
  event(event, body = {}) { this.send({ type: 'event', event, body }); }
  say(output, category = 'stdout') { if (output) this.event('output', { category, output }); }

  async handle(m) {
    if (m.type !== 'request') return;
    const answer = (success, extra) => this.send({ type: 'response', request_seq: m.seq, command: m.command, success, ...extra });
    try {
      const f = this['on_' + m.command];
      if (!f) return answer(false, { message: 'REV cannot do this' });
      const body = await f.call(this, m.arguments || {});
      answer(true, { body });
      if (this.after) { const next = this.after; this.after = null; await next(); }
    } catch (e) {
      answer(false, { message: e.message, body: { error: { id: 1, format: e.message, showUser: m.command === 'launch' } } });
      if (m.command === 'launch') this.end();
    }
  }

  // ---- gdb ----

  ask(command) {
    if (!this.child || this.over) return Promise.reject(Error('the program is not running'));
    return new Promise((yes, no) => {
      this.waiting.set(String(this.token), { yes, no });
      this.child.stdin.write(`${this.token++}${command}\n`);
    });
  }

  take(text) {
    this.lines += text;
    for (let at; (at = this.lines.indexOf('\n')) >= 0;) {
      const line = this.lines.slice(0, at).replace(/\r$/, '');
      this.lines = this.lines.slice(at + 1);
      this.line(line);
    }
    // A question the program asks without ending the line.
    if (this.lines && this.running && !/^(\d*[\^*=~@&(]|\d+$)/.test(this.lines)) { this.say(this.lines); this.lines = ''; }
  }

  line(line) {
    if (/^\(gdb\) ?$/.test(line) || /^[~&]"/.test(line)) return;
    const r = RECORD.exec(line);
    if (!r) { this.say(line + '\n'); return; }
    // The program's last words may lack a line end, and so share a line with gdb's.
    if (r.index > 0) this.say(line.slice(0, r.index));
    const [, token, kind, rest] = r, about = rest ? read(rest.slice(1)) : {};
    if (kind[0] === '^') {
      const w = this.waiting.get(token);
      this.waiting.delete(token);
      if (w) kind === '^error' ? w.no(Error(about.msg || 'gdb could not do this')) : w.yes(about);
    } else if (kind === '=thread-group-started') this.pid = Number(about.pid);
    else if (kind === '=thread-group-exited') { this.pid = 0; this.code = parseInt(about['exit-code'] || '0', 8); }
    else if (kind === '*running') { this.running = true; this.forget(); }
    else if (kind === '*stopped') { this.running = false; this.stopped(about).catch(e => this.say(e.message + '\n', 'stderr')); }
  }

  forget() { this.refs = []; this.frames = []; }

  async stopped(about) {
    const why = about.reason || '';
    if (why.startsWith('exited')) {
      this.event('exited', { exitCode: this.code || 0 });
      return this.end();
    }
    const thread = Number(about['thread-id'] || 1);
    this.thread = thread;
    let reason = 'pause', text;
    if (why === 'breakpoint-hit' && about.bkptno === this.panic) {
      reason = 'exception';
      const at = await this.ask(`-data-evaluate-expression --thread ${thread} --frame 0 msg`);
      text = (/^0x\w+ (?:<.*?> )?"(.*)"/s.exec(at.value) || [0, 'the program cannot go on'])[1];
      this.panicked = text;
    } else if (why === 'breakpoint-hit') reason = 'breakpoint';
    else if (why === 'signal-received' && !this.pausing) { reason = 'exception'; text = about['signal-meaning'] || about['signal-name']; this.panicked = text; }
    else if (why === 'end-stepping-range' || why === 'function-finished') {
      reason = 'step';
      // Never stop inside REV's own code.
      if (!this.place(about.frame || {})) {
        const { stack } = await this.ask(`-stack-list-frames --thread ${thread}`);
        await this.ask(stack.some(f => this.place(f)) ? `-exec-finish --thread ${thread} --frame 0` : '-exec-continue');
        return;
      }
    }
    this.pausing = false;
    this.event('stopped', { reason, threadId: thread, allThreadsStopped: true, ...(text ? { text, description: 'Stopped by a mistake' } : {}) });
  }

  end() {
    if (this.over) return;
    this.over = true;
    for (const w of this.waiting.values()) w.no(Error('the program has ended'));
    this.waiting.clear();
    this.event('terminated');
    if (this.child) { this.child.stdin.end('-gdb-exit\n'); }
    // Windows keeps the program locked until gdb is gone.
    const dir = this.dir;
    this.dir = null;
    const clean = () => { if (dir) fs.rm(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }, () => { }); };
    if (this.child && this.child.exitCode === null) this.child.once('close', clean); else clean();
  }

  stop() {
    // First the program, as gdb cannot be reached while it runs on some systems.
    if (this.pid) { try { process.kill(this.pid); } catch { /* it just ended */ } }
    const child = this.child;
    this.end();
    if (child) setTimeout(() => { if (child.exitCode === null) child.kill(); }, 1500).unref();
  }

  /** The file and line in the source, or null for REV's own code. */
  place(frame) {
    const at = /rev-(\d+)\.rev$/.exec(frame.file || frame.fullname || '');
    return at && this.map.files[at[1]] ? { file: this.map.files[at[1]], line: Number(frame.line) } : null;
  }

  // ---- values ----

  async value(expression) {
    return (await this.ask(`-data-evaluate-expression ${this.where} ${quote(expression)}`)).value;
  }
  async number(expression) { return Number((await this.value(`(long long)(${expression})`)).split(' ')[0]); }

  async text(e) {
    const inside = await this.number(`${e}.cap`) < 0;
    const len = inside ? await this.number(`${e}.tag`) & 31 : await this.number(`${e}.len`);
    if (len < 0 || len > 2 ** 40) return '?';
    if (!len) return '""';
    const at = await this.number(inside ? `&${e}.buf` : `${e}.ptr`), most = Math.min(len, 4096);
    const { memory } = await this.ask(`-data-read-memory-bytes ${this.where} ${at} ${most}`);
    return JSON.stringify(Buffer.from(memory[0].contents, 'hex').toString()) + (len > most ? '…' : '');
  }

  /** How a value is shown, and a function that gives what is inside it. */
  async show(e, type) {
    const t = this.map.types[type];
    if (!t) return { value: '?', type };
    const part = (name, inner, of) => ({ name, expression: inner, type: of });
    const some = (count, of) => async () => Array.from({ length: Math.min(count, MOST) }, (_, i) => part(`[${i}]`, `${e}.ptr[${i}]`, of));
    switch (t.kind) {
      case 'int': case 'float': case 'bool': return { value: (await this.value(e)).replace(/ '.*$/s, ''), type: t.name };
      case 'str': return { value: await this.text(e), type: t.name };
      case 'task': return { value: 'a task', type: t.name };
      case 'array': return { value: `${t.len} items`, type: t.name, inside: some(t.len, t.of) };
      case 'list': {
        const [len, cap] = [await this.number(`${e}.len`), await this.number(`${e}.cap`)];
        if (len < 0 || len > 2 ** 40 || (cap && len > cap)) return { value: '?', type: t.name };
        return { value: len === 1 ? '1 item' : `${len} items`, type: t.name, inside: len ? some(len, t.of) : null };
      }
      case 'struct': return { value: t.name, type: t.name, inside: async () => t.fields.map(([name, of]) => part(name, `${e}.f_${name}`, of)) };
      case 'enum': {
        const tag = await this.number(`${e}.tag`), v = t.variants[tag - 1];
        if (!v) return { value: tag ? '?' : 'moved away', type: t.name };
        const fields = v[1].map((of, i) => part(String(i), `${e}.u.v${tag}.f${i}`, of));
        const shown = await Promise.all(fields.map(async f => (await this.show(f.expression, f.type)).value));
        const deep = fields.some(f => !['int', 'float', 'bool', 'str'].includes((this.map.types[f.type] || {}).kind));
        return { value: v[0] + (shown.length ? `(${shown.join(', ')})` : ''), type: t.name, inside: deep ? async () => fields : null };
      }
      case 'map': {
        const [len, cap] = [await this.number(`${e}.len`), await this.number(`${e}.cap`)];
        if (len < 0 || cap < len || cap > 2 ** 32) return { value: '?', type: t.name };
        return { value: `${len} entries`, type: t.name, inside: len ? async () => {
          const at = await this.number(`${e}.states`), out = [];
          const { memory } = await this.ask(`-data-read-memory-bytes ${this.where} ${at} ${Math.min(cap, 65536)}`);
          const states = Buffer.from(memory[0].contents, 'hex');
          for (let i = 0; i < states.length && out.length < MOST; i++) {
            if (states[i] === 1) out.push(part((await this.show(`${e}.keys[${i}]`, t.key)).value, `${e}.vals[${i}]`, t.value));
          }
          return out;
        } : null };
      }
    }
    return { value: '?', type: t.name };
  }

  /** Variables that have a value where this frame has stopped. */
  async locals(frame) {
    const func = this.map.funcs[frame.func];
    if (!func) return [];
    this.where = `--thread ${frame.thread} --frame ${frame.level}`;
    const { variables } = await this.ask(`-stack-list-variables ${this.where} --simple-values`);
    const out = new Map();
    for (const v of variables) {
      const about = func.vars[v.name];
      // An inner variable comes first and hides an outer one of the same name.
      if (!about || about.name.startsWith('__') || about.line >= frame.line || out.has(about.name)) continue;
      out.set(about.name, { name: about.name, expression: v.type.includes('*') ? `(*${v.name})` : v.name, type: about.type });
    }
    return [...out.values()].reverse();
  }

  // ---- what the editor asks ----

  async on_initialize() {
    return { supportsConfigurationDoneRequest: true, supportsTerminateRequest: true, supportsEvaluateForHovers: true, supportsExceptionInfoRequest: true, supportsSetVariable: true };
  }

  async on_launch(a) {
    if (!a.program) throw Error('Open a .rev file to debug.');
    const program = path.resolve(a.cwd || '', a.program), cwd = a.cwd || path.dirname(program);
    this.dir = fs.mkdtempSync(path.join(os.tmpdir(), 'rev-debug-'));
    const exe = path.join(this.dir, 'program' + (process.platform === 'win32' ? '.exe' : '')), map = path.join(this.dir, 'map.json');
    const built = await new Promise((done, fail) => {
      const c = spawn(this.rev, ['build', '--map', map, program, '-o', exe], { cwd, windowsHide: true });
      let err = '';
      c.stderr.on('data', d => err += d);
      c.on('error', e => fail(Error('REV could not be started: ' + e.message)));
      c.on('close', code => done(code === 0 ? null : err || `rev ended with ${code}`));
    });
    if (built) { this.say(built, 'stderr'); throw Error('The program has errors, so it was not started. They are in the debug console.'); }
    this.map = JSON.parse(fs.readFileSync(map, 'utf8'));
    this.map.files = this.map.files.map(f => path.resolve(cwd, f));
    this.stay = !!a.stopOnEntry;
    this.child = spawn(this.gdb, ['-q', '-nx', '--interpreter=mi3'], { cwd, windowsHide: true, env: { ...process.env, ...(a.env || {}) } });
    const ready = new Promise((yes, no) => {
      this.child.on('error', e => no(e.code === 'ENOENT' ? Error('Debugging needs gdb, which was not found. It comes with most GCC downloads; its folder must be on PATH, or set rev.gdb.') : e));
      this.child.on('spawn', yes);
    });
    this.child.stdout.setEncoding('utf8');
    this.child.stdout.on('data', d => this.take(d));
    // What the program writes to stderr. gdb's own start-up notes go there too.
    this.child.stderr.on('data', d => { if (this.pid) this.say(String(d), 'stderr'); });
    this.child.stdin.on('error', () => { });
    this.child.on('close', () => this.end());
    await ready;
    for (const s of ['confirm off', 'style enabled off', 'breakpoint pending off', 'print repeats 0']) await this.ask('-gdb-set ' + s);
    await this.ask('-gdb-set mi-async on').catch(() => { });
    await this.ask(`-file-exec-and-symbols ${quote(exe.replace(/\\/g, '/'))}`);
    await this.ask(`-interpreter-exec console ${quote('skip -gfi *program.c')}`);
    // gdb gets its commands on the input that the program would read from too.
    const input = a.input ? path.resolve(cwd, a.input) : process.platform === 'win32' ? 'NUL' : '/dev/null';
    await this.ask(`-exec-arguments ${[...(a.args || []).map(quote), '< ' + quote(input)].join(' ')}`);
    this.panic = (await this.ask('-break-insert rev_panic')).bkpt.number;
    this.after = async () => this.event('initialized');
  }

  async on_setBreakpoints(a) {
    const same = f => process.platform === 'win32' ? f.toLowerCase() : f;
    const file = same(path.resolve(a.source.path)), number = this.map.files.findIndex(f => same(f) === file);
    const wanted = a.breakpoints || [];
    if (number < 0) return { breakpoints: wanted.map(b => ({ verified: false, line: b.line, message: 'This file is not part of the program.' })) };
    const old = this.stops.get(file) || [];
    this.stops.set(file, []);
    if (old.length) await this.ask('-break-delete ' + old.join(' '));
    const out = [];
    for (const b of wanted) {
      try {
        const { bkpt } = await this.ask(`-break-insert --source rev-${number}.rev --line ${b.line}`);
        this.stops.get(file).push(bkpt.number);
        const at = bkpt.locations ? bkpt.locations[0] : bkpt;
        out.push({ verified: true, line: Number(at.line) || b.line });
      } catch { out.push({ verified: false, line: b.line, message: 'Nothing runs on this line.' }); }
    }
    return { breakpoints: out };
  }
  async on_setExceptionBreakpoints() { }

  async on_configurationDone() {
    this.after = async () => {
      if (this.stay) await this.ask('-break-insert --temporary ' + Object.keys(this.map.funcs).find(f => this.map.funcs[f].name === 'main'));
      await this.ask('-exec-run');
    };
  }

  async on_threads() {
    if (this.running) return { threads: [{ id: this.thread || 1, name: 'main' }] };
    const { threads } = await this.ask('-thread-info');
    return { threads: threads.map(t => ({ id: Number(t.id), name: t.id === '1' ? 'main' : `thread ${t.id}` })) };
  }

  async on_stackTrace(a) {
    const { stack } = await this.ask(`-stack-list-frames --thread ${a.threadId}`);
    const out = [];
    for (const f of stack) {
      const at = this.place(f);
      if (!at) continue;
      this.frames.push({ thread: a.threadId, level: f.level, func: f.func, line: at.line });
      const func = this.map.funcs[f.func];
      out.push({ id: this.frames.length, name: func ? func.name : f.func, line: at.line, column: 1, source: { name: path.basename(at.file), path: at.file } });
    }
    const from = a.startFrame || 0;
    return { stackFrames: out.slice(from, a.levels ? from + a.levels : undefined), totalFrames: out.length };
  }

  keep(frame, inside) { return this.refs.push({ frame, inside }); }

  async on_scopes(a) {
    const frame = this.frames[a.frameId - 1];
    return { scopes: [{ name: 'Variables', expensive: false, variablesReference: this.keep(frame, () => this.locals(frame)) }] };
  }

  async on_variables(a) {
    const ref = this.refs[a.variablesReference - 1];
    if (!ref) return { variables: [] };
    return this.alone(async () => {
      this.where = `--thread ${ref.frame.thread} --frame ${ref.frame.level}`;
      const out = [];
      for (const p of ref.parts = await ref.inside()) {
        const s = await this.show(p.expression, p.type).catch(() => ({ value: '?' }));
        out.push({ name: p.name, value: s.value, type: s.type, evaluateName: p.name, variablesReference: s.inside ? this.keep(ref.frame, s.inside) : 0 });
      }
      return { variables: out };
    });
  }

  /** Requests overlap, but `where` belongs to one of them at a time. */
  alone(f) { return this.queue = (this.queue || Promise.resolve()).catch(() => { }).then(f); }

  /** Finds `song.tags[2].name`. */
  async find(frame, text) {
    const steps = text.trim().match(/^[^\W\d]\w*|\.[^\W\d]\w*|\[\d+\]/gu);
    if (!steps || steps.join('') !== text.trim()) throw Error('Only names, fields and indexes, like songs[2].name');
    let at = (await this.locals(frame)).find(v => v.name === steps[0]);
    if (!at) throw Error(`There is no ${steps[0]} here`);
    for (const s of steps.slice(1)) {
      const v = await this.show(at.expression, at.type), name = s[0] === '.' ? s.slice(1) : s;
      const next = v.inside && (await v.inside()).find(p => p.name === name);
      if (!next) throw Error(`There is no ${s} in it`);
      at = next;
    }
    return at;
  }

  async on_evaluate(a) {
    const frame = this.frames[a.frameId - 1];
    if (!frame) throw Error('Pause the program first');
    return this.alone(async () => {
      const at = await this.find(frame, a.expression), s = await this.show(at.expression, at.type);
      return { result: s.value, type: s.type, variablesReference: s.inside ? this.keep(frame, s.inside) : 0 };
    });
  }

  async on_setVariable(a) {
    const ref = this.refs[a.variablesReference - 1], p = ref && ref.parts && ref.parts.find(p => p.name === a.name);
    const kind = p && this.map.types[p.type].kind;
    const fits = { int: /^-?\d+$/, float: /^-?\d+(\.\d+)?(e-?\d+)?$/, bool: /^(true|false)$/ }[kind];
    if (!fits) throw Error('Only numbers and true or false can be changed');
    if (!fits.test(a.value.trim())) throw Error(`This is not of type ${this.map.types[p.type].name}`);
    return this.alone(async () => {
      this.where = `--thread ${ref.frame.thread} --frame ${ref.frame.level}`;
      const value = a.value.trim();
      await this.value(`*(${p.type}*)&${p.expression} = ${kind === 'bool' ? Number(value === 'true') : value}`);
      return { value: (await this.show(p.expression, p.type)).value };
    });
  }

  async on_exceptionInfo() { return { exceptionId: this.panicked || 'panic', description: this.panicked, breakMode: 'always' }; }
  async step(command, a) { await this.ask(`${command} --thread ${a.threadId}`); }
  async on_next(a) { await this.step('-exec-next', a); }
  async on_stepIn(a) { await this.step('-exec-step', a); }
  async on_stepOut(a) { await this.ask(`-exec-finish --thread ${a.threadId} --frame 0`); }
  async on_continue() { await this.ask('-exec-continue'); return { allThreadsContinued: true }; }
  async on_pause() { this.pausing = true; await this.ask('-exec-interrupt --all').catch(() => this.ask('-exec-interrupt')); }
  async on_terminate() { this.stop(); }
  async on_disconnect() { this.stop(); }
}

module.exports = { Session, read };

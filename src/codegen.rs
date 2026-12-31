//! Typed tree to C.
//!
//! Every intermediate value gets its own C variable, in evaluation order. A
//! value that moves is owned by exactly one C variable at a time; moving out of
//! a Rev variable zeroes it, and dropping a zeroed value does nothing.

use crate::ast::{BinOp, UnOp};
use crate::diag::{quote, Source, Span};
use crate::check::show;
use crate::hir::*;
use crate::prove::{FuncProof, ProgramProof};
use std::collections::{BTreeSet, HashMap, HashSet};

const RUNTIME: &str = include_str!("../runtime/rev_rt.h");
const TAGS: &str = include_str!("../runtime/tags.h");

macro_rules! line {
    ($g:expr, $($t:tt)*) => {{
        let text = format!($($t)*);
        $g.out.push_str(&text);
        $g.out.push('\n');
    }};
}

struct Gen<'a> {
    p: &'a Program,
    src: &'a Source,
    f: &'a Func,
    fp: &'a FuncProof,
    out: String,
    /// Every list, struct, enum, Option and Result type the program uses.
    made: BTreeSet<Ty>,
    next: usize,
    /// Values to drop when leaving each open block.
    frames: Vec<Vec<String>>,
    /// How many frames were open around each enclosing loop's body.
    loops: Vec<usize>,
    /// Values to drop when the current statement (or part of one) is done.
    temps: Vec<Vec<String>>,
    /// Values already evaluated but not yet handed over, which `?` must drop.
    pending: Vec<String>,
    /// Bounds/overflow checks hoisted out of enclosing `ForRange` loops.
    hoisted_unchecked: HashSet<Span>,
    /// Precomputed loop-invariant base expressions, keyed by the `Add` span.
    hoisted_bases: HashMap<Span, (String, LocalId)>,
    /// Cached `T * restrict` pointers for lists hoisted out of `ForRange` loops.
    hoisted_ptrs: HashMap<LocalId, String>,
    /// Other C names for locals, while a loop body is written out several times.
    alias: HashMap<LocalId, String>,
    /// The last checked `x * c`, if nothing was written after it.
    scaled: Option<Scaled>,
    unsafe_depth: usize,
    /// Lines count from the start of their function (see parts.rs).
    /// For `rev run --live`: variables can move to a newer build of the program.
    live: bool,
    keeps: BTreeSet<Ty>,
    /// For `--debug`: notes the source line of all code, and leaves out what makes
    /// a program faster by moving its steps around.
    debug: bool,
    apart: bool,
    uses_net: bool,
    uses_ui: bool,
    surface: bool,
    draw: bool,
    web: bool,
    uses_compute: bool,
    uses_sound: bool,
    uses_pick: bool,
    uses_view: bool,
    uses_images: bool,
    spawn_wrappers: String,
}

/// A multiplication by a constant, whose check may still take in an addition.
struct Scaled {
    from: usize,
    to: usize,
    result: String,
    x: String,
    c: i128,
    positive: bool,
    fail: String,
}

struct HoistResult {
    unchecked: Vec<Span>,
    bases: Vec<Span>,
    ptrs: Vec<LocalId>,
}

struct HoistCand<'a> {
    list_id: LocalId,
    inv: Option<&'a Expr>,
    add_span: Option<Span>,
    index_span: Span,
    idx_span: Span,
}

/// A borrow whose indexes are evaluated but whose address is not yet taken.
enum Prepared {
    Ready(String),
    Field(Box<Prepared>, String),
    Index(Box<Prepared>, String, Span, Span, Option<usize>),
}

/// The C code of a program, in pieces.
pub struct Code {
    pub defs: String,
    pub runtime: String,
    pub images: &'static str,
    pub view: String,
    /// What is left: drawing on the GPU, sound and dialogs.
    pub compute: String,
    pub files: String,
    pub types: String,
    pub heads: String,
    pub spawn: String,
    /// Name, first line and C code of every function.
    pub bodies: Vec<(String, usize, String)>,
    pub start: String,
    pub main: String,
    /// For a debugger, as JSON. Empty unless asked for.
    pub map: String,
}

impl Code {
    fn text(&self) -> String {
        let Code { defs, runtime, images, view, compute, files, types, heads, spawn, start, .. } = self;
        let view = if view.is_empty() { String::new() } else { format!("{ENGINE_START}{view}{ENGINE_END}") };
        let bodies: String = self.bodies.iter().map(|b| b.2.as_str()).collect();
        format!(
            "{defs}{runtime}\n{images}\n{view}\n{compute}\nstatic const char *const rev_files[] = {{{files}}};\n{types}{heads}\n{spawn}\n{bodies}\n\
             int main(int argc, char **argv) {{\n    rev_start(argc, argv);\n    {start}\n    return rev_finish();\n}}\n")
    }
}

pub fn generate(p: &Program, src: &Source, proof: &ProgramProof, target: &str, live: bool) -> String {
    match pieces(p, src, proof, target, false, live, false) {
        Ok(code) => code.text(),
        Err(text) => text,
    }
}

/// C code in which a debugger finds the lines of the source, and a map that tells
/// it what variables and types look like. `files` are the names it will see.
pub fn debuggable(p: &Program, src: &Source, proof: &ProgramProof, files: &[String]) -> (String, String) {
    let Ok(mut code) = pieces(p, src, proof, "host", false, false, true) else { unreachable!("only OS targets are finished early") };
    for (_, first, text) in &mut code.bodies {
        let (mut out, mut at) = (String::new(), *first);
        for l in text.lines() {
            match l.strip_prefix(MARK) {
                Some(n) => at = n.parse().unwrap(),
                // Every line, as the C compiler would count on from the last one.
                None => out += &format!("#line {} {}\n{l}\n", at & 0xfffff, quote(&files[(at >> 20).min(files.len() - 1)])),
            }
        }
        *text = out + "#line 1 \"rev-runtime\"\n";
    }
    (format!("#define REV_DEBUG\n{}", code.text()), code.map)
}
const MARK: char = '\u{1}';

/// `Err` holds the finished code of an OS target.
pub fn pieces(p: &Program, src: &Source, proof: &ProgramProof, target: &str, apart: bool, live: bool, debug: bool) -> Result<Code, String> {
    let mut g = Gen {
        p,
        src,
        f: &p.funcs[0],
        fp: &proof.funcs[0],
        out: String::new(),
        made: BTreeSet::new(),
        next: 0,
        frames: vec![],
        loops: vec![],
        temps: vec![],
        pending: vec![],
        hoisted_unchecked: HashSet::new(),
        hoisted_bases: HashMap::new(),
        hoisted_ptrs: HashMap::new(),
        alias: HashMap::new(),
        scaled: None,
        unsafe_depth: 0,
        apart,
        live,
        debug,
        keeps: BTreeSet::new(),
        uses_net: false,
        uses_ui: false,
        surface: false,
        draw: false,
        web: false,
        uses_compute: false,
        uses_sound: false,
        uses_pick: false,
        uses_view: false,
        uses_images: false,
        spawn_wrappers: String::new(),
    };
    let mut bodies = vec![];
    for (idx, f) in p.funcs.iter().enumerate() {
        g.fp = &proof.funcs[idx];
        if apart { g.next = 0; }
        g.func(f);
        if !f.is_extern {
            bodies.push((fn_name(f), g.line_of(f.at), std::mem::take(&mut g.out)));
        }
    }
    g.types();
    let mut heads = String::new();
    for f in &p.funcs {
        if !f.is_extern {
            heads += &format!("{};\n", g.signature(f));
        } else {
            // Two packages may use the same C function.
            let head = format!("{};\n", g.extern_signature(f));
            if !heads.contains(&head) { heads += &head; }
        }
    }
    let main = &p.funcs[p.main];
    if target != "host" {
        let core = include_str!("../runtime/freestanding.h");
        let firmware = if target == "uefi" { include_str!("../runtime/uefi.h") } else { "" };
        let bodies: String = bodies.into_iter().map(|b| b.2).collect();
        return Err(format!("{core}\n{firmware}\n{}{heads}\n{bodies}\nvoid rev_entry(void) {{ {}(); }}\n",
                       g.out + &g.spawn_wrappers, fn_name(main)));
    }
    let start = match main.ret {
        Ty::Nothing => format!("{}();", fn_name(main)),
        _ => format!("{} r = {}();\n    if (r.tag == 2) return rev_failed(r.u.v2.f0);", g.ty_name(&main.ret), fn_name(main)),
    };
    let mut defs = String::new();
    if g.uses_net {
        defs.push_str("#define REV_NET\n");
    }
    if g.uses_ui {
        defs.push_str("#define REV_UI\n");
    }
    let runtime = if g.uses_ui {
        let mut desktop = include_str!("../runtime/desktop.h").to_owned();
        if g.web {
            defs.push_str("#define REV_WEBVIEW\n#define COBJMACROS\n");
            desktop.push_str(include_str!("../runtime/webview.h"));
        }
        if g.draw {
            defs.push_str("#define REV_DRAW\n");
            desktop.push_str(include_str!("../runtime/draw.h"));
        }
        if g.surface {
            defs.push_str("#define REV_SURFACE\n");
            desktop = desktop.replace("/* REV_SURFACE_IMPL */", include_str!("../runtime/surface.h"));
        }
        RUNTIME.replace("/* REV_DESKTOP */", &desktop)
    } else {
        RUNTIME.to_owned()
    };
    let images = if g.uses_images {
        defs.push_str("#define REV_IMAGES\n#define COBJMACROS\n");
        include_str!("../runtime/imaging.h")
    } else {
        ""
    };
    let view = if g.uses_view {
        defs.push_str("#define REV_VIEW\n#define COBJMACROS\n");
        if live { defs.push_str("#define REV_LIVE\n"); }
        if bodies.iter().any(|b| b.2.contains("rev_view_input(")) { defs.push_str("#define REV_TYPES\n"); }
        let engine = [include_str!("../runtime/paint.h"), include_str!("../runtime/font.h"), include_str!("../runtime/shape.h"), include_str!("../runtime/decode.h"),
            if cfg!(windows) { "" } else { include_str!("../runtime/emoji.h") }].concat();
        include_str!("../runtime/view.h").replace("/* REV_PAINT */", &engine).replace("/* REV_UNIX */", if cfg!(windows) { "" } else { include_str!("../runtime/unix.h") })
            .replace("/* REV_UIA */", if cfg!(windows) { include_str!("../runtime/uia.h") } else { "" })
            .replace("/* REV_X11 */", &if cfg!(windows) { String::new() } else { include_str!("../runtime/x11.h").replace("/* REV_TYPING */", include_str!("../runtime/typing.h")) })
            .replace("/* REV_LIVE_IMPL */", if live { include_str!("../runtime/live.h") } else { "" }).replace("/* REV_PICTURE */", &[TAGS, include_str!("../runtime/picture.h")].concat())
    } else {
        String::new()
    };
    let mut compute = String::new();
    if g.uses_compute {
        defs.push_str("#define REV_COMPUTE\n");
        compute += include_str!("../runtime/compute.h");
    }
    if g.uses_sound {
        defs.push_str("#define REV_SOUND\n");
        if g.uses_view { defs.push_str("#define REV_SOUND_APP\n"); }
        compute += TAGS;
        compute += include_str!("../runtime/sound.h");
    }
    if g.uses_pick {
        defs.push_str("#define REV_PICK\n");
        compute += include_str!("../runtime/pick.h");
    }
    let map = if debug { g.map() } else { String::new() };
    Ok(Code {
        defs, runtime, images, view, compute, heads, bodies, start,
        files: src.file_names().take(2048).map(c_string).collect::<Vec<_>>().join(", "),
        types: g.out,
        map,
        spawn: g.spawn_wrappers,
        main: fn_name(main),
    })
}

const ENGINE_START: &str = "/* REV_ENGINE */\n";
const ENGINE_END: &str = "/* REV_ENGINE_END */\n";

/// Panics go to the file that has `main`, which knows the names of the source files.
pub const HOOK: &str = "__attribute__((cold, noreturn)) void rev_app_panic(const char *msg, int line, int col);\n#define rev_panic rev_app_panic\n";
pub const NO_FILES: &str = "static const char *const rev_files[] = {\"\"};\n";
pub const OTHER_FILES: &str = "extern const rvw_file rvw_files[];\n";

pub fn engine_file(flags: &str, view: &str) -> String {
    format!("{flags}{}\n{NO_FILES}#undef REV_API\n#define REV_API\n{view}", RUNTIME.replace("/* REV_PANIC_HOOK */", HOOK))
}

/// Takes the drawing engine out of a program's C code, as it is the same for
/// every app and slow to compile. Gives the engine and the rest as two files.
/// `files` is the table of bundled files, which belongs to the program.
pub fn split(code: &str, files: &str) -> Option<(String, String)> {
    let (before, rest) = code.split_once(ENGINE_START)?;
    let (engine, after) = rest.split_once(ENGINE_END)?;
    let flags: String = before.lines().filter(|l| ["#define REV_VIEW", "#define COBJMACROS", "#define REV_TYPES", "#define REV_INSPECT", "#define REV_LIVE"].contains(l))
        .map(|l| format!("{l}\n")).collect();
    let calls: String = engine.lines().filter_map(|l| l.strip_prefix("REV_API ")).filter_map(|l| l.split_once(") {"))
        .map(|(head, _)| format!("{head});\n")).collect();
    let engine = engine_file(&flags, &engine.replace(files, OTHER_FILES));
    // Without the engine the program needs none of the Windows headers it uses.
    let program = format!(
        "{}\n{calls}void rev_app_panic(const char *msg, int line, int col) {{ rev_panic(msg, line, col); }}\n\
         typedef struct {{ const char *name; const unsigned char *data, *end; }} rvw_file;\n{}{after}",
        before.replace("#define REV_VIEW\n", ""), files.replace("static const rvw_file", "const rvw_file"));
    Some((engine, program))
}

fn fn_name(f: &Func) -> String {
    if f.is_extern { f.name.rsplit('.').next().unwrap().into() } else { format!("rv_{}", c_name(&f.name)) }
}

/// `greet.word` as part of a C name. No name in a program starts with a digit.
fn c_name(n: &str) -> String {
    if n.contains('.') { format!("0{}", n.replace('.', "_0_")) } else { n.into() }
}

pub fn c_string(s: &str) -> String {
    let mut out = String::from("\"");
    for b in s.bytes() {
        match b {
            b'"' | b'\\' => {
                out.push('\\');
                out.push(b as char);
            }
            b' '..=b'~' => out.push(b as char),
            _ => out += &format!("\\{b:03o}"),
        }
    }
    out + "\""
}

impl<'a> Gen<'a> {
    // ---- types ----

    fn map(&self) -> String {
        let list = |items: Vec<String>| format!("[{}]", items.join(","));
        let object = |items: Vec<String>| format!("{{{}}}", items.join(","));
        let c = |t: &Ty| quote(&self.ty_name(t));
        let mut all = self.made.clone();
        all.insert(Ty::List(Box::new(Ty::Str)));
        for f in &self.p.funcs { all.extend(f.locals.iter().map(|l| l.ty.clone())); }
        for t in self.made.iter() { all.extend(self.parts(t)); }
        for t in self.made.iter() {
            match t {
                Ty::List(t) | Ty::Array(t, _) | Ty::Task(t) => { all.insert((**t).clone()); }
                Ty::Map(k, v) => all.extend([(**k).clone(), (**v).clone()]),
                _ => {}
            }
        }
        let types = all.iter().filter(|t| !matches!(t, Ty::Error | Ty::Nothing)).map(|t| {
            let what = match t {
                Ty::Int(_) => r#""kind":"int""#.into(),
                Ty::Float(_) => r#""kind":"float""#.into(),
                Ty::Bool => r#""kind":"bool""#.into(),
                Ty::Str => r#""kind":"str""#.into(),
                Ty::List(i) => format!(r#""kind":"list","of":{}"#, c(i)),
                Ty::Array(i, n) => format!(r#""kind":"array","of":{},"len":{n}"#, c(i)),
                Ty::Map(k, v) => format!(r#""kind":"map","key":{},"value":{}"#, c(k), c(v)),
                Ty::Task(_) => r#""kind":"task""#.into(),
                _ => match self.variants(t) {
                    Some(v) => format!(r#""kind":"enum","variants":{}"#, list(v.iter()
                        .map(|v| format!("[{},{}]", quote(&v.name), list(v.values.iter().map(c).collect()))).collect())),
                    None => {
                        let Ty::Struct(i) = t else { unreachable!() };
                        format!(r#""kind":"struct","fields":{}"#, list(self.p.structs[*i].fields.iter()
                            .map(|f| format!("[{},{}]", quote(&f.0), c(&f.1))).collect()))
                    }
                },
            };
            format!(r#"{}:{{"name":{},{what}}}"#, c(t), quote(&show(&self.p.structs, t)))
        }).collect();
        let funcs = self.p.funcs.iter().filter(|f| !f.is_extern).map(|f| {
            let vars = f.locals.iter().enumerate().filter(|l| !matches!(l.1.ty, Ty::Error | Ty::Nothing)).map(|(id, l)| {
                let at = if f.params.contains(&id) { 0 } else { self.src.pos(l.span.lo).0 };
                format!(r#"{}:{{"name":{},"type":{},"line":{at}}}"#, quote(&format!("v{id}_{}", l.name)), quote(&l.name), c(&l.ty))
            }).collect();
            format!(r#"{}:{{"name":{},"vars":{}}}"#, quote(&fn_name(f)), quote(&f.name), object(vars))
        }).collect();
        format!(r#"{{"files":{},"types":{},"funcs":{}}}"#, list(self.src.file_names().map(quote).collect()), object(types), object(funcs))
    }

    /// The code after this comes from here in the source.
    fn mark(&mut self, span: Span) {
        if self.debug { line!(self, "{MARK}{}", self.line_of(span)); }
    }

    fn ty(&mut self, t: &Ty) -> String {
        match t {
            Ty::List(inner) | Ty::Array(inner, _) | Ty::Option(inner) | Ty::Result(inner) | Ty::Task(inner) => {
                self.ty(inner);
                self.made.insert(t.clone());
            }
            Ty::Map(k, v) => {
                self.ty(k);
                self.ty(v);
                self.made.insert(t.clone());
            }
            _ => {}
        }
        self.ty_name(t)
    }

    fn ty_name(&self, t: &Ty) -> String {
        match t {
            Ty::Int(i) => format!("{}int{}_t", if i.signed { "" } else { "u" }, i.bits),
            Ty::Float(32) => "float".into(),
            Ty::Float(_) => "double".into(),
            Ty::Bool => "bool".into(),
            Ty::Str => "rev_str".into(),
            Ty::List(t) => format!("L_{}", self.ty_name(t)),
            Ty::Array(t, n) => format!("A_{n}_{}", self.ty_name(t)),
            Ty::Map(k, v) => format!("M_{}_{}", self.ty_name(k), self.ty_name(v)),
            Ty::Option(t) => format!("O_{}", self.ty_name(t)),
            Ty::Result(t) => format!("R_{}", self.ty_name(t)),
            Ty::Task(t) => format!("T_{}", self.ty_name(t)),
            Ty::Struct(i) => format!("rs_{}", c_name(&self.p.structs[*i].name)),
            Ty::Nothing => "void".into(),
            Ty::Error => unreachable!("errors stop compilation before codegen"),
        }
    }

    fn moves(&self, t: &Ty) -> bool {
        moves(&self.p.structs, t)
    }

    fn drop_fn(&self, t: &Ty) -> String {
        if *t == Ty::Str { "rev_drop_str".into() } else { format!("drop_{}", self.ty_name(t)) }
    }

    /// C code for a copy of the value stored at the C place `at`.
    fn clone_of(&self, t: &Ty, at: &str) -> String {
        match t {
            t if !self.moves(t) => at.into(),
            Ty::Str => format!("rev_clone_str(&{at})"),
            t => format!("clone_{}(&{at})", self.ty_name(t)),
        }
    }

    fn variants(&self, t: &Ty) -> Option<Vec<Variant>> {
        variants(&self.p.structs, t)
    }

    /// Types stored directly inside this one, so C must define them first.
    fn parts(&self, t: &Ty) -> Vec<Ty> {
        match (t, self.variants(t)) {
            (_, Some(v)) => v.into_iter().flat_map(|v| v.values).collect(),
            (Ty::Struct(i), _) => self.p.structs[*i].fields.iter().map(|f| f.1.clone()).collect(),
            _ => vec![],
        }
    }

    /// Emits type definitions and their drop, clone and push helpers.
    fn types(&mut self) {
        for i in 0..self.p.structs.len() {
            self.made.insert(Ty::Struct(i));
            for t in self.parts(&Ty::Struct(i)) {
                self.ty(&t);
            }
        }
        let all: Vec<Ty> = self.made.iter().cloned().collect();
        let texts = Ty::List(Box::new(Ty::Str)); // defined by the runtime
        for t in all.iter().filter(|t| **t != texts) {
            line!(self, "typedef struct {0} {0};", self.ty_name(t));
        }
        let mut done = BTreeSet::from([texts]);
        for t in &all {
            self.define(t, &mut done);
        }
        let owners: Vec<Ty> = all.into_iter().filter(|t| self.moves(t)).collect();
        for t in &owners {
            let n = self.ty_name(t);
            line!(self, "REV_FN void drop_{n}({n} *v);\nREV_FN {n} clone_{n}(const {n} *v);");
        }
        for t in &owners {
            self.helpers(t);
        }
        let keeps: Vec<Ty> = self.keeps.iter().cloned().collect();
        for t in &keeps {
            let n = self.ty_name(t);
            line!(self, "REV_FN void keep_{n}(rev_keep *k, {n} *v);\nstatic void live_{n}(rev_keep *k, void *v);");
        }
        for t in &keeps {
            self.keep(t);
        }
    }

    /// Whether a variable of this type can be carried over by `rev run --live`.
    /// Notes the types in it, whose helpers are then written.
    fn keepable(&mut self, t: &Ty) -> bool {
        let (mut all, mut left) = (BTreeSet::new(), vec![t.clone()]);
        while let Some(t) = left.pop() {
            if matches!(t, Ty::Task(_) | Ty::Nothing | Ty::Error) { return false; }
            if !all.insert(t.clone()) { continue; }
            match &t {
                Ty::List(t) | Ty::Array(t, _) => left.push((**t).clone()),
                Ty::Map(k, v) => left.extend([(**k).clone(), (**v).clone()]),
                _ => left.extend(self.parts(&t)),
            }
        }
        for t in &all { self.ty(t); }
        self.keeps.extend(all);
        true
    }

    /// Everything about a type that decides whether an old value still fits it.
    fn shape(&self, t: &Ty, seen: &mut Vec<usize>) -> String {
        let mut all = |ts: Vec<&Ty>| ts.into_iter().map(|t| self.shape(t, seen)).collect::<Vec<_>>().join(",");
        match t {
            Ty::List(t) => format!("[{}]", self.shape(t, seen)),
            Ty::Array(t, n) => format!("[{};{n}]", self.shape(t, seen)),
            Ty::Map(k, v) => format!("map({})", all(vec![k, v])),
            Ty::Option(t) => format!("option({})", self.shape(t, seen)),
            Ty::Result(t) => format!("result({})", self.shape(t, seen)),
            Ty::Struct(i) => {
                let s = &self.p.structs[*i];
                if seen.contains(i) { return s.name.clone(); }
                seen.push(*i);
                let fields: Vec<String> = s.fields.iter().map(|f| format!("{}:{}", f.0, self.shape(&f.1, seen))).collect();
                let kinds: Vec<String> = s.variants.iter()
                    .map(|v| format!("{}({})", v.name, v.values.iter().map(|t| self.shape(t, seen)).collect::<Vec<_>>().join(","))).collect();
                format!("{}{{{};{}}}", s.name, fields.join(","), kinds.join(","))
            }
            t => self.ty_name(t),
        }
    }

    /// Writes a value to bytes or reads it back, depending on `k->load`. A value that
    /// could not be read is left empty, so that it can still be dropped.
    fn keep(&mut self, t: &Ty) {
        let n = self.ty_name(t);
        line!(self, "REV_FN void keep_{n}(rev_keep *k, {n} *v) {{");
        match t {
            Ty::Int(_) | Ty::Float(_) => line!(self, "    rev_keep_raw(k, v, sizeof *v);"),
            Ty::Bool => line!(self, "    rev_keep_bool(k, v);"),
            Ty::Str => line!(self, "    rev_keep_str(k, v);"),
            Ty::Array(item, len) => line!(self, "    for (int64_t i = 0; i < {len}; i++) keep_{}(k, &v->ptr[i]);", self.ty_name(item)),
            Ty::List(item) => {
                let it = self.ty_name(item);
                line!(self, "    int64_t n = rev_keep_len(k, k->load ? 0 : v->len);");
                line!(self, "    if (!k->load) {{ for (int64_t i = 0; i < n; i++) keep_{it}(k, &v->ptr[i]); return; }}");
                line!(self, "    *v = ({n}){{0}};\n    if (!n) return;");
                line!(self, "    v->ptr = ({it} *)rev_alloc(n, sizeof({it})); v->cap = n;");
                line!(self, "    for (int64_t i = 0; i < n && !k->bad; i++) {{ memset(&v->ptr[i], 0, sizeof({it})); keep_{it}(k, &v->ptr[i]); v->len++; }}");
            }
            Ty::Map(key, val) => {
                let (a, b) = (self.ty_name(key), self.ty_name(val));
                line!(self, "    int64_t n = rev_keep_len(k, k->load ? 0 : v->len);");
                line!(self, "    if (!k->load) {{ for (int64_t i = 0; i < v->cap; i++) if (v->states[i] == 1) {{ keep_{a}(k, &v->keys[i]); keep_{b}(k, &v->vals[i]); }} return; }}");
                line!(self, "    *v = ({n}){{0}};");
                line!(self, "    for (int64_t i = 0; i < n && !k->bad; i++) {{\n        {a} x; {b} y;\n        memset(&x, 0, sizeof x); memset(&y, 0, sizeof y);");
                line!(self, "        keep_{a}(k, &x); keep_{b}(k, &y);\n        map_set_{n}(v, x, y);\n    }}");
            }
            _ => {
                if let Some(all) = self.variants(t) {
                    line!(self, "    rev_keep_raw(k, &v->tag, 1);");
                    line!(self, "    if (v->tag < 1 || v->tag > {}) {{ v->tag = 0; k->bad = true; return; }}", all.len());
                    for (i, v) in all.iter().enumerate() {
                        for (j, t) in v.values.iter().enumerate() {
                            line!(self, "    if (v->tag == {0}) keep_{1}(k, &v->u.v{0}.f{j});", i + 1, self.ty_name(t));
                        }
                    }
                } else if let Ty::Struct(i) = t {
                    let fields = &self.p.structs[*i].fields;
                    if fields.is_empty() { line!(self, "    uint8_t none = 0;\n    rev_keep_raw(k, &none, 1);"); }
                    for f in fields {
                        line!(self, "    keep_{}(k, &v->f_{});", self.ty_name(&f.1), f.0);
                    }
                }
            }
        }
        let drop = |at: &str| if self.moves(t) { format!("{}({at}); ", self.drop_fn(t)) } else { String::new() };
        let (new, old) = (drop("&x"), drop("to"));
        line!(self, "}}\nstatic void live_{n}(rev_keep *k, void *v) {{\n    {n} *to = ({n} *)v, x;");
        line!(self, "    if (!k->load) {{ keep_{n}(k, to); return; }}\n    memset(&x, 0, sizeof x);\n    keep_{n}(k, &x);");
        line!(self, "    if (k->bad || k->at != k->len) {{ {new}return; }}\n    {old}*to = x;\n}}");
    }

    /// Tells the window which variables outlive an edit: every `var` and `mut` that
    /// the app uses and that is older than its loop. `body` is the C code of that loop.
    fn live_vars(&mut self, before: &str, body: &str) -> String {
        let words = |s: &str| s.split(|c: char| !(c.is_ascii_alphanumeric() || c == '_')).map(String::from).collect::<HashSet<_>>();
        let (made, used) = (words(before), words(body));
        let (mut rows, mut n) = (String::new(), 0);
        for (id, l) in self.f.locals.iter().enumerate() {
            let c = self.local(id);
            if !matches!(l.kind, LocalKind::Var | LocalKind::Mut) || !made.contains(&c) || !used.contains(&c) || !self.keepable(&l.ty) { continue; }
            let at = if self.by_pointer(l) { c } else { format!("&{c}") };
            n += 1;
            let shape = crate::diag::number(self.shape(&l.ty, &mut vec![]).as_bytes());
            rows += &format!("{{{}, UINT64_C({shape}), {at}, live_{}}}, ", c_string(&format!("{}.{}", self.f.name, l.name)), self.ty_name(&l.ty));
        }
        let t = self.fresh();
        if n == 0 { "rev_view_live(NULL, 0);\n".into() } else { format!("rev_live_var {t}[] = {{{rows}}};\nrev_view_live({t}, {n});\n") }
    }

    fn define(&mut self, t: &Ty, done: &mut BTreeSet<Ty>) {
        if !self.made.contains(t) || !done.insert(t.clone()) {
            return;
        }
        for p in self.parts(t) {
            self.define(&p, done);
        }
        line!(self, "struct {} {{", self.ty_name(t));
        if let Ty::List(item) = t {
            line!(self, "    {} *ptr; int64_t len, cap;", self.ty_name(item));
        } else if let Ty::Array(item, n) = t {
            line!(self, "    {} ptr[{n}];", self.ty_name(item));
        } else if let Ty::Task(ret) = t {
            let rt = if **ret == Ty::Nothing { "int".into() } else { self.ty_name(ret) };
            line!(self, "    void *handle; {rt} *res;");
        } else if let Ty::Map(k, v) = t {
            line!(
                self,
                "    uint8_t *states; {} *keys; {} *vals; int64_t len, cap, used;",
                self.ty_name(k),
                self.ty_name(v)
            );
        } else if let Some(all) = self.variants(t) {
            // Tag 0 is the zeroed state left behind by a move.
            line!(self, "    uint8_t tag;");
            if all.iter().any(|v| !v.values.is_empty()) {
                line!(self, "    union {{");
                for (i, v) in all.iter().enumerate().filter(|v| !v.1.values.is_empty()) {
                    let fields: Vec<String> =
                        v.values.iter().enumerate().map(|(k, t)| format!("{} f{k};", self.ty_name(t))).collect();
                    line!(self, "        struct {{ {} }} v{};", fields.join(" "), i + 1);
                }
                line!(self, "    }} u;");
            }
        } else if let Ty::Struct(i) = t {
            for f in &self.p.structs[*i].fields {
                line!(self, "    {} f_{};", self.ty_name(&f.1), f.0);
            }
        }
        line!(self, "}};");
    }

    fn helpers(&mut self, t: &Ty) {
        let n = self.ty_name(t);
        let p = self.p;
        if let Some(all) = self.variants(t) {
            line!(self, "REV_FN void drop_{n}({n} *v) {{");
            for (i, v) in all.iter().enumerate() {
                for (k, t) in v.values.iter().enumerate().filter(|v| moves(&p.structs, v.1)) {
                    line!(self, "    if (v->tag == {0}) {1}(&v->u.v{0}.f{k});", i + 1, self.drop_fn(t));
                }
            }
            line!(self, "}}\nREV_FN {n} clone_{n}(const {n} *v) {{\n    {n} r = *v;");
            for (i, v) in all.iter().enumerate() {
                for (k, t) in v.values.iter().enumerate().filter(|v| moves(&p.structs, v.1)) {
                    let at = format!("u.v{}.f{k}", i + 1);
                    line!(self, "    if (v->tag == {}) r.{at} = {};", i + 1, self.clone_of(t, &format!("v->{at}")));
                }
            }
            line!(self, "    return r;\n}}");
            return;
        }
        match t {
            Ty::Struct(i) => {
                let s = &p.structs[*i];
                line!(self, "REV_FN void drop_{n}({n} *v) {{");
                for f in s.fields.iter().filter(|f| moves(&p.structs, &f.1)) {
                    line!(self, "    {}(&v->f_{});", self.drop_fn(&f.1), f.0);
                }
                line!(self, "}}\nREV_FN {n} clone_{n}(const {n} *v) {{\n    {n} r;");
                for f in &s.fields {
                    line!(self, "    r.f_{} = {};", f.0, self.clone_of(&f.1, &format!("v->f_{}", f.0)));
                }
                line!(self, "    return r;\n}}");
            }
            Ty::Array(item, len) => {
                let _it = self.ty_name(item);
                line!(self, "REV_FN void drop_{n}({n} *v) {{");
                if self.moves(item) {
                    line!(self, "    for (int64_t i = 0; i < {len}; i++) {}(&v->ptr[i]);", self.drop_fn(item));
                }
                line!(self, "}}\nREV_FN {n} clone_{n}(const {n} *v) {{\n    {n} r;");
                line!(self, "    for (int64_t i = 0; i < {len}; i++) r.ptr[i] = {};", self.clone_of(item, "v->ptr[i]"));
                line!(self, "    return r;\n}}");
            }
            Ty::Task(ret) => {
                let rt = if **ret == Ty::Nothing { "int".into() } else { self.ty_name(ret) };
                line!(self, "REV_FN void drop_{n}({n} *v) {{");
                line!(self, "    if (v->handle) {{");
                line!(self, "        rev_thread_join(v->handle);");
                if **ret != Ty::Nothing && self.moves(ret) {
                    line!(self, "        {}(v->res);", self.drop_fn(ret));
                }
                line!(self, "        rev_free(v->res, 1, sizeof({rt}));");
                line!(self, "        v->handle = NULL; v->res = NULL;");
                line!(self, "    }}\n}}");
                line!(self, "REV_FN {n} clone_{n}(const {n} *v) {{ (void)v; rev_panic(\"cannot clone a running task\", 0, 0); return ({n}){{0}}; }}");
            }
            Ty::List(item) => {
                let it = self.ty_name(item);
                line!(self, "REV_FN void drop_{n}({n} *v) {{");
                if self.moves(item) {
                    line!(self, "    for (int64_t i = 0; i < v->len; i++) {}(&v->ptr[i]);", self.drop_fn(item));
                }
                line!(self, "    if (v->cap) rev_free(v->ptr, v->cap, sizeof({it}));\n}}");
                line!(self, "REV_FN {n} new_{n}(int64_t len) {{");
                line!(self, "    return ({n}){{rev_alloc(len, sizeof({it})), len, len}};\n}}");
                line!(self, "REV_FN {n} clone_{n}(const {n} *v) {{");
                line!(self, "    if (!v->len) return ({n}){{0}};\n    {n} r = new_{n}(v->len);");
                line!(self, "    for (int64_t i = 0; i < v->len; i++) r.ptr[i] = {};", self.clone_of(item, "v->ptr[i]"));
                line!(self, "    return r;\n}}");
                line!(self, "static __attribute__((cold, noinline, unused)) void grow_{n}({n} *v) {{");
                line!(self, "    int64_t cap = v->cap ? v->cap * 2 : 4;");
                line!(self, "    v->ptr = rev_grow(v->ptr, v->len, v->cap, cap, sizeof({it}));\n    v->cap = cap;\n}}");
                line!(self, "REV_FN void push_{n}({n} *v, {it} x) {{");
                line!(self, "    if (REV_UNLIKELY(v->len == v->cap)) grow_{n}(v);");
                line!(self, "    v->ptr[v->len++] = x;\n}}");
                line!(self, "REV_FN void reserve_{n}({n} *v, int64_t need) {{");
                line!(self, "    if (need > v->cap) {{");
                line!(self, "        int64_t cap = v->cap && v->cap <= INT64_MAX / 2 && v->cap * 2 > need ? v->cap * 2 : need;");
                line!(self, "        v->ptr = rev_grow(v->ptr, v->len, v->cap, cap, sizeof({it}));\n        v->cap = cap;\n    }}\n}}");
                line!(self, "REV_FN void clear_{n}({n} *v) {{");
                if self.moves(item) {
                    line!(self, "    for (int64_t i = 0; i < v->len; i++) {}(&v->ptr[i]);", self.drop_fn(item));
                }
                line!(self, "    v->len = 0;\n}}");
                line!(self, "REV_FN void reverse_{n}({n} *v) {{");
                line!(self, "    for (int64_t i = 0, j = v->len - 1; i < j; i++, j--) {{");
                line!(self, "        {it} tmp = v->ptr[i]; v->ptr[i] = v->ptr[j]; v->ptr[j] = tmp;\n    }}\n}}");
                if matches!(**item, Ty::Int(_) | Ty::Float(_) | Ty::Bool | Ty::Str) {
                    let lt = if **item == Ty::Str { "rev_str_cmp(a, b) < 0" } else { "a < b" };
                    line!(self, "REV_FN bool lt_{n}({it} a, {it} b) {{ return {lt}; }}");
                    line!(self, "static __attribute__((unused)) void sort_rec_{n}({it} *p, int64_t lo, int64_t hi) {{");
                    line!(self, "    while (hi - lo > 16) {{");
                    line!(self, "        int64_t mid = lo + (hi - lo) / 2;");
                    line!(self, "        if (lt_{n}(p[mid], p[lo])) {{ {it} t = p[lo]; p[lo] = p[mid]; p[mid] = t; }}");
                    line!(self, "        if (lt_{n}(p[hi], p[lo])) {{ {it} t = p[lo]; p[lo] = p[hi]; p[hi] = t; }}");
                    line!(self, "        if (lt_{n}(p[hi], p[mid])) {{ {it} t = p[mid]; p[mid] = p[hi]; p[hi] = t; }}");
                    line!(self, "        {it} piv = p[mid]; int64_t i = lo, j = hi;");
                    line!(self, "        for (;;) {{");
                    line!(self, "            while (lt_{n}(p[i], piv)) i++;");
                    line!(self, "            while (lt_{n}(piv, p[j])) j--;");
                    line!(self, "            if (i >= j) break;");
                    line!(self, "            {it} t = p[i]; p[i] = p[j]; p[j] = t; i++; j--;");
                    line!(self, "        }}");
                    line!(self, "        if (j - lo < hi - j) {{ sort_rec_{n}(p, lo, j); lo = j + 1; }}");
                    line!(self, "        else {{ sort_rec_{n}(p, j + 1, hi); hi = j; }}");
                    line!(self, "    }}");
                    line!(self, "    for (int64_t i = lo + 1; i <= hi; i++) {{");
                    line!(self, "        {it} k = p[i]; int64_t j = i - 1;");
                    line!(self, "        while (j >= lo && lt_{n}(k, p[j])) {{ p[j + 1] = p[j]; j--; }}");
                    line!(self, "        p[j + 1] = k;");
                    line!(self, "    }}");
                    line!(self, "}}");
                    line!(self, "REV_FN void sort_{n}({n} *v) {{ if (v->len > 1) sort_rec_{n}(v->ptr, 0, v->len - 1); }}");
                }
            }
            Ty::Map(k, v) => {
                let kt = self.ty_name(k);
                let vt = self.ty_name(v);
                let hash_expr = if **k == Ty::Str { "rev_hash_str(k)" } else { "rev_hash_u64((uint64_t)k)" };
                let eq_expr = if **k == Ty::Str { "rev_str_eq(a, b)" } else { "a == b" };
                line!(self, "REV_FN uint64_t hash_{n}({kt} k) {{ return {hash_expr}; }}");
                line!(self, "REV_FN bool eq_{n}({kt} a, {kt} b) {{ return {eq_expr}; }}");
                line!(self, "REV_FN void drop_{n}({n} *m) {{");
                line!(self, "    if (!m->cap) return;");
                if self.moves(k) || self.moves(v) {
                    line!(self, "    for (int64_t i = 0; i < m->cap; i++) if (m->states[i] == 1) {{");
                    if self.moves(k) {
                        line!(self, "        {}(&m->keys[i]);", self.drop_fn(k));
                    }
                    if self.moves(v) {
                        line!(self, "        {}(&m->vals[i]);", self.drop_fn(v));
                    }
                    line!(self, "    }}");
                }
                line!(self, "    rev_free(m->states, m->cap, 1);");
                line!(self, "    rev_free(m->keys, m->cap, sizeof({kt}));");
                line!(self, "    rev_free(m->vals, m->cap, sizeof({vt}));");
                line!(self, "}}");
                line!(self, "REV_FN void map_rehash_{n}({n} *m, int64_t new_cap) {{");
                line!(self, "    uint8_t *ns = (uint8_t *)rev_alloc(new_cap, 1);");
                line!(self, "    memset(ns, 0, (size_t)new_cap);");
                line!(self, "    {kt} *nk = ({kt} *)rev_alloc(new_cap, sizeof({kt}));");
                line!(self, "    {vt} *nv = ({vt} *)rev_alloc(new_cap, sizeof({vt}));");
                line!(self, "    uint64_t mask = (uint64_t)(new_cap - 1);");
                line!(self, "    for (int64_t i = 0; i < m->cap; i++) if (m->states[i] == 1) {{");
                line!(self, "        uint64_t idx = hash_{n}(m->keys[i]) & mask;");
                line!(self, "        while (ns[idx] == 1) idx = (idx + 1) & mask;");
                line!(self, "        ns[idx] = 1; nk[idx] = m->keys[i]; nv[idx] = m->vals[i];");
                line!(self, "    }}");
                line!(self, "    if (m->cap) {{");
                line!(self, "        rev_free(m->states, m->cap, 1);");
                line!(self, "        rev_free(m->keys, m->cap, sizeof({kt}));");
                line!(self, "        rev_free(m->vals, m->cap, sizeof({vt}));");
                line!(self, "    }}");
                line!(self, "    m->states = ns; m->keys = nk; m->vals = nv; m->cap = new_cap; m->used = m->len;");
                line!(self, "}}");
                line!(self, "REV_FN {n} clone_{n}(const {n} *m) {{");
                line!(self, "    if (!m->len) return ({n}){{0}};");
                line!(self, "    {n} r = {{0}};");
                line!(self, "    int64_t cap = 8; while (cap * 3 < m->len * 4) cap *= 2;");
                line!(self, "    r.states = (uint8_t *)rev_alloc(cap, 1); memset(r.states, 0, (size_t)cap);");
                line!(self, "    r.keys = ({kt} *)rev_alloc(cap, sizeof({kt}));");
                line!(self, "    r.vals = ({vt} *)rev_alloc(cap, sizeof({vt}));");
                line!(self, "    r.cap = cap; uint64_t mask = (uint64_t)(cap - 1);");
                line!(self, "    for (int64_t i = 0; i < m->cap; i++) if (m->states[i] == 1) {{");
                line!(self, "        uint64_t idx = hash_{n}(m->keys[i]) & mask;");
                line!(self, "        while (r.states[idx] == 1) idx = (idx + 1) & mask;");
                line!(self, "        r.states[idx] = 1;");
                line!(self, "        r.keys[idx] = {};", self.clone_of(k, "m->keys[i]"));
                line!(self, "        r.vals[idx] = {};", self.clone_of(v, "m->vals[i]"));
                line!(self, "        r.len++; r.used++;");
                line!(self, "    }}");
                line!(self, "    return r;\n}}");
                line!(self, "REV_FN int64_t map_slot_{n}(const {n} *m, {kt} k) {{");
                line!(self, "    if (!m->len) return -1;");
                line!(self, "    uint64_t mask = (uint64_t)(m->cap - 1), idx = hash_{n}(k) & mask;");
                line!(self, "    for (;;) {{");
                line!(self, "        uint8_t st = m->states[idx];");
                line!(self, "        if (st == 0) return -1;");
                line!(self, "        if (st == 1 && eq_{n}(m->keys[idx], k)) return (int64_t)idx;");
                line!(self, "        idx = (idx + 1) & mask;");
                line!(self, "    }}\n}}");
                line!(self, "REV_FN void map_set_{n}({n} *m, {kt} k, {vt} val) {{");
                line!(self, "    if ((m->used + 1) * 4 >= m->cap * 3) map_rehash_{n}(m, m->cap ? m->cap * 2 : 8);");
                line!(self, "    uint64_t mask = (uint64_t)(m->cap - 1), idx = hash_{n}(k) & mask;");
                line!(self, "    int64_t tomb = -1;");
                line!(self, "    for (;;) {{");
                line!(self, "        uint8_t st = m->states[idx];");
                line!(self, "        if (st == 0) {{");
                line!(self, "            int64_t dst = tomb >= 0 ? tomb : (int64_t)idx;");
                line!(self, "            if (tomb < 0) m->used++;");
                line!(self, "            m->states[dst] = 1; m->keys[dst] = k; m->vals[dst] = val; m->len++;");
                line!(self, "            return;\n        }}");
                line!(self, "        if (st == 1 && eq_{n}(m->keys[idx], k)) {{");
                if self.moves(k) {
                    line!(self, "            {}(&k);", self.drop_fn(k));
                }
                if self.moves(v) {
                    line!(self, "            {}(&m->vals[idx]);", self.drop_fn(v));
                }
                line!(self, "            m->vals[idx] = val; return;\n        }}");
                line!(self, "        if (st == 2 && tomb < 0) tomb = (int64_t)idx;");
                line!(self, "        idx = (idx + 1) & mask;");
                line!(self, "    }}\n}}");
                line!(self, "REV_FN bool map_get_{n}(const {n} *m, {kt} k, {vt} *out) {{");
                line!(self, "    int64_t s = map_slot_{n}(m, k); if (s < 0) return false;");
                line!(self, "    *out = {}; return true;\n}}", self.clone_of(v, "m->vals[s]"));
                line!(self, "REV_FN bool map_del_{n}({n} *m, {kt} k) {{");
                line!(self, "    int64_t s = map_slot_{n}(m, k); if (s < 0) return false;");
                if self.moves(k) {
                    line!(self, "    {}(&m->keys[s]);", self.drop_fn(k));
                }
                if self.moves(v) {
                    line!(self, "    {}(&m->vals[s]);", self.drop_fn(v));
                }
                line!(self, "    m->states[s] = 2; m->len--; return true;\n}}");
            }
            _ => unreachable!(),
        }
    }

    // ---- functions and statements ----

    /// Borrowed values that move, and everything `mut`, are passed by pointer.
    fn by_pointer(&self, l: &Local) -> bool {
        match l.kind {
            LocalKind::Mut => true,
            LocalKind::Read | LocalKind::Loop => self.moves(&l.ty),
            _ => false,
        }
    }

    fn local(&self, id: LocalId) -> String {
        if let Some(name) = self.alias.get(&id) {
            return name.clone();
        }
        format!("v{id}_{}", self.f.locals[id].name)
    }

    fn signature(&mut self, f: &'a Func) -> String {
        self.f = f;
        let mut params = vec![];
        for &id in &f.params {
            let l = &f.locals[id];
            let how = match (self.by_pointer(l), l.kind) {
                (true, LocalKind::Mut) => (" ", " *restrict"),
                (true, _) => (" const ", " *restrict"),
                _ => (" ", ""),
            };
            params.push(format!("{}{}{} {}", how.0, self.ty(&l.ty), how.1, self.local(id)).trim().to_string());
        }
        let params = if params.is_empty() { "void".into() } else { params.join(", ") };
        format!("REV_FN {} {}({params})", self.ty(&f.ret), fn_name(f))
    }

    fn extern_signature(&mut self, f: &'a Func) -> String {
        self.f = f;
        let mut params = vec![];
        for &id in &f.params {
            let l = &f.locals[id];
            let ct = if l.ty == Ty::Str { "const char *".into() } else { self.ty(&l.ty) };
            params.push(ct);
        }
        let params = if params.is_empty() { "void".into() } else { params.join(", ") };
        let ret = if f.ret == Ty::Str { "const char *".into() } else { self.ty(&f.ret) };
        format!("extern {ret} {}({params})", fn_name(f))
    }

    fn func(&mut self, f: &'a Func) {
        if f.is_extern {
            return;
        }
        let sig = self.signature(f);
        line!(self, "{sig} {{");
        self.frames.push(vec![]);
        for &id in &f.params {
            self.own(id);
        }
        self.block(&f.body);
        self.close_frame();
        match &f.ret {
            Ty::Nothing => {}
            Ty::Result(t) if **t == Ty::Nothing => line!(self, "return {};", self.built(&f.ret, 0, &[])),
            _ => line!(self, "__builtin_trap();"),
        }
        line!(self, "}}");
    }

    /// Registers a variable to be dropped with its block, if it owns anything.
    fn own(&mut self, id: LocalId) {
        let l = &self.f.locals[id];
        if self.moves(&l.ty) && matches!(l.kind, LocalKind::Let | LocalKind::Var | LocalKind::Own) {
            let drop = format!("{}(&{});", self.drop_fn(&l.ty), self.local(id));
            self.frames.last_mut().unwrap().push(drop);
        }
    }

    fn emit_drops(&mut self, from: usize) {
        for i in (from..self.frames.len()).rev() {
            for d in self.frames[i].clone().iter().rev() {
                line!(self, "{d}");
            }
        }
    }

    fn close_frame(&mut self) {
        self.emit_drops(self.frames.len() - 1);
        self.frames.pop();
    }

    fn end_temps(&mut self) {
        for d in self.temps.pop().unwrap().iter().rev() {
            line!(self, "{d}");
        }
    }

    fn block(&mut self, body: &[Stmt]) {
        line!(self, "{{");
        self.frames.push(vec![]);
        for s in body {
            self.stmt(s);
        }
        self.close_frame();
        line!(self, "}}");
    }

    fn loop_body(&mut self, body: &[Stmt]) {
        self.loops.push(self.frames.len());
        self.block(body);
        self.loops.pop();
    }

    /// Evaluates a value and finishes with everything temporary it needed.
    fn full_value(&mut self, e: &Expr) -> String {
        self.temps.push(vec![]);
        let v = self.value(e);
        self.end_temps();
        v
    }

    fn stmt(&mut self, s: &Stmt) {
        match s {
            Stmt::Let(id, _) => self.mark(self.f.locals[*id].span),
            Stmt::Update { target: e, .. } | Stmt::Assign { target: e, .. } | Stmt::Expr(e) | Stmt::If { cond: e, .. } | Stmt::While { cond: e, .. }
            | Stmt::ForRange { lo: e, .. } | Stmt::ForEach { list: e, .. } | Stmt::Match { subject: e, .. } | Stmt::Return(Some(e)) => self.mark(e.span),
            _ => {}
        }
        match s {
            Stmt::Let(id, e) => {
                let v = self.full_value(e);
                let t = self.ty(&e.ty);
                line!(self, "{t} {} = {v};", self.local(*id));
                self.own(*id);
            }
            Stmt::Assign { target, value } => {
                self.temps.push(vec![]);
                let v = self.value(value);
                self.hold(&value.ty, &v);
                let place = self.prepare(target);
                self.pending.clear();
                let place = self.resolve(&place);
                if self.moves(&target.ty) {
                    line!(self, "{}(&{place});", self.drop_fn(&target.ty));
                }
                line!(self, "{place} = {v};");
                self.end_temps();
            }
            Stmt::Update { target, op, value, span } => {
                self.temps.push(vec![]);
                let v = self.first_phase(value);
                let place = self.prepare(target);
                let v = self.resolve(&v);
                let place = self.resolve(&place);
                if target.ty == Ty::Str {
                    line!(self, "rev_put_str(&{place}, {v});");
                } else {
                    let r = self.binary(*op, &target.ty, &target.ty, &place, &v, *span);
                    line!(self, "{place} = {r};");
                }
                self.end_temps();
            }
            Stmt::Expr(e) => {
                self.temps.push(vec![]);
                let v = self.value(e);
                if self.moves(&e.ty) {
                    line!(self, "{}(&{v});", self.drop_fn(&e.ty));
                }
                self.end_temps();
            }
            Stmt::If { cond, then, els } => {
                let c = self.full_value(cond);
                line!(self, "if ({c})");
                self.block(then);
                if !els.is_empty() {
                    line!(self, "else");
                    self.block(els);
                }
            }
            Stmt::While { cond, body } => {
                let app = self.live && matches!(&cond.kind, ExprKind::Op(Op::Native(n), _) if n.name == "view_frame");
                let start = self.out.len();
                line!(self, "for (;;) {{");
                let c = self.full_value(cond);
                line!(self, "if (!{c}) break;");
                self.loop_body(body);
                line!(self, "}}");
                if app {
                    let code = self.out.split_off(start);
                    let before = self.out.clone();
                    let table = self.live_vars(&before, &code);
                    self.out += &(table + &code);
                }
            }
            Stmt::Unsafe(body) => {
                self.unsafe_depth += 1;
                self.block(body);
                self.unsafe_depth -= 1;
            }
            Stmt::ForRange { var, lo, hi, inclusive, body } => {
                let lo_v = self.full_value(lo);
                let hi_v = self.full_value(hi);
                if !self.debug && self.try_zero_fill_for_range(&lo.ty, &lo_v, &hi_v, *inclusive, body) {
                    return;
                }
                let lo_v = if *inclusive || self.debug { lo_v } else { self.jam(*var, &lo.ty, &lo_v, &hi_v, body).unwrap_or(lo_v) };
                let (t, v) = (self.ty(&lo.ty), self.local(*var));
                self.auto_reserve_for_range(&lo.ty, &lo_v, &hi_v, *inclusive, body);
                let hoisted = if self.debug { HoistResult { unchecked: vec![], bases: vec![], ptrs: vec![] } }
                    else { self.hoist_for_range(*var, &lo.ty, &lo_v, &hi_v, *inclusive, body) };
                if *inclusive && self.fp.safe_inclusive_for.contains(&lo.span.to(hi.span)) {
                    line!(self, "for ({t} {v} = {lo_v}; {v} <= {hi_v}; {v}++)");
                } else if *inclusive {
                    // Stops before stepping past `hi`, which could overflow.
                    let go = self.fresh();
                    line!(self, "{t} {v} = {lo_v};");
                    line!(self, "for (bool {go} = {v} <= {hi_v}; {go}; {go} = {v} != {hi_v}, {v} = ({t})({v} + {go}))");
                } else {
                    line!(self, "for ({t} {v} = {lo_v}; {v} < {hi_v}; {v}++)");
                }
                self.loop_body(body);
                for s in hoisted.unchecked {
                    self.hoisted_unchecked.remove(&s);
                }
                for s in hoisted.bases {
                    self.hoisted_bases.remove(&s);
                }
                for id in hoisted.ptrs {
                    self.hoisted_ptrs.remove(&id);
                }
            }
            Stmt::ForEach { var, list, body } => {
                // Temporaries must outlive the loop, so they join a frame.
                line!(self, "{{");
                self.temps.push(vec![]);
                let place = self.borrow(list);
                let temps = self.temps.pop().unwrap();
                self.frames.push(temps);
                let (lt, l, i) = (self.ty(&list.ty), self.fresh(), self.fresh());
                line!(self, "const {lt} *{l} = &{place};");
                let len_expr = if let Ty::Array(_, n) = list.ty {
                    format!("{n}")
                } else {
                    format!("{l}->len")
                };
                line!(self, "for (int64_t {i} = 0; {i} < {len_expr}; {i}++) {{");
                let local = &self.f.locals[*var];
                let (t, v) = (self.ty(&local.ty), self.local(*var));
                if self.by_pointer(local) {
                    line!(self, "const {t} *{v} = &{l}->ptr[{i}];");
                } else {
                    line!(self, "const {t} {v} = {l}->ptr[{i}];");
                }
                self.loop_body(body);
                line!(self, "}}");
                self.close_frame();
                line!(self, "}}");
            }
            Stmt::Match { subject, own, arms, els } => self.match_stmt(subject, *own, arms, els),
            Stmt::Return(e) => {
                let v = match e {
                    Some(e) => self.full_value(e),
                    None if self.f.ret != Ty::Nothing => self.built(&self.f.ret, 0, &[]),
                    None => String::new(),
                };
                self.emit_drops(0);
                line!(self, "return {v};");
            }
            Stmt::Break | Stmt::Continue => {
                self.emit_drops(*self.loops.last().unwrap());
                line!(self, "{};", if matches!(s, Stmt::Break) { "break" } else { "continue" });
            }
        }
    }

    fn match_stmt(&mut self, subject: &Expr, own: bool, arms: &[Arm], els: &Option<Vec<Stmt>>) {
        line!(self, "{{");
        self.temps.push(vec![]);
        let (t, m) = (self.ty(&subject.ty), self.fresh());
        // `s` is the subject as a C place.
        let s = if own {
            let v = self.value(subject);
            line!(self, "{t} {m} = {v};");
            self.end_temps();
            let drop = self.moves(&subject.ty).then(|| format!("{}(&{m});", self.drop_fn(&subject.ty)));
            self.frames.push(drop.into_iter().collect());
            m
        } else {
            let place = self.borrow(subject);
            let temps = self.temps.pop().unwrap();
            self.frames.push(temps);
            line!(self, "const {t} *{m} = &{place};");
            format!("(*{m})")
        };
        for (n, arm) in arms.iter().enumerate() {
            let tests: Vec<String> = match &arm.test {
                Test::Variants(tags) => tags.iter().map(|i| format!("{s}.tag == {}", i + 1)).collect(),
                Test::Values(values) => {
                    let test = |v: &Expr| {
                        let code = self.value(v);
                        if v.ty == Ty::Str { format!("rev_str_eq({s}, {code})") } else { format!("{s} == {code}") }
                    };
                    values.iter().map(test).collect()
                }
            };
            line!(self, "{}if ({}) {{", if n > 0 { "else " } else { "" }, tests.join(" || "));
            self.frames.push(vec![]);
            for (k, id) in &arm.binds {
                let Test::Variants(tags) = &arm.test else { unreachable!() };
                let part = format!("{s}.u.v{}.f{k}", tags[0] + 1);
                let local = &self.f.locals[*id];
                let (t, v) = (self.ty(&local.ty), self.local(*id));
                if self.by_pointer(local) {
                    line!(self, "const {t} *{v} = &{part};");
                } else {
                    line!(self, "{t} {v} = {part};");
                    if self.moves(&local.ty) {
                        line!(self, "{part} = ({t}){{0}};");
                    }
                }
                self.own(*id);
            }
            self.block(&arm.body);
            self.close_frame();
            line!(self, "}}");
        }
        if let Some(e) = els {
            line!(self, "{}", if arms.is_empty() { "" } else { "else" });
            self.block(e);
        }
        self.close_frame();
        line!(self, "}}");
    }

    // ---- expressions ----

    /// C code that builds one variant of an enum, Option or Result.
    fn built(&self, t: &Ty, variant: usize, values: &[String]) -> String {
        let (n, i) = (self.ty_name(t), variant + 1);
        if values.is_empty() {
            return format!("({n}){{.tag = {i}}}");
        }
        format!("({n}){{.tag = {i}, .u.v{i} = {{{}}}}}", values.join(", "))
    }

    /// Notes a value that nothing owns yet, in case `?` leaves the function.
    fn hold(&mut self, t: &Ty, v: &str) {
        if self.moves(t) {
            let drop = format!("{}(&{v});", self.drop_fn(t));
            self.pending.push(drop);
        }
    }

    fn fresh(&mut self) -> String {
        self.next += 1;
        format!("t{}", self.next)
    }

    /// Stores a C expression in a new variable and returns its name.
    fn save(&mut self, ty: &Ty, code: &str) -> String {
        let (t, v) = (self.ty(ty), self.fresh());
        line!(self, "{t} {v} = {code};");
        v
    }

    fn at(&self, span: Span) -> String {
        let (line, col) = (self.line_of(span), self.src.pos(span.lo).1);
        let first = self.line_of(self.f.at);
        if self.apart && line >= first {
            return format!("rl_{}+{}, {col}", fn_name(self.f), line - first);
        }
        format!("{line}, {col}")
    }

    /// The file goes above the line. The first file is 0, so its numbers stay as they are.
    fn line_of(&self, span: Span) -> usize {
        self.src.pos(span.lo).0 | self.src.file_of(span.lo).min(2047) << 20
    }

    /// Evaluates to a C expression that is cheap and safe to use later. If the
    /// type moves, the caller now owns the result.
    fn value(&mut self, e: &Expr) -> String {
        match &e.kind {
            ExprKind::Int(v) => {
                let Ty::Int(t) = e.ty else { unreachable!() };
                self.int(*v, t)
            }
            ExprKind::Float(v) => format!("{v:e}{}", if e.ty == Ty::Float(32) { "f" } else { "" }),
            ExprKind::Bool(b) => b.to_string(),
            ExprKind::Str(s) => format!("((rev_str){{(char *){}, {}, 0}})", c_string(s), s.len()),
            ExprKind::Local(id) if !self.moves(&e.ty) && self.never_changes(*id) => self.local(*id),
            ExprKind::Local(_) | ExprKind::Field(..) | ExprKind::Index(..) => {
                let place = self.borrow(e);
                let v = self.save(&e.ty, &place);
                if self.moves(&e.ty) {
                    line!(self, "{place} = ({}){{0}};", self.ty_name(&e.ty));
                }
                v
            }
            ExprKind::Logic(and, a, b) => {
                let a = self.value(a);
                let r = self.save(&Ty::Bool, &a);
                line!(self, "if ({}{r}) {{", if *and { "" } else { "!" });
                let b = self.full_value(b);
                line!(self, "{r} = {b};\n}}");
                r
            }
            ExprKind::If(c, a, b) => {
                let c = self.value(c);
                let (t, r) = (self.ty(&e.ty), self.fresh());
                line!(self, "{t} {r};\nif ({c}) {{");
                let a = self.full_value(a);
                line!(self, "{r} = {a};\n}} else {{");
                let b = self.full_value(b);
                line!(self, "{r} = {b};\n}}");
                r
            }
            ExprKind::Try(inner) => {
                let v = self.value(inner);
                let result = matches!(inner.ty, Ty::Result(_));
                let ret = &self.f.ret;
                let (bad, back) = if result {
                    (2, self.built(ret, 1, &[format!("{v}.u.v2.f0")]))
                } else {
                    (1, self.built(ret, 0, &[]))
                };
                line!(self, "if (REV_UNLIKELY({v}.tag == {bad})) {{");
                let waiting: Vec<String> = self.temps.iter().flatten().chain(&self.pending).cloned().collect();
                for d in waiting.iter().rev() {
                    line!(self, "{d}");
                }
                self.emit_drops(0);
                line!(self, "return {back};\n}}");
                if e.ty == Ty::Nothing {
                    return String::new();
                }
                self.save(&e.ty, &format!("{v}.u.v{}.f0", 3 - bad))
            }
            ExprKind::Op(Op::Binary(BinOp::Add), _) if self.hoisted_bases.contains_key(&e.span) => {
                let (base_v, var_id) = self.hoisted_bases[&e.span].clone();
                let t = self.ty(&e.ty);
                let vname = self.local(var_id);
                self.save(&e.ty, &format!("({t})({base_v} + {vname})"))
            }
            ExprKind::Op(op, args) => self.op(op, args, e),
        }
    }

    fn never_changes(&self, id: LocalId) -> bool {
        !matches!(self.f.locals[id].kind, LocalKind::Var | LocalKind::Mut)
    }

    fn int(&self, v: i128, t: IntTy) -> String {
        if v == i64::MIN as i128 {
            "INT64_MIN".into()
        } else if t == IntTy::INT {
            format!("(INT64_C({v}))")
        } else if t.bits == 64 {
            format!("(UINT64_C({v}))")
        } else {
            format!("(({}){v})", self.ty_name(&Ty::Int(t)))
        }
    }

    /// Phase one: evaluates values, and the indexes inside borrows.
    fn first_phase(&mut self, a: &Arg) -> Prepared {
        if a.mode == Mode::Value { Prepared::Ready(self.value(&a.expr)) } else { self.prepare(&a.expr) }
    }

    fn prepare(&mut self, e: &Expr) -> Prepared {
        match &e.kind {
            ExprKind::Local(id) => {
                let v = self.local(*id);
                let ptr = self.by_pointer(&self.f.locals[*id]);
                Prepared::Ready(if ptr { format!("(*{v})") } else { v })
            }
            ExprKind::Field(b, i) => {
                let Ty::Struct(s) = b.ty else { unreachable!() };
                let field = self.p.structs[s].fields[*i].0.clone();
                Prepared::Field(Box::new(self.prepare(b)), field)
            }
            ExprKind::Index(b, i) => {
                if self.unsafe_depth > 0 || self.hoisted_unchecked.contains(&e.span) || self.fp.no_bounds_check.contains(&e.span) {
                    if let ExprKind::Local(list_id) = b.kind {
                        if let Some(ptr_v) = self.hoisted_ptrs.get(&list_id).cloned() {
                            let iv = self.value(i);
                            return Prepared::Ready(format!("{ptr_v}[{iv}]"));
                        }
                    }
                }
                let arr_len = if let Ty::Array(_, n) = b.ty { Some(n) } else { None };
                let b = self.prepare(b);
                Prepared::Index(Box::new(b), self.value(i), e.span, i.span, arr_len)
            }
            _ => {
                let v = self.value(e);
                if self.moves(&e.ty) && !matches!(e.kind, ExprKind::Str(_)) {
                    let drop = format!("{}(&{v});", self.drop_fn(&e.ty));
                    self.temps.last_mut().unwrap().push(drop);
                }
                Prepared::Ready(v)
            }
        }
    }

    /// Phase two: checks bounds and returns the C place. Runs no Rev code.
    fn resolve(&mut self, p: &Prepared) -> String {
        match p {
            Prepared::Ready(s) => s.clone(),
            Prepared::Field(b, f) => format!("{}.f_{f}", self.resolve(b)),
            Prepared::Index(b, i, expr_span, idx_span, arr_len) => {
                let b = self.resolve(b);
                if self.unsafe_depth == 0 && !self.fp.no_bounds_check.contains(expr_span) && !self.hoisted_unchecked.contains(expr_span) {
                    let len_expr = match arr_len {
                        Some(n) => format!("{n}"),
                        None => format!("{b}.len"),
                    };
                    line!(self, "rev_index({i}, {len_expr}, {});", self.at(*idx_span));
                }
                format!("{b}.ptr[{i}]")
            }
        }
    }

    fn borrow(&mut self, e: &Expr) -> String {
        let p = self.prepare(e);
        self.resolve(&p)
    }

    fn op(&mut self, op: &Op, args: &[Arg], e: &Expr) -> String {
        let held = self.pending.len();
        let mut ready = vec![];
        for a in args {
            let p = self.first_phase(a);
            if let (Mode::Value, Prepared::Ready(v)) = (a.mode, &p) {
                self.hold(&a.expr.ty, v);
            }
            ready.push(p);
        }
        self.pending.truncate(held);
        let v: Vec<String> = ready.iter().map(|p| self.resolve(p)).collect();
        let arg_ty = args.first().map(|a| &a.expr.ty);
        match op {
            Op::Call(f) => {
                let func = &self.p.funcs[*f];
                let list: Vec<String> = args
                    .iter()
                    .zip(&v)
                    .map(|(a, v)| {
                        if func.is_extern && a.expr.ty == Ty::Str {
                            let cs = self.fresh();
                            line!(self, "char *{cs} = rev_to_cstr({v});");
                            let len = self.save(&Ty::Int(IntTy::INT), &format!("rev_str_len({v})"));
                            self.temps.last_mut().unwrap().push(format!("rev_free({cs}, {len} + 1, 1);"));
                            cs
                        } else if a.mode == Mode::Value {
                            v.clone()
                        } else {
                            format!("&{v}")
                        }
                    })
                    .collect();
                let call = format!("{}({})", fn_name(func), list.join(", "));
                if e.ty == Ty::Nothing {
                    line!(self, "{call};");
                    return String::new();
                }
                if func.is_extern && e.ty == Ty::Str {
                    self.save(&e.ty, &format!("rev_from_cstr({call})"))
                } else {
                    self.save(&e.ty, &call)
                }
            }
            Op::Binary(op) => {
                let r = &args[1].expr.ty;
                self.binary(*op, arg_ty.unwrap(), r, &v[0], &v[1], e.span)
            }
            Op::Unary(UnOp::Not) => self.save(&e.ty, &format!("!{}", v[0])),
            Op::Unary(UnOp::BitNot) => {
                let t = self.ty(&e.ty);
                self.save(&e.ty, &format!("({t})~{}", v[0]))
            }
            Op::Unary(UnOp::Neg) => match e.ty {
                Ty::Int(_) if self.unsafe_depth > 0 || self.fp.no_overflow.contains(&e.span) => {
                    let t = self.ty(&e.ty);
                    self.save(&e.ty, &format!("({t})(-{})", v[0]))
                }
                Ty::Int(_) => self.checked("sub", &e.ty, "0", &v[0], "overflow in `-`", e.span),
                _ => self.save(&e.ty, &format!("-{}", v[0])),
            },
            Op::Convert => self.convert(arg_ty.unwrap(), &e.ty, &v[0], e.span),
            Op::Struct(order) => {
                let Ty::Struct(s) = e.ty else { unreachable!() };
                let fields = &self.p.structs[s].fields;
                let init: Vec<String> = order.iter().zip(&v).map(|(i, v)| format!(".f_{} = {v}", fields[*i].0)).collect();
                self.save(&e.ty, &format!("{{{}}}", init.join(", ")))
            }
            Op::List => {
                let n = self.ty(&e.ty);
                if matches!(e.ty, Ty::Array(..)) {
                    return self.save(&e.ty, &format!("({n}){{.ptr = {{{}}}}}", v.join(", ")));
                }
                if v.is_empty() {
                    return self.save(&e.ty, "{0}");
                }
                let r = self.save(&e.ty, &format!("new_{n}({})", v.len()));
                for (i, v) in v.iter().enumerate() {
                    line!(self, "{r}.ptr[{i}] = {v};");
                }
                r
            }
            Op::ArrayRepeat(count) => {
                let _n = self.ty(&e.ty);
                let r = self.save(&e.ty, "{0}");
                let idx = self.fresh();
                let elem_ty = &args[0].expr.ty;
                if *count > 0 {
                    line!(self, "for (int64_t {idx} = 0; {idx} < {count}; {idx}++) {r}.ptr[{idx}] = {};", if self.moves(elem_ty) { self.clone_of(elem_ty, &v[0]) } else { v[0].clone() });
                    if self.moves(elem_ty) {
                        line!(self, "{}(&{});", self.drop_fn(elem_ty), v[0]);
                    }
                }
                r
            }
            Op::Spawn(f) => {
                let func = &self.p.funcs[*f];
                let task_n = self.ty(&e.ty);
                let ret_ty = &func.ret;
                let rt = if *ret_ty == Ty::Nothing { "int".into() } else { self.ty(ret_ty) };
                let id = format!("{}_{}", fn_name(self.f), self.next + 1);
                self.next += 1;
                let arg_struct = format!("rev_spawn_args_{id}");
                let mut fields = String::new();
                for (i, a) in args.iter().enumerate() {
                    fields += &format!("{} a{i}; ", self.ty(&a.expr.ty));
                }
                let call_args: Vec<String> = (0..args.len()).map(|i| format!("s->a{i}")).collect();
                let call_expr = format!("{}({})", fn_name(func), call_args.join(", "));
                let store_res = if *ret_ty == Ty::Nothing {
                    format!("{call_expr}; *s->res = 0;")
                } else {
                    format!("*s->res = {call_expr};")
                };
                self.spawn_wrappers += &format!(
                    "typedef struct {{ {fields}{rt} *res; }} {arg_struct};\n\
                     #ifdef _WIN32\n\
                     static unsigned long __stdcall rev_spawn_fn_{id}(void *p) {{\n\
                     #else\n\
                     static void *rev_spawn_fn_{id}(void *p) {{\n\
                     #endif\n\
                         {arg_struct} *s = ({arg_struct} *)p;\n\
                         {store_res}\n\
                         rev_free(s, 1, sizeof({arg_struct}));\n\
                         return 0;\n\
                     }}\n"
                );
                let res_ptr = self.fresh();
                let arg_ptr = self.fresh();
                line!(self, "{rt} *{res_ptr} = ({rt} *)rev_alloc(1, sizeof({rt}));");
                line!(self, "{arg_struct} *{arg_ptr} = ({arg_struct} *)rev_alloc(1, sizeof({arg_struct}));");
                for (i, val) in v.iter().enumerate() {
                    line!(self, "{arg_ptr}->a{i} = {val};");
                }
                line!(self, "{arg_ptr}->res = {res_ptr};");
                self.save(&e.ty, &format!("({task_n}){{.handle = rev_thread_start(rev_spawn_fn_{id}, {arg_ptr}), .res = {res_ptr}}}"))
            }
            Op::Join => {
                let Ty::Task(ret_ty) = arg_ty.unwrap() else { unreachable!() };
                let rt = if **ret_ty == Ty::Nothing { "int".into() } else { self.ty(ret_ty) };
                line!(self, "rev_thread_join({}.handle);", v[0]);
                let out = if **ret_ty == Ty::Nothing {
                    String::new()
                } else {
                    self.save(&e.ty, &format!("*({}.res)", v[0]))
                };
                line!(self, "rev_free({}.res, 1, sizeof({rt}));", v[0]);
                line!(self, "{}.handle = NULL; {}.res = NULL;", v[0], v[0]);
                out
            }
            Op::Variant(i) => {
                let code = self.built(&e.ty, *i, &v);
                self.save(&e.ty, &code)
            }
            Op::Native(n) => {
                if n.name.starts_with("tcp_") || n.name.starts_with("http_") {
                    self.uses_net = true;
                }
                if n.name.starts_with("image_") || matches!(n.name, "ui_image_path" | "ui_photo") {
                    self.uses_images = true;
                    self.uses_ui = true;
                }
                if matches!(n.name, "gpu_device" | "render_julia") {
                    self.uses_compute = true;
                }
                if ["view_", "app_", "pointer_", "drag_"].iter().any(|p| n.name.starts_with(p)) {
                    self.uses_view = true;
                }
                if n.name.starts_with("ui_web_") { self.web = true; }
                if n.name.starts_with("ui_draw_") { self.draw = true; }
                if n.name == "ui_surface" { self.surface = true; }
                if n.name.starts_with("ui_") { self.uses_ui = true; }
                if n.name.starts_with("audio_") { self.uses_sound = true; }
                if n.name == "pick_folder" { self.uses_pick = true; }
                let mut list = v;
                let (some, none) = match &e.ty {
                    Ty::Option(t) => {
                        let out = self.save(t, "{0}");
                        (self.built(&e.ty, 1, std::slice::from_ref(&out)), Some((vec![out.clone()], self.built(&e.ty, 0, &[]))))
                    }
                    Ty::Result(t) => {
                        if **t != Ty::Nothing && **t != Ty::Str && (n.name.starts_with("tcp_") || n.name == "http_reply" || n.name == "http_send_file" || n.name == "list_dir") {
                            let ok_out = self.save(t, "{0}");
                            let err_out = self.save(&Ty::Str, "{0}");
                            let ok = self.built(&e.ty, 0, std::slice::from_ref(&ok_out));
                            let error = self.built(&e.ty, 1, std::slice::from_ref(&err_out));
                            (ok, Some((vec![ok_out, err_out], error)))
                        } else {
                            let out = self.save(&Ty::Str, "{0}");
                            let value = if **t == Ty::Nothing { &[][..] } else { std::slice::from_ref(&out) };
                            let ok = self.built(&e.ty, 0, value);
                            let error = self.built(&e.ty, 1, std::slice::from_ref(&out));
                            (ok, Some((vec![out], error)))
                        }
                    }
                    _ => (String::new(), None),
                };
                if let Some((outs, _)) = &none {
                    for o in outs {
                        list.push(format!("&{o}"));
                    }
                }
                list.push(self.at(e.span));
                let call = format!("rev_{}({})", n.name, list.join(", "));
                match none {
                    Some((_, none)) => self.save(&e.ty, &format!("{call} ? {some} : {none}")),
                    None if e.ty == Ty::Nothing => {
                        line!(self, "{call};");
                        String::new()
                    }
                    None => self.save(&e.ty, &call),
                }
            }
            Op::GetOr => {
                let from = arg_ty.unwrap();
                let good = if matches!(from, Ty::Option(_)) { 2 } else { 1 };
                let r = self.save(&e.ty, &v[1]);
                line!(self, "if ({}.tag == {good}) {{", v[0]);
                if self.moves(&e.ty) {
                    line!(self, "{}(&{r});", self.drop_fn(&e.ty));
                }
                line!(self, "{r} = {}.u.v{good}.f0;\n}}", v[0]);
                if good == 1 {
                    line!(self, "else rev_drop_str(&{}.u.v2.f0);", v[0]);
                }
                r
            }
            Op::Remove => {
                let (l, i) = (&v[0], &v[1]);
                line!(self, "rev_index({i}, {l}.len, {});", self.at(args[1].expr.span));
                let r = self.save(&e.ty, &format!("{l}.ptr[{i}]"));
                line!(self, "{l}.len--;");
                line!(self, "memmove(&{l}.ptr[{i}], &{l}.ptr[{i} + 1], (size_t)({l}.len - {i}) * sizeof {l}.ptr[0]);");
                r
            }
            Op::Text(pieces) => {
                let r = self.save(&Ty::Str, "{0}");
                self.pieces(pieces, args, &v, &format!("&{r}"));
                r
            }
            Op::Print(pieces) => {
                self.pieces(pieces, args, &v, "NULL");
                String::new()
            }
            Op::Len => {
                let expr = if args[0].expr.ty == Ty::Str {
                    format!("rev_str_len({})", v[0])
                } else {
                    format!("{}.len", v[0])
                };
                self.save(&e.ty, &expr)
            }
            Op::Push => {
                let n = self.ty(arg_ty.unwrap());
                line!(self, "push_{n}(&{}, {});", v[0], v[1]);
                String::new()
            }
            Op::Pop => {
                line!(self, "if (REV_UNLIKELY({}.len == 0)) rev_panic(\"pop from an empty list\", {});", v[0], self.at(e.span));
                self.save(&e.ty, &format!("{0}.ptr[--{0}.len]", v[0]))
            }
            Op::Clear => {
                let n = self.ty(arg_ty.unwrap());
                line!(self, "clear_{n}(&{});", v[0]);
                String::new()
            }
            Op::Reverse => {
                let n = self.ty(arg_ty.unwrap());
                line!(self, "reverse_{n}(&{});", v[0]);
                String::new()
            }
            Op::Sort => {
                let n = self.ty(arg_ty.unwrap());
                line!(self, "sort_{n}(&{});", v[0]);
                String::new()
            }
            Op::SortBy(keys) => {
                let Ty::List(item) = arg_ty.unwrap() else { unreachable!() };
                let t = self.ty(item);
                let id = format!("rev_by_{}_{}", fn_name(self.f), self.fresh());
                let (mut less, mut early) = (String::new(), String::new());
                for (steps, down) in keys {
                    let (mut at, mut ty) = (String::new(), &**item);
                    for &i in steps {
                        let Ty::Struct(s) = ty else { unreachable!() };
                        let f = &self.p.structs[*s].fields[i];
                        at += &format!("{}f_{}", if at.is_empty() { "->" } else { "." }, f.0);
                        ty = &f.1;
                    }
                    if less.is_empty() {
                        // The start of the first key as a number that sorts the same way.
                        early = match ty {
                            Ty::Str => format!("rev_str_early(a{at})"),
                            Ty::Int(t) if t.signed => format!("(uint64_t)(int64_t)a{at} ^ UINT64_C(1) << 63"),
                            Ty::Int(_) | Ty::Bool => format!("(uint64_t)a{at}"),
                            _ => "0".into(),
                        };
                        if *down && early != "0" { early = format!("~({early})"); }
                    }
                    let (a, b) = if *down { ("b", "a") } else { ("a", "b") };
                    less += &if *ty == Ty::Str {
                        format!("    if ((c = rev_str_cmp({a}{at}, {b}{at}))) return c < 0;\n")
                    } else {
                        format!("    if ({a}{at} < {b}{at}) return true;\n    if ({b}{at} < {a}{at}) return false;\n")
                    };
                }
                // Sorts pointers, so that large items are only moved once. Equal ones keep their order.
                self.spawn_wrappers += &format!(
                    "typedef struct {{ uint64_t early; const {t} *at; }} {id}_item;\n\
                     static inline bool {id}_less({id}_item x, {id}_item y) {{\n\
                         if (x.early != y.early) return x.early < y.early;\n\
                         const {t} *a = x.at, *b = y.at;\n    int c = 0; (void)c;\n{less}    return false;\n\
                     }}\n\
                     static __attribute__((noinline)) void {id}({t} *v, int64_t n) {{\n\
                         if (n < 2) return;\n\
                         {id}_item *p = ({id}_item *)rev_alloc(n, 2 * sizeof(*p)), *from = p, *to = p + n;\n\
                         for (int64_t i = 0; i < n; i++) {{ const {t} *a = v + i; p[i].early = {early}; p[i].at = a; }}\n\
                         for (int64_t s = 0; s < n; s += 12) {{\n\
                             int64_t end = n - s < 12 ? n : s + 12;\n\
                             for (int64_t i = s + 1; i < end; i++) {{\n\
                                 {id}_item k = p[i]; int64_t j = i;\n\
                                 while (j > s && {id}_less(k, p[j - 1])) {{ p[j] = p[j - 1]; j--; }}\n\
                                 p[j] = k;\n\
                             }}\n\
                         }}\n\
                         for (int64_t w = 12; w < n; w *= 2) {{\n\
                             for (int64_t s = 0; s < n; s += 2 * w) {{\n\
                                 int64_t mid = n - s < w ? n : s + w, end = n - mid < w ? n : mid + w, i = s, j = mid, o = s;\n\
                                 while (i < mid && j < end) to[o++] = {id}_less(from[j], from[i]) ? from[j++] : from[i++];\n\
                                 while (i < mid) to[o++] = from[i++];\n\
                                 while (j < end) to[o++] = from[j++];\n\
                             }}\n\
                             {id}_item *x = from; from = to; to = x;\n\
                         }}\n\
                         {t} *r = ({t} *)rev_alloc(n, sizeof({t}));\n\
                         for (int64_t i = 0; i < n; i++) r[i] = *from[i].at;\n\
                         memcpy(v, r, (size_t)n * sizeof({t}));\n\
                         rev_free(r, n, sizeof({t}));\n\
                         rev_free(p, n, 2 * sizeof(*p));\n\
                     }}\n");
                line!(self, "{id}({0}.ptr, {0}.len);", v[0]);
                String::new()
            }
            Op::Reserve => {
                let n = self.ty(arg_ty.unwrap());
                line!(self, "if ({} > 0) reserve_{n}(&{}, {}.len + {});", v[1], v[0], v[0], v[1]);
                String::new()
            }
            Op::Clone => {
                let code = self.clone_of(&e.ty, &v[0]);
                self.save(&e.ty, &code)
            }
            Op::Assert => {
                line!(self, "if (REV_UNLIKELY(!{})) rev_panic(\"assertion failed\", {});", v[0], self.at(e.span));
                String::new()
            }
            Op::Sqrt => {
                let f = if e.ty == Ty::Float(32) { "sqrtf" } else { "sqrt" };
                self.save(&e.ty, &format!("{f}({})", v[0]))
            }
            Op::MapNew => self.save(&e.ty, "{0}"),
            Op::MapSet => {
                let n = self.ty(arg_ty.unwrap());
                line!(self, "map_set_{n}(&{}, {}, {});", v[0], v[1], v[2]);
                String::new()
            }
            Op::MapGet => {
                let mn = self.ty(arg_ty.unwrap());
                let Ty::Option(vt) = &e.ty else { unreachable!() };
                let out = self.save(vt, "{0}");
                let some = self.built(&e.ty, 1, std::slice::from_ref(&out));
                let none = self.built(&e.ty, 0, &[]);
                self.save(&e.ty, &format!("map_get_{mn}(&{}, {}, &{out}) ? {some} : {none}", v[0], v[1]))
            }
            Op::MapHas => {
                let mn = self.ty(arg_ty.unwrap());
                self.save(&e.ty, &format!("map_slot_{mn}(&{}, {}) >= 0", v[0], v[1]))
            }
            Op::MapDel => {
                let mn = self.ty(arg_ty.unwrap());
                self.save(&e.ty, &format!("map_del_{mn}(&{}, {})", v[0], v[1]))
            }
            Op::MapKeys => {
                let Ty::Map(kt, _) = arg_ty.unwrap() else { unreachable!() };
                let ln = self.ty(&e.ty);
                let r = self.save(&e.ty, "{0}");
                let idx = self.fresh();
                let item = self.clone_of(kt, &format!("{}.keys[{idx}]", v[0]));
                line!(self, "for (int64_t {idx} = 0; {idx} < {}.cap; {idx}++) if ({}.states[{idx}] == 1) push_{ln}(&{r}, {item});", v[0], v[0]);
                r
            }
        }
    }

    fn pieces(&mut self, pieces: &[Piece], args: &[Arg], v: &[String], out: &str) {
        // Neighbouring text is joined so it is written in one go.
        let mut text = String::new();
        for p in pieces {
            let i = match p {
                Piece::Lit(s) => {
                    text += s;
                    continue;
                }
                Piece::Arg(i) => *i,
            };
            self.put_text(&mut text, out);
            let v = &v[i];
            match &args[i].expr.ty {
                Ty::Int(IntTy { signed: true, .. }) => line!(self, "rev_put_i64({out}, {v});"),
                Ty::Int(_) => line!(self, "rev_put_u64({out}, {v});"),
                Ty::Float(b) => line!(self, "rev_put_float({out}, {v}, {});", *b == 32),
                Ty::Bool => line!(self, "rev_put_bool({out}, {v});"),
                _ => line!(self, "rev_put_str({out}, {v});"),
            }
        }
        self.put_text(&mut text, out);
    }

    fn put_text(&mut self, text: &mut String, out: &str) {
        if !text.is_empty() {
            line!(self, "rev_put({out}, {}, {});", c_string(text), text.len());
            text.clear();
        }
    }

    fn checked(&mut self, f: &str, ty: &Ty, a: &str, b: &str, msg: &str, span: Span) -> String {
        let (t, r) = (self.ty(ty), self.fresh());
        line!(self, "{t} {r};");
        line!(
            self,
            "if (REV_UNLIKELY(__builtin_{f}_overflow({a}, {b}, &{r}))) rev_panic({}, {});",
            c_string(msg),
            self.at(span)
        );
        r
    }

    /// `x * c + d` for constants, checked by one comparison: both results fit
    /// exactly when `x` lies in a range known now.
    fn scale(&mut self, x: &str, c: i128, d: i128, positive: bool, mul: &str, add: Option<&str>) -> String {
        let (min, max) = (i64::MIN as i128, i64::MAX as i128);
        let lo = (-(-min).div_euclid(c)).max(-(d - min).div_euclid(c));
        let hi = max.div_euclid(c).min((max - d).div_euclid(c));
        let (r, from) = (self.fresh(), self.out.len());
        let fail = match add {
            Some(add) => format!("{{ int64_t {r}_; if (__builtin_mul_overflow({x}, INT64_C({c}), &{r}_)) {mul} {add} }}"),
            None => mul.to_string(),
        };
        if positive {
            line!(self, "if (REV_UNLIKELY({x} > INT64_C({hi}))) {fail}");
        } else {
            line!(self, "if (REV_UNLIKELY((uint64_t){x} - (uint64_t)(INT64_C({lo})) > UINT64_C({}))) {fail}", hi - lo);
        }
        line!(self, "int64_t {r} = {x} * INT64_C({c}) + INT64_C({d});");
        if add.is_none() {
            self.scaled = Some(Scaled { from, to: self.out.len(), result: r.clone(), x: x.into(), c, positive, fail: mul.into() });
        }
        r
    }

    /// Checked 64-bit arithmetic with a constant, where one comparison will do.
    fn by_constant(&mut self, op: BinOp, a: &str, b: &str, msg: &str, span: Span) -> Option<String> {
        let number = |s: &str| s.strip_prefix("(INT64_C(")?.strip_suffix("))")?.parse::<i128>().ok();
        let fail = format!("rev_panic({}, {});", c_string(msg), self.at(span));
        if op == BinOp::Mul {
            let (x, c) = if let Some(c) = number(b) { (a, c) } else { (b, number(a)?) };
            return ((2..1 << 32).contains(&c) && number(x).is_none()).then(|| self.scale(x, c, 0, self.fp.non_neg.contains(&span), &fail, None));
        }
        let d = if op == BinOp::Add { number(b)? } else { -number(b)? };
        let last = self.scaled.take()?;
        if last.to != self.out.len() || last.result != a || d.abs() >= 1 << 32 {
            return None;
        }
        // The product may be named again later, so it keeps its own variable.
        self.out.truncate(last.from);
        let r = self.scale(&last.x, last.c, d, last.positive && d >= 0, &last.fail, Some(&fail));
        line!(self, "int64_t {a} = (int64_t)((uint64_t){r} - (uint64_t)INT64_C({d}));");
        Some(r)
    }

    fn panic_if(&mut self, cond: &str, msg: &str, span: Span) {
        line!(self, "if (REV_UNLIKELY({cond})) rev_panic({}, {});", c_string(msg), self.at(span));
    }

    fn binary(&mut self, op: BinOp, lt: &Ty, rt: &Ty, a: &str, b: &str, span: Span) -> String {
        let result = if op.is_compare() { Ty::Bool } else { lt.clone() };
        if *lt == Ty::Str {
            return match op {
                BinOp::Eq => self.save(&result, &format!("rev_str_eq({a}, {b})")),
                BinOp::Ne => self.save(&result, &format!("!rev_str_eq({a}, {b})")),
                _ if op.is_compare() => self.save(&result, &format!("rev_str_cmp({a}, {b}) {} 0", op.text())),
                _ => {
                    let r = self.save(&result, "{0}");
                    line!(self, "rev_put_str(&{r}, {a});\nrev_put_str(&{r}, {b});");
                    r
                }
            };
        }
        let t = self.ty(lt);
        if self.variants(lt).is_some() {
            return self.save(&result, &format!("{a}.tag {} {b}.tag", op.text()));
        }
        if let Ty::Int(it) = lt {
            if op == BinOp::Add {
                if let Some((base_v, var_id)) = self.hoisted_bases.get(&span).cloned() {
                    let vname = self.local(var_id);
                    return self.save(lt, &format!("({t})({base_v} + {vname})"));
                }
            }
            let wrap = |c: &str| format!("({t})((uint64_t){a} {c} (uint64_t){b})");
            let msg = format!("overflow in `{}`", op.text());
            let no_ovf = self.unsafe_depth > 0 || self.fp.no_overflow.contains(&span) || self.hoisted_unchecked.contains(&span);
            let no_div = self.unsafe_depth > 0 || self.fp.no_div_check.contains(&span);
            let no_sh = self.unsafe_depth > 0 || self.fp.no_shift_check.contains(&span);
            if *it == IntTy::INT && !no_ovf && matches!(op, BinOp::Add | BinOp::Sub | BinOp::Mul) {
                if let Some(r) = self.by_constant(op, a, b, &msg, span) {
                    return r;
                }
            }
            match op {
                BinOp::Add if no_ovf => return self.save(lt, &format!("({t})({a} + {b})")),
                BinOp::Sub if no_ovf => return self.save(lt, &format!("({t})({a} - {b})")),
                BinOp::Mul if no_ovf => return self.save(lt, &format!("({t})({a} * {b})")),
                BinOp::Add => return self.checked("add", lt, a, b, &msg, span),
                BinOp::Sub => return self.checked("sub", lt, a, b, &msg, span),
                BinOp::Mul => return self.checked("mul", lt, a, b, &msg, span),
                BinOp::AddWrap => return self.save(lt, &wrap("+")),
                BinOp::SubWrap => return self.save(lt, &wrap("-")),
                BinOp::MulWrap => return self.save(lt, &wrap("*")),
                BinOp::Div | BinOp::Rem => {
                    if self.fp.non_neg.contains(&span) {
                        let sym = if op == BinOp::Div { "/" } else { "%" };
                        return self.save(lt, &format!("({t})((uint64_t){a} {sym} (uint64_t){b})"));
                    }
                    if !no_div {
                        self.panic_if(&format!("{b} == 0"), "division by zero", span);
                    }
                    if it.signed && op == BinOp::Rem {
                        return self.save(
                            lt,
                            &if no_div { format!("({t})({a} % {b})") } else { format!("{b} == -1 ? 0 : ({t})({a} % {b})") },
                        );
                    }
                    if it.signed && !no_div {
                        let min = self.int(it.lowest(), *it);
                        self.panic_if(&format!("{b} == -1 && {a} == {min}"), &msg, span);
                    }
                }
                BinOp::Shl | BinOp::Shr => {
                    self.ty(rt);
                    if !no_sh {
                        self.panic_if(&format!("(uint64_t){b} >= {}", it.bits), "shift amount is out of range", span);
                    }
                    if op == BinOp::Shl {
                        return self.save(lt, &format!("({t})((uint64_t){a} << {b})"));
                    }
                }
                _ => {}
            }
        }
        self.save(&result, &format!("{a} {} {b}", op.text()))
    }

    fn convert(&mut self, from: &Ty, to: &Ty, v: &str, span: Span) -> String {
        let t = self.ty(to);
        let msg = "this number does not fit in the new type";
        match (from, to) {
            (Ty::Int(_), Ty::Int(_)) if from != to => {
                if self.unsafe_depth > 0 || self.fp.no_overflow.contains(&span) {
                    self.save(to, &format!("({t}){v}"))
                } else {
                    self.checked("add", to, v, "0", msg, span)
                }
            }
            (Ty::Float(_), Ty::Int(i)) => {
                // Powers of two are exact as doubles. NaN fails both tests.
                let w = self.save(&Ty::Float(64), &format!("trunc({v})"));
                let (lo, hi) = (i.lowest() as f64, (i.highest() + 1) as f64);
                self.panic_if(&format!("!({w} >= {lo:e} && {w} < {hi:e})"), msg, span);
                self.save(to, &format!("({t}){w}"))
            }
            _ => self.save(to, &format!("({t}){v}")),
        }
    }

    fn hoist_for_range(
        &mut self,
        var: LocalId,
        idx_ty: &Ty,
        lo_v: &str,
        hi_v: &str,
        inclusive: bool,
        body: &[Stmt],
    ) -> HoistResult {
        let mut res = HoistResult { unchecked: vec![], bases: vec![], ptrs: vec![] };
        let Ty::Int(_) = idx_ty else { return res };

        let mut modified = HashSet::new();
        modified.insert(var);
        if !collect_pure_loop_mods(body, &mut modified) {
            return res;
        }

        let mut cands = vec![];
        collect_hoist_cands(body, var, &modified, &mut cands);
        // Drop any candidate whose check is already statically proven.
        cands.retain(|c| !self.fp.no_bounds_check.contains(&c.index_span));
        if cands.is_empty() {
            return res;
        }

        let t = self.ty(idx_ty);
        let mut inv_vars = Vec::with_capacity(cands.len());
        for c in &cands {
            if c.inv.is_some() {
                let v = self.fresh();
                line!(self, "{t} {v} = 0;");
                inv_vars.push(Some(v));
            } else {
                inv_vars.push(None);
            }
        }

        let cmp = if inclusive { "<=" } else { "<" };
        line!(self, "if ({lo_v} {cmp} {hi_v}) {{");
        let hi_last = if inclusive {
            hi_v.to_string()
        } else {
            self.save(idx_ty, &format!("({t})({hi_v} - 1)"))
        };

        for (c, inv_var) in cands.iter().zip(&inv_vars) {
            let list_place = {
                let l = self.local(c.list_id);
                if self.by_pointer(&self.f.locals[c.list_id]) { format!("(*{l})") } else { l }
            };
            if let (Some(inv_e), Some(inv_v), Some(add_span)) = (c.inv, inv_var, c.add_span) {
                let computed = self.value(inv_e);
                line!(self, "{inv_v} = {computed};");
                let min_i = if self.fp.no_overflow.contains(&add_span) {
                    self.save(idx_ty, &format!("({t})({inv_v} + {lo_v})"))
                } else {
                    self.checked("add", idx_ty, inv_v, lo_v, "overflow in `+`", add_span)
                };
                let max_i = if self.fp.no_overflow.contains(&add_span) {
                    self.save(idx_ty, &format!("({t})({inv_v} + {hi_last})"))
                } else {
                    self.checked("add", idx_ty, inv_v, &hi_last, "overflow in `+`", add_span)
                };
                line!(self, "rev_index({min_i}, {list_place}.len, {});", self.at(c.idx_span));
                line!(self, "rev_index({max_i}, {list_place}.len, {});", self.at(c.idx_span));
                self.hoisted_unchecked.insert(c.index_span);
                self.hoisted_unchecked.insert(add_span);
                self.hoisted_bases.insert(add_span, (inv_v.clone(), var));
                res.unchecked.push(c.index_span);
                res.unchecked.push(add_span);
                res.bases.push(add_span);
            } else {
                line!(self, "rev_index({lo_v}, {list_place}.len, {});", self.at(c.idx_span));
                line!(self, "rev_index({hi_last}, {list_place}.len, {});", self.at(c.idx_span));
                self.hoisted_unchecked.insert(c.index_span);
                res.unchecked.push(c.index_span);
            }
        }
        line!(self, "}}");
        // Cache `T * restrict` pointers for hoisted lists so inner loops avoid struct-field reloads.
        for c in &cands {
            if self.hoisted_ptrs.contains_key(&c.list_id) {
                continue;
            }
            if let Ty::List(elem) = &self.f.locals[c.list_id].ty {
                let elem_t = self.ty(elem);
                let list_place = {
                    let l = self.local(c.list_id);
                    if self.by_pointer(&self.f.locals[c.list_id]) { format!("(*{l})") } else { l }
                };
                let ptr_v = self.fresh();
                line!(self, "{elem_t} * restrict {ptr_v} = {list_place}.ptr;");
                self.hoisted_ptrs.insert(c.list_id, ptr_v);
                res.ptrs.push(c.list_id);
            }
        }
        res
    }

    /// Runs four turns of a loop at once, for loops like
    ///
    /// ```text
    /// for k in lo..hi { let x = ...  for j in 0..n { c[...] += x * b[...] } }
    /// ```
    ///
    /// where only the values added depend on `k`. Each element is then read and
    /// written once instead of four times. The additions keep their order, so the
    /// result is the same to the last bit. Returns where the ordinary loop has to
    /// go on.
    fn jam(&mut self, var: LocalId, ty: &Ty, lo_v: &str, hi_v: &str, body: &[Stmt]) -> Option<String> {
        let (Stmt::ForRange { var: j, lo, hi, inclusive: false, body: inner }, lets) = body.split_last()? else { return None };
        let [Stmt::Update { target, op: op @ (BinOp::Add | BinOp::Sub), value, .. }] = &inner[..] else { return None };
        let ExprKind::Index(list, idx) = &target.kind else { return None };
        let ExprKind::Local(into) = list.kind else { return None };
        let int = Ty::Int(IntTy::INT);
        if *ty != int || lo.ty != int || !matches!(target.ty, Ty::Float(_)) || !matches!(list.ty, Ty::List(_)) || value.mode != Mode::Value {
            return None;
        }
        let mut turn = HashSet::from([var]);
        for s in lets {
            let Stmt::Let(id, e) = s else { return None };
            if !matches!(e.ty, Ty::Int(_) | Ty::Float(_) | Ty::Bool) || !plain(e, &HashSet::from([into])) {
                return None;
            }
            turn.insert(*id);
        }
        turn.insert(into);
        if !plain(lo, &turn) || !plain(hi, &turn) || !plain(idx, &turn) || !plain(&value.expr, &HashSet::from([into])) {
            return None;
        }

        let start = self.out.len();
        let (s, t, item) = (self.fresh(), self.ty(&target.ty), self.fresh());
        line!(self, "int64_t {s} = {lo_v};");
        line!(self, "for (; {s} < {hi_v} && (uint64_t){hi_v} - (uint64_t){s} >= 4; {s} += 4) {{");
        let (mut range, mut sum, mut place, mut ptrs, mut ok) = (None, String::new(), String::new(), vec![], true);
        for turn in 0..4 {
            let k = self.fresh();
            line!(self, "const int64_t {k} = {s} + {turn};");
            self.alias.insert(var, k);
            for l in lets {
                let Stmt::Let(id, e) = l else { unreachable!() };
                let (v, t, name) = (self.full_value(e), self.ty(&e.ty), self.fresh());
                line!(self, "const {t} {name} = {v};");
                self.alias.insert(*id, name);
            }
            let (from, to) = range.get_or_insert_with(|| (self.full_value(lo), self.full_value(hi))).clone();
            let mut hoisted = self.hoist_for_range(*j, &lo.ty, &from, &to, false, inner);
            ptrs.append(&mut hoisted.ptrs);
            // What each turn adds goes into the shared inner loop.
            let before = std::mem::take(&mut self.out);
            if turn == 0 {
                ok = self.hoisted_unchecked.contains(&target.span) || self.fp.no_bounds_check.contains(&target.span);
                let i = self.full_value(idx);
                let list = match self.hoisted_ptrs.get(&into) {
                    Some(p) => p.clone(),
                    None => { ok = false; String::new() }
                };
                place = format!("{list}[{i}]");
                line!(self, "{t} {item} = {place};");
            }
            let v = self.full_value(&value.expr);
            line!(self, "{item} = {item} {} {v};", op.text());
            sum += &std::mem::replace(&mut self.out, before);
            for s in hoisted.unchecked { self.hoisted_unchecked.remove(&s); }
            for s in hoisted.bases { self.hoisted_bases.remove(&s); }
        }
        for id in ptrs { self.hoisted_ptrs.remove(&id); }
        self.alias.clear();
        // A check left inside would run in a different order than written.
        if !ok || sum.contains("rev_panic") || sum.contains("rev_index") {
            self.out.truncate(start);
            return None;
        }
        let ((from, to), j) = (range?, self.local(*j));
        line!(self, "for (int64_t {j} = {from}; {j} < {to}; {j}++)\n{{\n{sum}{place} = {item};\n}}\n}}");
        Some(s)
    }

    fn try_zero_fill_for_range(&mut self, idx_ty: &Ty, lo_v: &str, hi_v: &str, inclusive: bool, body: &[Stmt]) -> bool {
        if !matches!(idx_ty, Ty::Int(IntTy { signed: true, bits: 64 })) || body.len() != 1 {
            return false;
        }
        let Stmt::Expr(Expr { kind: ExprKind::Op(Op::Push, args), .. }) = &body[0] else {
            return false;
        };
        let ExprKind::Local(list_id) = args[0].expr.kind else {
            return false;
        };
        let is_zero = match &args[1].expr.kind {
            ExprKind::Int(0) | ExprKind::Bool(false) => true,
            ExprKind::Float(f) => *f == 0.0 && f.to_bits() == 0,
            _ => false,
        };
        if !is_zero {
            return false;
        }
        let list_ty = self.f.locals[list_id].ty.clone();
        let Ty::List(elem_ty) = &list_ty else {
            return false;
        };
        let n = self.ty(&list_ty);
        let et = self.ty(elem_ty);
        let l = self.local(list_id);
        let place = if self.by_pointer(&self.f.locals[list_id]) { format!("(*{l})") } else { l };
        let cmp = if inclusive { "<=" } else { "<" };
        let inc = if inclusive { 1 } else { 0 };
        let trips = self.fresh();
        line!(self, "if ({lo_v} {cmp} {hi_v}) {{");
        line!(self, "uint64_t {trips} = (uint64_t){hi_v} - (uint64_t){lo_v} + {inc}u;");
        line!(self, "if ({trips} > (uint64_t)INT64_MAX) rev_panic_memory();");
        line!(self, "int64_t {trips}_i = (int64_t){trips};");
        line!(self, "if ({place}.len > INT64_MAX - {trips}_i) rev_panic_memory();");
        line!(self, "reserve_{n}(&{place}, {place}.len + {trips}_i);");
        line!(self, "memset({place}.ptr + {place}.len, 0, (size_t){trips}_i * sizeof({et}));");
        line!(self, "{place}.len += {trips}_i;\n}}");
        true
    }

    fn auto_reserve_for_range(&mut self, idx_ty: &Ty, lo_v: &str, hi_v: &str, inclusive: bool, body: &[Stmt]) {
        if !matches!(idx_ty, Ty::Int(IntTy { signed: true, bits: 64 })) {
            return;
        }
        let mut counts: HashMap<LocalId, i64> = HashMap::new();
        for s in body {
            match s {
                Stmt::Expr(Expr { kind: ExprKind::Op(Op::Push, args), .. })
                    if matches!(args.first().map(|a| &a.expr.kind), Some(ExprKind::Local(_))) =>
                {
                    if let ExprKind::Local(id) = args[0].expr.kind {
                        *counts.entry(id).or_insert(0) += 1;
                    }
                }
                Stmt::If { .. } | Stmt::While { .. } | Stmt::ForRange { .. } | Stmt::ForEach { .. }
                | Stmt::Match { .. } | Stmt::Return(_) | Stmt::Break | Stmt::Continue => return,
                _ => {}
            }
        }
        if counts.is_empty() {
            return;
        }
        let cmp = if inclusive { "<=" } else { "<" };
        let inc = if inclusive { 1 } else { 0 };
        line!(self, "if ({lo_v} {cmp} {hi_v}) {{");
        let trips = self.fresh();
        line!(self, "uint64_t {trips} = (uint64_t){hi_v} - (uint64_t){lo_v} + {inc}u;");
        line!(self, "if ({trips} <= (1ULL << 30)) {{");
        for (id, k) in counts {
            let n = self.ty(&self.f.locals[id].ty.clone());
            let l = self.local(id);
            let place = if self.by_pointer(&self.f.locals[id]) { format!("(*{l})") } else { l };
            line!(self, "reserve_{n}(&{place}, {place}.len + (int64_t){trips} * {k});");
        }
        line!(self, "}}\n}}");
    }
}

/// Whether an expression only does arithmetic and reads, and none of `avoid`.
fn plain(e: &Expr, avoid: &HashSet<LocalId>) -> bool {
    match &e.kind {
        ExprKind::Int(_) | ExprKind::Float(_) | ExprKind::Bool(_) => true,
        ExprKind::Local(id) => !avoid.contains(id),
        ExprKind::Field(b, _) => plain(b, avoid),
        ExprKind::Index(b, i) => plain(b, avoid) && plain(i, avoid),
        ExprKind::Op(Op::Binary(_) | Op::Unary(_) | Op::Convert | Op::Len, args) => args.iter().all(|a| a.mode != Mode::Mut && plain(&a.expr, avoid)),
        _ => false,
    }
}

/// Returns `false` if the loop body has observable I/O, panics, or early exits
/// that make hoisting unsafe.
fn collect_pure_loop_mods(stmts: &[Stmt], modified: &mut HashSet<LocalId>) -> bool {
    fn expr_ok(e: &Expr, modified: &mut HashSet<LocalId>) -> bool {
        match &e.kind {
            ExprKind::Field(b, _) => expr_ok(b, modified),
            ExprKind::Index(b, i) => expr_ok(b, modified) && expr_ok(i, modified),
            ExprKind::Logic(_, a, b) => expr_ok(a, modified) && expr_ok(b, modified),
            ExprKind::If(c, a, b) => expr_ok(c, modified) && expr_ok(a, modified) && expr_ok(b, modified),
            ExprKind::Try(_) => false,
            ExprKind::Op(op, args) => {
                if matches!(op, Op::Print(_) | Op::Native(_) | Op::Call(_) | Op::Assert | Op::Push | Op::Pop | Op::Remove) {
                    return false;
                }
                for a in args {
                    if a.mode == Mode::Mut || !expr_ok(&a.expr, modified) {
                        return false;
                    }
                }
                true
            }
            _ => true,
        }
    }

    for s in stmts {
        match s {
            Stmt::Let(id, e) => {
                modified.insert(*id);
                if !expr_ok(e, modified) {
                    return false;
                }
            }
            Stmt::Assign { target, value } => {
                if !expr_ok(value, modified) || !expr_ok(target, modified) {
                    return false;
                }
                let mut cur = target;
                while let ExprKind::Field(b, _) | ExprKind::Index(b, _) = &cur.kind {
                    cur = b;
                }
                if let ExprKind::Local(id) = cur.kind {
                    if matches!(target.kind, ExprKind::Local(_)) {
                        modified.insert(id);
                    }
                }
            }
            Stmt::Update { target, value, .. } => {
                if !expr_ok(&value.expr, modified) || !expr_ok(target, modified) {
                    return false;
                }
                if let ExprKind::Local(id) = target.kind {
                    modified.insert(id);
                }
            }
            Stmt::Expr(e) => {
                if !expr_ok(e, modified) {
                    return false;
                }
            }
            Stmt::If { cond, then, els } => {
                if !expr_ok(cond, modified)
                    || !collect_pure_loop_mods(then, modified)
                    || !collect_pure_loop_mods(els, modified)
                {
                    return false;
                }
            }
            Stmt::While { .. } | Stmt::ForRange { .. } | Stmt::ForEach { .. } | Stmt::Match { .. }
            | Stmt::Unsafe(_) | Stmt::Return(_) | Stmt::Break | Stmt::Continue => return false,
        }
    }
    true
}

fn is_pure_invariant(e: &Expr, modified: &HashSet<LocalId>) -> bool {
    match &e.kind {
        ExprKind::Int(_) => true,
        ExprKind::Local(id) => !modified.contains(id),
        ExprKind::Op(Op::Binary(BinOp::Add | BinOp::Sub | BinOp::Mul), args) if args.len() == 2 => {
            is_pure_invariant(&args[0].expr, modified) && is_pure_invariant(&args[1].expr, modified)
        }
        _ => false,
    }
}

fn collect_hoist_cands<'a>(
    stmts: &'a [Stmt],
    var: LocalId,
    modified: &HashSet<LocalId>,
    out: &mut Vec<HoistCand<'a>>,
) {
    fn walk_expr<'a>(
        e: &'a Expr,
        var: LocalId,
        modified: &HashSet<LocalId>,
        out: &mut Vec<HoistCand<'a>>,
    ) {
        match &e.kind {
            ExprKind::Field(b, _) => walk_expr(b, var, modified, out),
            ExprKind::Index(b, idx) => {
                walk_expr(b, var, modified, out);
                walk_expr(idx, var, modified, out);
                if let ExprKind::Local(list_id) = b.kind {
                    if !modified.contains(&list_id) && matches!(b.ty, Ty::List(_)) {
                        match &idx.kind {
                            ExprKind::Local(v) if *v == var => {
                                out.push(HoistCand {
                                    list_id,
                                    inv: None,
                                    add_span: None,
                                    index_span: e.span,
                                    idx_span: idx.span,
                                });
                            }
                            ExprKind::Op(Op::Binary(BinOp::Add), args) if args.len() == 2 => {
                                let (a, b_e) = (&args[0].expr, &args[1].expr);
                                if matches!(b_e.kind, ExprKind::Local(v) if v == var) && is_pure_invariant(a, modified) {
                                    out.push(HoistCand {
                                        list_id,
                                        inv: Some(a),
                                        add_span: Some(idx.span),
                                        index_span: e.span,
                                        idx_span: idx.span,
                                    });
                                } else if matches!(a.kind, ExprKind::Local(v) if v == var) && is_pure_invariant(b_e, modified) {
                                    out.push(HoistCand {
                                        list_id,
                                        inv: Some(b_e),
                                        add_span: Some(idx.span),
                                        index_span: e.span,
                                        idx_span: idx.span,
                                    });
                                }
                            }
                            _ => {}
                        }
                    }
                }
            }
            ExprKind::Logic(_, a, b) => {
                walk_expr(a, var, modified, out);
                walk_expr(b, var, modified, out);
            }
            ExprKind::Op(_, args) => {
                for a in args {
                    walk_expr(&a.expr, var, modified, out);
                }
            }
            _ => {}
        }
    }

    for s in stmts {
        match s {
            Stmt::Let(_, e) | Stmt::Expr(e) => walk_expr(e, var, modified, out),
            Stmt::Assign { target, value } => {
                walk_expr(value, var, modified, out);
                walk_expr(target, var, modified, out);
            }
            Stmt::Update { target, value, .. } => {
                walk_expr(&value.expr, var, modified, out);
                walk_expr(target, var, modified, out);
            }
            Stmt::If { cond, then, els } => {
                walk_expr(cond, var, modified, out);
                collect_hoist_cands(then, var, modified, out);
                collect_hoist_cands(els, var, modified, out);
            }
            _ => {}
        }
    }
}

//! The ownership checker: moves, exclusive access, and lists being looped over.
//!
//! Borrows exist only as arguments and `for` variables, so everything is
//! decided inside one function. Operands follow the same two phases as
//! `codegen.rs`: first all values are evaluated, then all borrows are taken.
//! The two files must agree, or the checks here prove nothing.

use crate::diag::{Diag, Span};
use crate::hir::*;
use std::collections::{BTreeMap, HashSet};

#[derive(Clone, Default)]
struct State {
    /// Variables that may have been moved out of, and where.
    moved: BTreeMap<LocalId, Span>,
    /// Control cannot reach this point.
    dead: bool,
}

impl State {
    fn join(self, other: State) -> State {
        if self.dead {
            return other;
        }
        if other.dead {
            return self;
        }
        let mut moved = other.moved;
        moved.extend(self.moved);
        State { moved, dead: false }
    }
}

/// A place: a variable, then fields (`Some`) or list elements (`None`).
#[derive(Clone)]
struct Path {
    root: LocalId,
    steps: Vec<Option<usize>>,
}

impl Path {
    fn overlaps(&self, other: &Path) -> bool {
        self.root == other.root && self.steps.iter().zip(&other.steps).all(|(a, b)| a == b)
    }
}

#[derive(Default)]
struct LoopExits {
    breaks: Vec<State>,
    continues: Vec<State>,
}

#[derive(Clone, Copy, PartialEq)]
enum Hold {
    Loop,
    Match,
}

impl Hold {
    fn text(self) -> (&'static str, &'static str) {
        match self {
            Hold::Loop => ("looping over it", "the loop is reading this"),
            Hold::Match => ("`match` is looking inside it", "names in this case refer to parts of this"),
        }
    }
}

struct Owner<'a> {
    structs: &'a [Struct],
    f: &'a Func,
    st: State,
    /// Values being looped over or looked into by `match`.
    frozen: Vec<(Path, Span, Hold)>,
    loops: Vec<LoopExits>,
    diags: Vec<Diag>,
    seen: HashSet<(Span, &'static str)>,
}

pub fn check(prog: &Program) -> Vec<Diag> {
    let mut out = vec![];
    for f in &prog.funcs {
        if f.is_extern {
            continue;
        }
        let mut o = Owner {
            structs: &prog.structs,
            f,
            st: State::default(),
            frozen: vec![],
            loops: vec![],
            diags: vec![],
            seen: HashSet::new(),
        };
        o.block(&f.body);
        out.append(&mut o.diags);
    }
    out
}

impl Owner<'_> {
    /// Loop bodies may be visited more than once, so repeats are dropped.
    fn err(&mut self, d: Diag) {
        if self.seen.insert((d.span, d.code)) {
            self.diags.push(d);
        }
    }

    fn name(&self, id: LocalId) -> &str {
        &self.f.locals[id].name
    }

    fn block(&mut self, body: &[Stmt]) {
        for s in body {
            self.stmt(s);
        }
    }

    fn stmt(&mut self, s: &Stmt) {
        match s {
            Stmt::Let(id, e) => {
                self.value(e);
                self.st.moved.remove(id);
            }
            Stmt::Assign { target, value } => {
                self.value(value);
                self.prepare(target);
                if let ExprKind::Local(id) = target.kind {
                    self.check_frozen(&Path { root: id, steps: vec![] }, target.span);
                    self.st.moved.remove(&id);
                } else if let Some(p) = self.resolve(target) {
                    self.check_frozen(&p, target.span);
                }
            }
            Stmt::Update { target, value, .. } => {
                self.first_phase(value);
                self.prepare(target);
                if value.mode != Mode::Value && value.expr.is_place() {
                    self.resolve(&value.expr);
                }
                if let Some(p) = self.resolve(target) {
                    self.check_frozen(&p, target.span);
                }
            }
            Stmt::Expr(e) => self.value(e),
            Stmt::If { cond, then, els } => {
                self.value(cond);
                let before = self.st.clone();
                self.block(then);
                let after_then = std::mem::replace(&mut self.st, before);
                self.block(els);
                let after_else = std::mem::take(&mut self.st);
                self.st = after_then.join(after_else);
            }
            Stmt::While { cond, body } => {
                let endless = matches!(cond.kind, ExprKind::Bool(true));
                self.repeat(endless, |o| o.value(cond), body);
            }
            Stmt::Unsafe(body) => self.block(body),
            Stmt::ForRange { lo, hi, body, .. } => {
                self.value(lo);
                self.value(hi);
                self.repeat(false, |_| {}, body);
            }
            Stmt::ForEach { list, body, .. } => {
                let mut froze = false;
                if list.is_place() {
                    self.prepare(list);
                    if let Some(p) = self.resolve(list) {
                        self.frozen.push((p, list.span, Hold::Loop));
                        froze = true;
                    }
                } else {
                    self.value(list);
                }
                self.repeat(false, |_| {}, body);
                if froze {
                    self.frozen.pop();
                }
            }
            Stmt::Match { subject, own, arms, els } => {
                let mut place = None;
                if *own {
                    self.value(subject);
                } else {
                    self.prepare(subject);
                    place = self.resolve(subject);
                }
                let before = self.st.clone();
                let mut after = State { dead: true, ..State::default() };
                for arm in arms {
                    self.st = before.clone();
                    for (_, id) in &arm.binds {
                        self.st.moved.remove(id);
                    }
                    // Names for copied parts do not refer back to the subject.
                    let looks = arm.binds.iter().any(|(_, id)| moves(self.structs, &self.f.locals[*id].ty));
                    let hold = place.clone().filter(|_| looks);
                    let held = hold.is_some();
                    self.frozen.extend(hold.map(|p| (p, subject.span, Hold::Match)));
                    self.block(&arm.body);
                    if held {
                        self.frozen.pop();
                    }
                    after = after.join(std::mem::take(&mut self.st));
                }
                if let Some(e) = els {
                    self.st = before;
                    self.block(e);
                    after = after.join(std::mem::take(&mut self.st));
                }
                self.st = after;
            }
            Stmt::Return(e) => {
                if let Some(e) = e {
                    self.value(e);
                }
                self.st.dead = true;
            }
            Stmt::Break => {
                let st = self.st.clone();
                self.loops.last_mut().unwrap().breaks.push(st);
                self.st.dead = true;
            }
            Stmt::Continue => {
                let st = self.st.clone();
                self.loops.last_mut().unwrap().continues.push(st);
                self.st.dead = true;
            }
        }
    }

    /// Runs a loop until the state at its start stops changing. Each variable
    /// can only go from "fine" to "maybe moved", so this ends quickly.
    fn repeat(&mut self, endless: bool, head: impl Fn(&mut Self), body: &[Stmt]) {
        let mut entry = self.st.clone();
        loop {
            self.st = entry.clone();
            self.loops.push(LoopExits::default());
            head(self);
            let mut exit = self.st.clone();
            exit.dead |= endless;
            self.block(body);
            let exits = self.loops.pop().unwrap();
            let end = std::mem::take(&mut self.st);
            let back = exits.continues.into_iter().fold(end, State::join);
            let next = entry.clone().join(back);
            if next.moved.keys().eq(entry.moved.keys()) && next.dead == entry.dead {
                self.st = exits.breaks.into_iter().fold(exit, State::join);
                return;
            }
            entry = next;
        }
    }

    /// Evaluates `e` to a value, moving it out of its variable if it moves.
    fn value(&mut self, e: &Expr) {
        match &e.kind {
            ExprKind::Int(_) | ExprKind::Float(_) | ExprKind::Bool(_) | ExprKind::Str(_) => {}
            ExprKind::Local(_) | ExprKind::Field(..) | ExprKind::Index(..) => {
                self.prepare(e);
                self.resolve(e);
                if moves(self.structs, &e.ty) {
                    self.move_out(e);
                }
            }
            ExprKind::Logic(_, a, b) => {
                self.value(a);
                let skipped = self.st.clone();
                self.value(b);
                let ran = std::mem::take(&mut self.st);
                self.st = ran.join(skipped);
            }
            ExprKind::If(c, a, b) => {
                self.value(c);
                let before = self.st.clone();
                self.value(a);
                let then = std::mem::replace(&mut self.st, before);
                self.value(b);
                let other = std::mem::take(&mut self.st);
                self.st = then.join(other);
            }
            // Leaving early frees everything, so no state needs merging.
            ExprKind::Try(e) => self.value(e),
            ExprKind::Op(_, args) => self.operands(args),
        }
    }

    fn first_phase(&mut self, a: &Arg) {
        if a.mode == Mode::Value {
            self.value(&a.expr);
        } else {
            self.prepare(&a.expr);
        }
    }

    fn operands(&mut self, args: &[Arg]) {
        for a in args {
            self.first_phase(a);
        }
        let mut held: Vec<(Path, Mode, Span)> = vec![];
        for a in args.iter().filter(|a| a.mode != Mode::Value) {
            let Some(p) = self.resolve(&a.expr) else { continue };
            if a.mode == Mode::Mut {
                self.check_frozen(&p, a.expr.span);
            }
            let clash = held.iter().find(|h| h.0.overlaps(&p) && (h.1 == Mode::Mut || a.mode == Mode::Mut));
            if let Some((_, _, first)) = clash {
                let msg = format!("`{}` is lent twice in one call, and one of them can change it", self.name(p.root));
                let d = Diag::new("E0303", a.expr.span, msg)
                    .label("lent again here")
                    .note(*first, "first lent here")
                    .help("a value being changed cannot be used elsewhere in the same call; `clone` one of them");
                self.err(d);
            }
            held.push((p, a.mode, a.expr.span));
        }
    }

    /// Phase one for a borrow: evaluate the indexes and any temporary inside it.
    fn prepare(&mut self, e: &Expr) {
        match &e.kind {
            ExprKind::Local(_) => {}
            ExprKind::Field(b, _) => self.prepare(b),
            ExprKind::Index(b, i) => {
                self.prepare(b);
                self.value(i);
            }
            _ => self.value(e),
        }
    }

    /// Phase two: the place itself is accessed. `None` for temporaries.
    fn resolve(&mut self, e: &Expr) -> Option<Path> {
        match &e.kind {
            ExprKind::Local(id) => {
                // Forgetting the move after reporting it avoids follow-on errors.
                if let Some(at) = self.st.moved.remove(id) {
                    let name = self.name(*id).to_string();
                    let mut d = Diag::new("E0301", e.span, format!("`{name}` is used after it was moved"));
                    if at == e.span {
                        d = d.label("moved in an earlier pass of this loop");
                    } else {
                        d = d.label("used here").note(at, "moved here");
                    }
                    self.err(d.help(format!("to keep using it, move a copy instead: `clone({name})`")));
                }
                Some(Path { root: *id, steps: vec![] })
            }
            ExprKind::Field(b, i) => {
                let mut p = self.resolve(b)?;
                p.steps.push(Some(*i));
                Some(p)
            }
            ExprKind::Index(b, _) => {
                let mut p = self.resolve(b)?;
                p.steps.push(None);
                Some(p)
            }
            _ => None,
        }
    }

    fn check_frozen(&mut self, p: &Path, span: Span) {
        if let Some((_, at, hold)) = self.frozen.iter().find(|f| f.0.overlaps(p)) {
            let name = self.name(p.root);
            let d = Diag::new("E0306", span, format!("cannot change `{name}` while {}", hold.text().0))
                .note(*at, hold.text().1)
                .help(match hold {
                    Hold::Loop => format!("loop over indexes (`for i in 0..{name}.len()`), or over a `clone`"),
                    Hold::Match => "`clone` the part you need, or make the change after the `match`".into(),
                });
            self.err(d);
        }
    }

    fn move_out(&mut self, e: &Expr) {
        let ExprKind::Local(id) = e.kind else {
            let list = matches!(e.kind, ExprKind::Index(..));
            let what = if list { "list" } else { "struct" };
            let d = Diag::new("E0302", e.span, format!("cannot move a value out of a {what}"))
                .label("this would leave a hole behind")
                .help(if list { "copy it with `clone(...)`, or take it out with `remove`" } else { "take a copy with `clone(...)`" });
            self.err(d);
            return;
        };
        let l = &self.f.locals[id];
        if !matches!(l.kind, LocalKind::Let | LocalKind::Var | LocalKind::Own) {
            let help = match l.kind {
                LocalKind::Read => format!("take ownership with `own {0}`, or copy with `clone({0})`", l.name),
                _ => format!("copy it with `clone({})`", l.name),
            };
            let d = Diag::new("E0302", e.span, format!("`{}` is only borrowed, so it cannot be moved", l.name))
                .note(l.span, "borrowed here")
                .help(help);
            self.err(d);
            return;
        }
        let whole = Path { root: id, steps: vec![] };
        if let Some((_, at, hold)) = self.frozen.iter().find(|f| f.0.overlaps(&whole)) {
            let d = Diag::new("E0306", e.span, format!("cannot move `{}` while {}", l.name, hold.text().0));
            let d = d.note(*at, hold.text().1);
            self.err(d);
        }
        self.st.moved.insert(id, e.span);
    }
}

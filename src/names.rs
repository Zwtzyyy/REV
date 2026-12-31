//! Gives each package names of its own.
//!
//! Inside `greet`, `word` becomes `greet.word` before anything looks names up, so
//! two packages can define the same name. A file sees its own names first, then
//! what is built in, then those of the packages it imports.

use crate::ast::*;
use crate::diag::{suggest, Diag, Span};
use std::collections::{HashMap, HashSet};
use std::path::PathBuf;

#[derive(Default)]
pub struct Package {
    /// Empty for the program itself.
    pub name: String,
    pub home: PathBuf,
    pub uses: Vec<usize>,
    pub tree: Program,
}

const STYLE: &str = "style_";

fn built_in(n: &str) -> bool {
    crate::check::is_built_in(n) || crate::builtins::NATIVES.iter().any(|b| b.name == n)
}

/// `greet.word`, with the mark of a style in front of its own name only.
fn full(package: &str, name: &str) -> String {
    if package.is_empty() { name.into() } else { format!("{package}.{name}") }
}

/// Puts all packages into one program.
pub fn merge(mut all: Vec<Package>) -> Result<Program, Vec<Diag>> {
    let own: Vec<HashMap<String, bool>> = all.iter().map(|p| {
        let types = p.tree.structs.iter().map(|s| &s.name).chain(p.tree.enums.iter().map(|e| &e.name)).map(|n| (n.name.clone(), true));
        types.chain(p.tree.funcs.iter().map(|f| (f.name.name.clone(), false))).collect()
    }).collect();
    let mut out = Program::default();
    let mut diags = vec![];
    for i in 0..all.len() {
        let mut tree = std::mem::take(&mut all[i].tree);
        // Most programs use no packages and need none of this.
        if all.len() > 1 {
            let mut w = Walk { all: &all, own: &own, me: i, scopes: vec![], diags: &mut diags };
            w.program(&mut tree);
        }
        out.structs.extend(tree.structs);
        out.enums.extend(tree.enums);
        out.funcs.extend(tree.funcs);
        if i == 0 { out.tests = tree.tests; }
    }
    if diags.is_empty() { Ok(out) } else { Err(diags) }
}

struct Walk<'a> {
    all: &'a [Package],
    /// The names of each package, and whether each is a type.
    own: &'a [HashMap<String, bool>],
    me: usize,
    scopes: Vec<HashSet<String>>,
    diags: &'a mut Vec<Diag>,
}

impl Walk<'_> {
    fn local(&self, n: &str) -> bool {
        self.scopes.iter().any(|s| s.contains(n))
    }
    fn bind(&mut self, n: &Ident) {
        if let Some(s) = self.scopes.last_mut() { s.insert(n.name.clone()); }
    }
    /// The package that `alias` stands for in this one.
    fn package(&self, alias: &str) -> Option<usize> {
        self.all[self.me].uses.iter().copied().find(|&u| self.all[u].name == alias)
    }

    /// The full name of something of this kind, if it is not built in.
    fn find(&mut self, name: &str, types_only: bool, span: Span) -> Option<String> {
        let fits = |p: usize| self.own[p].get(name).is_some_and(|t| *t || !types_only);
        if fits(self.me) { return Some(full(&self.all[self.me].name, name)); }
        if built_in(name) { return None; }
        let from: Vec<&str> = self.all[self.me].uses.iter().filter(|u| fits(**u)).map(|u| self.all[*u].name.as_str()).collect();
        let shown = name.strip_prefix(STYLE).unwrap_or(name);
        if from.len() > 1 {
            let d = Diag::new("E0102", span, format!("both `{}` and `{}` have `{shown}`", from[0], from[1]));
            self.diags.push(d.help(format!("say which one, as in `{}.{shown}`", from[0])));
        }
        from.first().map(|p| full(p, name))
    }

    /// A name written as `package.name`.
    fn inside(&mut self, p: usize, name: &str, span: Span) -> String {
        if !self.own[p].contains_key(name) {
            let shown = |n: &str| n.strip_prefix(STYLE).unwrap_or(n).to_string();
            let mut d = Diag::new("E0104", span, format!("the package `{}` has no `{}`", self.all[p].name, shown(name)));
            d.help = suggest(name, self.own[p].keys().map(|k| k.as_str())).map(|h| h.replace(STYLE, ""));
            self.diags.push(d);
        }
        full(&self.all[p].name, name)
    }

    fn call(&mut self, id: &mut Ident) {
        if let Some((alias, name)) = id.name.clone().split_once('.') {
            // Written as one word: a type, a style or what `spawn` starts.
            match self.package(alias) {
                Some(p) => id.name = self.inside(p, name, id.span),
                None => {
                    let d = Diag::new("E0104", id.span, format!("there is no package called `{alias}` here"));
                    self.diags.push(d.help(format!("import it first: `import \"{alias}\"`")));
                }
            }
        } else if let Some(n) = self.find(&id.name, false, id.span) {
            id.name = n;
        }
    }

    fn program(&mut self, t: &mut Program) {
        let here = self.all[self.me].name.clone();
        for s in &mut t.structs {
            s.name.name = full(&here, &s.name.name);
            self.scopes = vec![s.type_params.iter().map(|p| p.name.clone()).collect()];
            for f in &mut s.fields { self.ty(&mut f.1); }
        }
        for e in &mut t.enums {
            e.name.name = full(&here, &e.name.name);
            self.scopes = vec![e.type_params.iter().map(|p| p.name.clone()).collect()];
            for v in e.variants.iter_mut().flat_map(|v| &mut v.1) { self.ty(&mut v.1); }
        }
        for f in &mut t.funcs {
            f.name.name = full(&here, &f.name.name);
            self.scopes = vec![f.type_params.iter().map(|p| p.name.clone()).collect()];
            for p in &mut f.params { self.ty(&mut p.ty); }
            if let Some(r) = &mut f.ret { self.ty(r); }
            for p in &f.params { self.bind(&p.name); }
            self.block(&mut f.body);
        }
        for t in &mut t.tests {
            self.scopes = vec![HashSet::new()];
            self.block(&mut t.body);
        }
    }

    fn ty(&mut self, t: &mut Type) {
        match t {
            Type::List(t) | Type::Array(t, _) => self.ty(t),
            Type::Name(n) => if !self.local(&n.name) { self.call(n) },
            Type::Of(n, inner) => {
                self.call(n);
                for t in inner { self.ty(t); }
            }
        }
    }

    fn block(&mut self, b: &mut Block) {
        self.scopes.push(HashSet::new());
        for s in b { self.stmt(s); }
        self.scopes.pop();
    }

    fn stmt(&mut self, s: &mut Stmt) {
        match &mut s.kind {
            StmtKind::Let { name, ty, init, .. } => {
                if let Some(t) = ty { self.ty(t); }
                self.expr(init);
                self.bind(name);
            }
            StmtKind::Assign { target, value, .. } => { self.expr(target); self.expr(value); }
            StmtKind::Expr(e) => self.expr(e),
            StmtKind::If { cond, then, els } => { self.expr(cond); self.block(then); self.block(els); }
            StmtKind::While { cond, body } => { self.expr(cond); self.block(body); }
            StmtKind::Unsafe(b) => self.block(b),
            StmtKind::For { name, iter, body } => {
                match iter {
                    Iter::Range { lo, hi, .. } => { self.expr(lo); self.expr(hi); }
                    Iter::Each(e) => self.expr(e),
                }
                self.scopes.push(HashSet::from([name.name.clone()]));
                self.block(body);
                self.scopes.pop();
            }
            StmtKind::Match { subject, arms, els, .. } => {
                self.expr(subject);
                for a in arms {
                    self.scopes.push(HashSet::new());
                    for p in &mut a.patterns {
                        match p {
                            Pattern::Variant { binds, .. } => for b in binds { self.bind(b); },
                            Pattern::Value(e) => self.expr(e),
                        }
                    }
                    self.block(&mut a.body);
                    self.scopes.pop();
                }
                if let Some(b) = els { self.block(b); }
            }
            StmtKind::Return(e) => if let Some(e) = e { self.expr(e) },
            StmtKind::Break | StmtKind::Continue => {}
        }
    }

    /// If this is the name of an imported package and not of a variable.
    fn alias(&self, e: &Expr) -> Option<usize> {
        match &e.kind {
            ExprKind::Name(n) if !self.local(n) => self.package(n),
            _ => None,
        }
    }

    fn expr(&mut self, e: &mut Expr) {
        let span = e.span;
        match &mut e.kind {
            ExprKind::Int(_) | ExprKind::Float(_) | ExprKind::Bool(_) => {}
            ExprKind::Str(pieces) => for p in pieces { if let StrPiece::Expr(e) = p { self.expr(e); } },
            // A variable is always local, so any other name is that of an enum.
            ExprKind::Name(n) => if !self.local(n) {
                if let Some(f) = self.find(&n.clone(), true, span) { *n = f; }
            },
            ExprKind::List(l) => for e in l { self.expr(e); },
            ExprKind::ArrayRepeat(a, _) | ExprKind::Try(a) | ExprKind::Unary(_, a) => self.expr(a),
            ExprKind::Field(b, name) => match self.alias(b) {
                Some(p) => e.kind = ExprKind::Name(self.inside(p, &name.name.clone(), span)),
                None => self.expr(b),
            },
            ExprKind::Index(a, b) | ExprKind::Binary(_, a, b) => { self.expr(a); self.expr(b); }
            ExprKind::If(a, b, c) => { self.expr(a); self.expr(b); self.expr(c); }
            ExprKind::Call { name, type_args, args, method } => {
                for t in type_args { self.ty(t); }
                let from = if *method { self.alias(&args[0].expr) } else { None };
                if let Some(p) = from {
                    args.remove(0);
                    *method = false;
                    name.name = self.inside(p, &name.name.clone(), name.span);
                } else if !(*method && self.names_type(&args[0].expr)) {
                    self.call(name);
                }
                // `by` lists fields, which are not names of their own.
                let sort = name.name == "sort";
                for a in args { if !(sort && a.name.as_ref().is_some_and(|n| n.name == "by")) { self.expr(&mut a.expr); } }
            }
            ExprKind::Spawn { name, type_args, args } => {
                self.call(name);
                for t in type_args { self.ty(t); }
                for a in args { self.expr(&mut a.expr); }
            }
        }
    }

    /// In `Shape.box(1)`, `box` is a variant and not a function.
    fn names_type(&self, e: &Expr) -> bool {
        let typed = |p: usize, n: &str| self.own[p].get(n) == Some(&true);
        match &e.kind {
            ExprKind::Name(n) => !self.local(n) && (typed(self.me, n) || self.all[self.me].uses.iter().any(|u| typed(*u, n))),
            ExprKind::Field(b, n) => self.alias(b).is_some_and(|p| typed(p, &n.name)),
            _ => false,
        }
    }
}

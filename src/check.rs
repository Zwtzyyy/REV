//! Resolves names, infers and checks types, checks mutability.

use crate::ast::{self, Access, BinOp, UnOp};
use crate::builtins::NATIVES;
use crate::diag::{suggest, Diag, Span};
use crate::hir::*;
use std::collections::HashMap;

pub const BUILTINS: &[&str] = &[
    "print", "len", "push", "pop", "remove", "clear", "reserve", "sort", "reverse", "clone", "assert", "sqrt",
    "some", "none", "ok", "error", "get_or",
];
pub const MAP_OPS: &[&str] = &["set", "get", "has", "del", "keys"];
/// Names that no program may define.
pub fn is_built_in(name: &str) -> bool {
    BUILTINS.contains(&name) || GENERIC.contains(&name) || TYPES.iter().any(|t| t.0 == name)
}
/// Types with something inside, which need brackets.
const GENERIC: &[&str] = &["Option", "Result", "Map", "Task"];
const TYPES: &[(&str, Ty)] = &[
    ("int", Ty::Int(IntTy::INT)),
    ("i8", Ty::Int(IntTy { signed: true, bits: 8 })),
    ("i16", Ty::Int(IntTy { signed: true, bits: 16 })),
    ("i32", Ty::Int(IntTy { signed: true, bits: 32 })),
    ("i64", Ty::Int(IntTy::INT)),
    ("u8", Ty::Int(IntTy { signed: false, bits: 8 })),
    ("u16", Ty::Int(IntTy { signed: false, bits: 16 })),
    ("u32", Ty::Int(IntTy { signed: false, bits: 32 })),
    ("u64", Ty::Int(IntTy { signed: false, bits: 64 })),
    ("float", Ty::Float(64)),
    ("f32", Ty::Float(32)),
    ("bool", Ty::Bool),
    ("str", Ty::Str),
];

struct Sig {
    span: Span,
    params: Vec<(String, Access, Ty)>,
    ret: Ty,
}

#[derive(Default)]
struct Checker {
    diags: Vec<Diag>,
    structs: Vec<Struct>,
    struct_names: HashMap<String, (usize, Span)>,
    sigs: Vec<Sig>,
    func_names: HashMap<String, usize>,
    // Generics:
    type_subst: HashMap<String, Ty>,
    generic_structs: HashMap<String, ast::Struct>,
    generic_enums: HashMap<String, ast::Enum>,
    generic_funcs: HashMap<String, ast::Func>,
    mono_funcs: Vec<(usize, Func)>,
    // Per function:
    ret: Option<Ty>,
    locals: Vec<Local>,
    scopes: Vec<Vec<LocalId>>,
    loops: usize,
}

pub fn check(prog: &ast::Program) -> Result<Program, Vec<Diag>> {
    let mut c = Checker::default();
    c.declare_types(prog);
    if !c.diags.is_empty() {
        return Err(c.diags);
    }
    let non_generic = c.declare_funcs(&prog.funcs);
    let mut funcs = vec![];
    for (ast_i, sig_i) in non_generic {
        funcs.push(c.func(&prog.funcs[ast_i], sig_i));
    }
    c.mono_funcs.sort_by_key(|(idx, _)| *idx);
    for (_, mf) in std::mem::take(&mut c.mono_funcs) {
        funcs.push(mf);
    }
    let main = c.func_names.get("main").copied();
    match main {
        None => {
            let d = Diag::new("E0101", Span { lo: 0, hi: 0 }, "this program has no `main` function");
            c.diags.push(d.help("add `fn main() { ... }`; the program starts there"));
        }
        Some(m) => {
            let sig = &c.sigs[m];
            if !sig.params.is_empty() || !is_nothing(&sig.ret) {
                c.diags.push(Diag::new("E0101", sig.span, "`main` takes no parameters and returns nothing or `Result`"));
            }
        }
    }
    match main {
        Some(main) if c.diags.is_empty() => Ok(Program { structs: c.structs, funcs, main }),
        _ => Err(c.diags),
    }
}

/// True if control can never run off the end of the block.
fn always_leaves(body: &[Stmt]) -> bool {
    body.iter().any(|s| match s {
        Stmt::Return(_) => true,
        Stmt::If { then, els, .. } => always_leaves(then) && always_leaves(els),
        Stmt::While { cond, body } => matches!(cond.kind, ExprKind::Bool(true)) && !has_break(body),
        Stmt::Unsafe(body) => always_leaves(body),
        Stmt::Match { arms, els, .. } => {
            arms.iter().all(|a| always_leaves(&a.body)) && els.as_ref().is_none_or(|e| always_leaves(e))
        }
        _ => false,
    })
}

fn has_break(body: &[Stmt]) -> bool {
    body.iter().any(|s| match s {
        Stmt::Break => true,
        Stmt::If { then, els, .. } => has_break(then) || has_break(els),
        Stmt::Unsafe(body) => has_break(body),
        Stmt::Match { arms, els, .. } => {
            arms.iter().any(|a| has_break(&a.body)) || els.as_ref().is_some_and(|e| has_break(e))
        }
        _ => false,
    })
}

/// Functions returning these may simply end.
fn is_nothing(ty: &Ty) -> bool {
    match ty {
        Ty::Result(t) => **t == Ty::Nothing,
        t => *t == Ty::Nothing,
    }
}

/// The struct or enum stored directly inside a value of this type.
fn held(ty: &Ty) -> Option<usize> {
    match ty {
        Ty::Struct(i) => Some(*i),
        Ty::Option(t) | Ty::Result(t) => held(t),
        _ => None,
    }
}

/// Made only of number literals, so its type can come from the other operand.
fn is_flexible(e: &ast::Expr) -> bool {
    match &e.kind {
        ast::ExprKind::Int(_) | ast::ExprKind::Float(_) => true,
        ast::ExprKind::Unary(_, e) => is_flexible(e),
        ast::ExprKind::Binary(_, a, b) | ast::ExprKind::If(_, a, b) => is_flexible(a) && is_flexible(b),
        _ => false,
    }
}

/// Whether the other side of an `if` has to say what type this is.
fn is_vague(e: &ast::Expr) -> bool {
    match &e.kind {
        ast::ExprKind::Name(n) => n == "none",
        ast::ExprKind::List(items) => items.is_empty(),
        ast::ExprKind::Call { name, type_args, args, .. } => {
            matches!(name.name.as_str(), "ok" | "error") || (name.name == "Map" && type_args.is_empty() && args.is_empty())
        }
        ast::ExprKind::If(_, a, b) => is_vague(a) && is_vague(b),
        _ => is_flexible(e),
    }
}

/// The type number literals should take, given the operands around them: one
/// float literal makes its whole-number neighbours floats too.
fn literal_type(a: &ast::Expr, b: &ast::Expr, want: Option<&Ty>) -> Option<Ty> {
    fn has_float(e: &ast::Expr) -> bool {
        match &e.kind {
            ast::ExprKind::Float(_) => true,
            ast::ExprKind::Unary(_, e) => has_float(e),
            ast::ExprKind::Binary(_, a, b) | ast::ExprKind::If(_, a, b) => has_float(a) || has_float(b),
            _ => false,
        }
    }
    match want {
        Some(Ty::Float(_)) => want.cloned(),
        _ if has_float(a) || has_float(b) => Some(Ty::Float(64)),
        _ => want.cloned(),
    }
}

impl Checker {
    fn err(&mut self, d: Diag) {
        self.diags.push(d);
    }

    fn show(&self, ty: &Ty) -> String {
        show(&self.structs, ty)
    }

    fn moves(&self, ty: &Ty) -> bool {
        moves(&self.structs, ty)
    }

    // ---- declarations ----

    fn name_is_taken(&mut self, id: &ast::Ident) -> bool {
        let first = self.struct_names.get(&id.name).map(|s| s.1);
        let first = first.or_else(|| self.func_names.get(&id.name).map(|f| self.sigs[*f].span));
        let mut d = Diag::new("E0102", id.span, format!("the name `{}` is already taken", id.name));
        if let Some(s) = first {
            d = d.note(s, "first defined here");
        } else if is_built_in(id.name.rsplit('.').next().unwrap()) {
            d = d.help("this name is built into Rev; pick another");
        } else {
            return false;
        }
        self.err(d);
        true
    }

    fn declare_types(&mut self, prog: &ast::Program) {
        let mut structs = vec![];
        let mut enums = vec![];
        for s in &prog.structs {
            if !s.type_params.is_empty() {
                if !self.name_is_taken(&s.name) {
                    self.unique(s.type_params.iter(), "type parameter");
                    self.generic_structs.insert(s.name.name.clone(), ast::Struct {
                        name: s.name.clone(),
                        type_params: s.type_params.clone(),
                        fields: s.fields.clone(),
                    });
                }
                continue;
            }
            if let Some(i) = self.declare_type(&s.name) {
                structs.push((i, s));
            }
        }
        for e in &prog.enums {
            if !e.type_params.is_empty() {
                if !self.name_is_taken(&e.name) {
                    self.unique(e.type_params.iter(), "type parameter");
                    self.generic_enums.insert(e.name.name.clone(), ast::Enum {
                        name: e.name.clone(),
                        type_params: e.type_params.clone(),
                        variants: e.variants.clone(),
                    });
                }
                continue;
            }
            if let Some(i) = self.declare_type(&e.name) {
                enums.push((i, e));
            }
        }
        // Everything each type stores, with where it was written.
        let mut parts: Vec<Vec<(Span, Ty)>> = vec![vec![]; self.structs.len()];
        for (i, s) in structs {
            self.unique(s.fields.iter().map(|f| &f.0), "field");
            for (name, ty) in &s.fields {
                let ty = self.ty(ty);
                parts[i].push((name.span, ty.clone()));
                self.structs[i].fields.push((name.name.clone(), ty));
            }
        }
        for (i, e) in enums {
            self.unique(e.variants.iter().map(|v| &v.0), "variant");
            if e.variants.is_empty() || e.variants.len() > 250 {
                let d = Diag::new("E0112", e.name.span, "an enum needs between 1 and 250 variants");
                self.err(d);
            }
            for (name, values) in &e.variants {
                self.unique(values.iter().map(|v| &v.0), "value");
                let mut tys = vec![];
                for (n, t) in values {
                    let ty = self.ty(t);
                    parts[i].push((n.span, ty.clone()));
                    tys.push(ty);
                }
                self.structs[i].variants.push(Variant { name: name.name.clone(), values: tys });
            }
        }
        // 0 = unvisited, 1 = in progress, 2 = done
        let mut state = vec![0; parts.len()];
        for i in 0..parts.len() {
            self.finish_type(i, &parts, &mut state);
        }
    }

    fn declare_type(&mut self, name: &ast::Ident) -> Option<usize> {
        if self.name_is_taken(name) {
            return None;
        }
        let i = self.structs.len();
        self.struct_names.insert(name.name.clone(), (i, name.span));
        self.structs.push(Struct { name: name.name.clone(), fields: vec![], variants: vec![], moves: false });
        Some(i)
    }

    fn unique<'a>(&mut self, names: impl Iterator<Item = &'a ast::Ident>, what: &str) {
        let mut seen: HashMap<&str, Span> = HashMap::new();
        for n in names {
            if let Some(first) = seen.insert(&n.name, n.span) {
                let d = Diag::new("E0102", n.span, format!("the {what} `{}` appears twice", n.name));
                self.err(d.note(first, "first here"));
            }
        }
    }

    /// Rejects infinitely large types and works out which ones move.
    fn finish_type(&mut self, i: usize, parts: &[Vec<(Span, Ty)>], state: &mut [u8]) {
        if state[i] == 2 {
            return;
        }
        state[i] = 1;
        for (span, ty) in &parts[i] {
            if let Some(j) = held(ty) {
                if state[j] == 1 {
                    let name = &self.structs[j].name;
                    let d = Diag::new("E0103", *span, format!("`{name}` would contain itself"))
                        .label("this makes its size infinite")
                        .help(format!("use a list: `[{name}]`"));
                    self.err(d);
                    continue;
                }
                self.finish_type(j, parts, state);
            }
            self.structs[i].moves |= self.moves(ty);
        }
        state[i] = 2;
    }

    fn declare_funcs(&mut self, decls: &[ast::Func]) -> Vec<(usize, usize)> {
        let mut out = vec![];
        for (ast_i, f) in decls.iter().enumerate() {
            if !f.type_params.is_empty() {
                if !self.name_is_taken(&f.name) && !self.generic_funcs.contains_key(&f.name.name) {
                    self.unique(f.type_params.iter(), "type parameter");
                    self.generic_funcs.insert(f.name.name.clone(), ast::Func {
                        is_extern: f.is_extern,
                        name: f.name.clone(),
                        type_params: f.type_params.clone(),
                        params: f.params.clone(),
                        ret: f.ret.clone(),
                        body: f.body.clone(),
                        end: f.end,
                    });
                }
                continue;
            }
            let i = self.sigs.len();
            if !self.name_is_taken(&f.name) {
                self.func_names.insert(f.name.name.clone(), i);
            }
            let params = f.params.iter().map(|p| (p.name.name.clone(), p.access, self.ty(&p.ty))).collect();
            let ret = f.ret.as_ref().map_or(Ty::Nothing, |t| self.ty(t));
            self.sigs.push(Sig { span: f.name.span, params, ret });
            out.push((ast_i, i));
        }
        out
    }

    fn mangle(&self, base: &str, tys: &[Ty]) -> String {
        let mut s = format!("{base}__");
        for (i, t) in tys.iter().enumerate() {
            if i > 0 {
                s.push_str("__");
            }
            s.push_str(&self.ty_key(t));
        }
        s
    }

    fn ty_key(&self, ty: &Ty) -> String {
        match ty {
            Ty::Int(it) => format!("{}{}", if it.signed { "i" } else { "u" }, it.bits),
            Ty::Float(b) => format!("f{b}"),
            Ty::Bool => "bool".into(),
            Ty::Str => "str".into(),
            Ty::List(t) => format!("L_{}", self.ty_key(t)),
            Ty::Array(t, n) => format!("A_{n}_{}", self.ty_key(t)),
            Ty::Map(k, v) => format!("M_{}_{}", self.ty_key(k), self.ty_key(v)),
            Ty::Task(t) => format!("T_{}", self.ty_key(t)),
            Ty::Option(t) => format!("O_{}", self.ty_key(t)),
            Ty::Result(t) => format!("R_{}", self.ty_key(t)),
            Ty::Struct(i) => self.structs[*i].name.clone(),
            Ty::Nothing => "void".into(),
            Ty::Error => "err".into(),
        }
    }

    fn instantiate_struct(&mut self, name: &str, args: &[Ty], span: Span) -> Ty {
        let mangled = self.mangle(name, args);
        if let Some(&(idx, _)) = self.struct_names.get(&mangled) {
            return Ty::Struct(idx);
        }
        if let Some(gs) = self.generic_structs.get(name).cloned() {
            if args.len() != gs.type_params.len() {
                self.err(Diag::new("E0104", span, format!("`{name}` expects {} type argument(s), got {}", gs.type_params.len(), args.len())));
                return Ty::Error;
            }
            let idx = self.structs.len();
            self.struct_names.insert(mangled.clone(), (idx, gs.name.span));
            self.structs.push(Struct { name: mangled, fields: vec![], variants: vec![], moves: false });
            let old_subst = std::mem::take(&mut self.type_subst);
            for (tp, ty) in gs.type_params.iter().zip(args) {
                self.type_subst.insert(tp.name.clone(), ty.clone());
            }
            let mut fields = vec![];
            let mut any_moves = false;
            for (fname, fty) in &gs.fields {
                let t = self.ty(fty);
                any_moves |= self.moves(&t);
                fields.push((fname.name.clone(), t));
            }
            self.type_subst = old_subst;
            self.structs[idx].fields = fields;
            self.structs[idx].moves = any_moves;
            return Ty::Struct(idx);
        }
        if let Some(ge) = self.generic_enums.get(name).cloned() {
            if args.len() != ge.type_params.len() {
                self.err(Diag::new("E0104", span, format!("`{name}` expects {} type argument(s), got {}", ge.type_params.len(), args.len())));
                return Ty::Error;
            }
            let idx = self.structs.len();
            self.struct_names.insert(mangled.clone(), (idx, ge.name.span));
            self.structs.push(Struct { name: mangled, fields: vec![], variants: vec![], moves: false });
            let old_subst = std::mem::take(&mut self.type_subst);
            for (tp, ty) in ge.type_params.iter().zip(args) {
                self.type_subst.insert(tp.name.clone(), ty.clone());
            }
            let mut variants = vec![];
            let mut any_moves = false;
            for (vname, vfields) in &ge.variants {
                let mut vtys = vec![];
                for (_, ft) in vfields {
                    let t = self.ty(ft);
                    any_moves |= self.moves(&t);
                    vtys.push(t);
                }
                variants.push(Variant { name: vname.name.clone(), values: vtys });
            }
            self.type_subst = old_subst;
            self.structs[idx].variants = variants;
            self.structs[idx].moves = any_moves;
            return Ty::Struct(idx);
        }
        let d = Diag::new("E0104", span, format!("`{name}` cannot have a type in brackets"));
        self.err(d.help("only `Option[T]`, `Result[T]`, and generic types do; a list is written `[T]`"));
        Ty::Error
    }

    fn ty(&mut self, t: &ast::Type) -> Ty {
        match t {
            ast::Type::List(t) => match self.ty(t) {
                Ty::Error => Ty::Error,
                t => Ty::List(Box::new(t)),
            },
            ast::Type::Array(t, n) => match self.ty(t) {
                Ty::Error => Ty::Error,
                t => Ty::Array(Box::new(t), *n),
            },
            ast::Type::Of(id, args) => {
                let resolved: Vec<Ty> = args.iter().map(|a| self.ty(a)).collect();
                if resolved.iter().any(|t| *t == Ty::Error) {
                    return Ty::Error;
                }
                match id.name.as_str() {
                    "Option" if resolved.len() == 1 => Ty::Option(Box::new(resolved.into_iter().next().unwrap())),
                    "Result" if resolved.len() == 1 => Ty::Result(Box::new(resolved.into_iter().next().unwrap())),
                    "Task" if resolved.len() == 1 => Ty::Task(Box::new(resolved.into_iter().next().unwrap())),
                    "Map" if resolved.len() == 2 => {
                        let mut it = resolved.into_iter();
                        let (k, v) = (it.next().unwrap(), it.next().unwrap());
                        if !matches!(k, Ty::Int(_) | Ty::Bool | Ty::Str) {
                            self.err(Diag::new("E0104", id.span, "Map keys must be numbers, `bool`, or `str`"));
                            return Ty::Error;
                        }
                        Ty::Map(Box::new(k), Box::new(v))
                    }
                    "Option" | "Result" | "Task" => {
                        self.err(Diag::new("E0104", id.span, format!("`{}` expects 1 type argument", id.name)));
                        Ty::Error
                    }
                    "Map" => {
                        self.err(Diag::new("E0104", id.span, "`Map` expects 2 type arguments, like `Map[str, int]`"));
                        Ty::Error
                    }
                    _ => self.instantiate_struct(&id.name, &resolved, id.span),
                }
            }
            ast::Type::Name(id) if id.name == "Result" => Ty::Result(Box::new(Ty::Nothing)),
            ast::Type::Name(id) if id.name == "Option" => {
                let d = Diag::new("E0104", id.span, "say what the Option may hold");
                self.err(d.help("for example `Option[int]`"));
                Ty::Error
            }
            ast::Type::Name(id) => {
                if let Some(t) = self.type_subst.get(&id.name) {
                    return t.clone();
                }
                if let Some(t) = TYPES.iter().find(|t| t.0 == id.name) {
                    return t.1.clone();
                }
                if let Some(s) = self.struct_names.get(&id.name) {
                    return Ty::Struct(s.0);
                }
                let known = TYPES.iter().map(|t| t.0).chain(self.struct_names.keys().map(|s| s.as_str()));
                let mut d = Diag::new("E0104", id.span, format!("there is no type called `{}`", id.name));
                d.help = suggest(&id.name, known);
                self.err(d);
                Ty::Error
            }
        }
    }

    // ---- functions and statements ----

    fn func(&mut self, f: &ast::Func, index: usize) -> Func {
        self.locals = vec![];
        self.scopes = vec![vec![]];
        self.loops = 0;
        let ret = self.sigs[index].ret.clone();
        self.ret = Some(ret.clone());
        let mut params = vec![];
        for (i, p) in f.params.iter().enumerate() {
            let kind = match p.access {
                Access::Read => LocalKind::Read,
                Access::Mut => LocalKind::Mut,
                Access::Own => LocalKind::Own,
            };
            let ty = self.sigs[index].params[i].2.clone();
            if f.is_extern && !matches!(ty, Ty::Int(_) | Ty::Float(_) | Ty::Bool | Ty::Str | Ty::Error) {
                self.err(Diag::new("E0106", p.name.span, "extern functions can only take numbers, `bool`, or `str`"));
            }
            params.push(self.declare(&p.name, ty, kind));
        }
        if f.is_extern {
            if !matches!(ret, Ty::Int(_) | Ty::Float(_) | Ty::Bool | Ty::Str | Ty::Nothing | Ty::Error) {
                self.err(Diag::new("E0106", f.name.span, "extern functions can only return numbers, `bool`, `str`, or nothing"));
            }
            return Func {
                at: f.name.span,
                is_extern: true,
                name: f.name.name.clone(),
                params,
                ret,
                locals: std::mem::take(&mut self.locals),
                body: vec![],
            };
        }
        let body = self.block(&f.body);
        if !is_nothing(&ret) && !always_leaves(&body) {
            let d = Diag::new("E0105", f.end, format!("`{}` can end without returning a value", f.name.name))
                .label("the end is reachable")
                .note(f.name.span, format!("promises to return {}", self.show(&ret)));
            self.err(d);
        }
        Func { is_extern: false, at: f.name.span, name: f.name.name.clone(), params, ret, locals: std::mem::take(&mut self.locals), body }
    }

    fn find(&self, name: &str) -> Option<LocalId> {
        self.scopes.iter().flatten().copied().find(|l| self.locals[*l].name == name)
    }

    fn declare(&mut self, id: &ast::Ident, ty: Ty, kind: LocalKind) -> LocalId {
        if id.name == "none" {
            self.err(Diag::new("E0102", id.span, "`none` always means a missing value; pick another name"));
        } else if let Some(old) = self.find(&id.name) {
            let d = Diag::new("E0102", id.span, format!("`{}` already exists here", id.name))
                .note(self.locals[old].span, "first declared here")
                .help("pick another name, or assign to the existing variable with `=`");
            self.err(d);
        }
        self.locals.push(Local { name: id.name.clone(), ty, kind, span: id.span });
        self.scopes.last_mut().unwrap().push(self.locals.len() - 1);
        self.locals.len() - 1
    }

    fn block(&mut self, b: &ast::Block) -> Vec<Stmt> {
        self.scopes.push(vec![]);
        let out = b.iter().filter_map(|s| self.stmt(s)).collect();
        self.scopes.pop();
        out
    }

    fn loop_body(&mut self, b: &ast::Block) -> Vec<Stmt> {
        self.loops += 1;
        let out = self.block(b);
        self.loops -= 1;
        out
    }

    fn stmt(&mut self, s: &ast::Stmt) -> Option<Stmt> {
        Some(match &s.kind {
            ast::StmtKind::Let { var, name, ty, init } => {
                let want = ty.as_ref().map(|t| self.ty(t));
                let init = match &want {
                    Some(t) => self.expect(init, t),
                    None => self.value(init, None),
                };
                let ty = want.unwrap_or_else(|| init.ty.clone());
                let kind = if *var { LocalKind::Var } else { LocalKind::Let };
                Stmt::Let(self.declare(name, ty, kind), init)
            }
            ast::StmtKind::Assign { target, op, value } => {
                let target = self.value(target, None);
                if target.ty != Ty::Error {
                    self.require_mutable(&target, "change");
                }
                let Some(op) = *op else {
                    let value = self.expect(value, &target.ty);
                    return Some(Stmt::Assign { target, value });
                };
                let shift = matches!(op, BinOp::Shl | BinOp::Shr);
                let value = if shift { self.value(value, None) } else { self.expect(value, &target.ty) };
                self.check_operator(op, &target.ty, &value.ty, s.span);
                let mode = if self.moves(&value.ty) { Mode::Read } else { Mode::Value };
                Stmt::Update { target, op, value: Arg { mode, expr: value }, span: s.span }
            }
            ast::StmtKind::Expr(e) => {
                if !matches!(e.kind, ast::ExprKind::Call { .. } | ast::ExprKind::Try(_)) {
                    self.expr(e, None);
                    let mut d = Diag::new("E0106", e.span, "this value is not used");
                    if matches!(e.kind, ast::ExprKind::Binary(BinOp::Eq, ..)) {
                        d = d.help("`==` compares; use `=` to assign");
                    }
                    self.err(d);
                    return None;
                }
                let v = self.expr(e, None);
                if let Ty::Result(_) = v.ty {
                    let d = Diag::new("E0113", e.span, "this can fail, and the failure is ignored");
                    self.err(d.help("add `?` to pass the error on, or handle it with `match`"));
                }
                Stmt::Expr(v)
            }
            ast::StmtKind::If { cond, then, els } => {
                Stmt::If { cond: self.expect(cond, &Ty::Bool), then: self.block(then), els: self.block(els) }
            }
            ast::StmtKind::Match { subject, own, arms, els } => self.match_stmt(subject, *own, arms, els)?,
            ast::StmtKind::While { cond, body } => {
                Stmt::While { cond: self.expect(cond, &Ty::Bool), body: self.loop_body(body) }
            }
            ast::StmtKind::Unsafe(body) => Stmt::Unsafe(self.block(body)),
            ast::StmtKind::For { name, iter: ast::Iter::Range { lo, hi, inclusive }, body } => {
                let (lo, hi) = self.pair(lo, hi);
                if !matches!(lo.ty, Ty::Int(_) | Ty::Error) {
                    let d = Diag::new("E0107", lo.span.to(hi.span), "a range needs integers");
                    let d = d.label(format!("these are {}", self.show(&lo.ty)));
                    self.err(d);
                }
                self.scopes.push(vec![]);
                let var = self.declare(name, lo.ty.clone(), LocalKind::Loop);
                let body = self.loop_body(body);
                self.scopes.pop();
                Stmt::ForRange { var, lo, hi, inclusive: *inclusive, body }
            }
            ast::StmtKind::For { name, iter: ast::Iter::Each(list), body } => {
                let list = self.value(list, None);
                let item = match &list.ty {
                    Ty::List(t) | Ty::Array(t, _) => (**t).clone(),
                    Ty::Error => Ty::Error,
                    t => {
                        let d = Diag::new("E0107", list.span, format!("cannot loop over {}", self.show(t)))
                            .help("loop over a list, or a range such as `0..n`");
                        self.err(d);
                        Ty::Error
                    }
                };
                self.scopes.push(vec![]);
                let var = self.declare(name, item, LocalKind::Loop);
                let body = self.loop_body(body);
                self.scopes.pop();
                Stmt::ForEach { var, list, body }
            }
            ast::StmtKind::Return(e) => {
                let ret = self.ret.clone().unwrap();
                match e {
                    Some(e) if ret == Ty::Nothing => {
                        self.expr(e, None);
                        let d = Diag::new("E0105", e.span, "this function does not return a value");
                        self.err(d.help("add `-> Type` after the parameters"));
                        return None;
                    }
                    Some(e) => Stmt::Return(Some(self.expect(e, &ret))),
                    None => {
                        if !is_nothing(&ret) {
                            let msg = format!("this `return` needs a value of type {}", self.show(&ret));
                            self.err(Diag::new("E0105", s.span, msg));
                        }
                        Stmt::Return(None)
                    }
                }
            }
            ast::StmtKind::Break | ast::StmtKind::Continue => {
                if self.loops == 0 {
                    self.err(Diag::new("E0108", s.span, "this only works inside a loop"));
                    return None;
                }
                if matches!(s.kind, ast::StmtKind::Break) { Stmt::Break } else { Stmt::Continue }
            }
        })
    }

    fn match_stmt(
        &mut self,
        subject: &ast::Expr,
        own: bool,
        arms: &[ast::Arm],
        els: &Option<ast::Block>,
    ) -> Option<Stmt> {
        let span = subject.span;
        let subject = self.value(subject, None);
        // A variable is looked into; a fresh value is taken apart.
        let own = own || !subject.is_place() || !self.moves(&subject.ty);
        let kinds = variants(&self.structs, &subject.ty);
        if kinds.is_none() && !matches!(subject.ty, Ty::Int(_) | Ty::Str | Ty::Error) {
            let d = Diag::new("E0107", span, format!("cannot match on {}", self.show(&subject.ty)));
            self.err(d.help("`match` works on enums, Option, Result, whole numbers and text"));
        }
        let known = kinds.is_some() || matches!(subject.ty, Ty::Int(_) | Ty::Str);
        let kinds = kinds.unwrap_or_default();
        let mut seen = vec![false; kinds.len()];
        let mut out = vec![];
        for arm in arms {
            self.scopes.push(vec![]);
            let (mut tags, mut values, mut binds) = (vec![], vec![], vec![]);
            for p in &arm.patterns {
                match p {
                    _ if !known => {
                        if let ast::Pattern::Variant { binds: names, .. } = p {
                            for n in names.iter().filter(|n| n.name != "_") {
                                self.declare(n, Ty::Error, LocalKind::Let);
                            }
                        }
                    }
                    ast::Pattern::Value(e) => {
                        if !kinds.is_empty() {
                            self.err(Diag::new("E0107", e.span, "expected the name of a variant here"));
                            continue;
                        }
                        let v = self.expect(e, &subject.ty);
                        if v.ty != Ty::Error && !matches!(v.kind, ExprKind::Int(_) | ExprKind::Str(_)) {
                            self.err(Diag::new("E0107", e.span, "a case must be a plain number or text"));
                        }
                        values.push(v);
                    }
                    ast::Pattern::Variant { name, binds: names } => {
                        let Some(i) = kinds.iter().position(|v| v.name == name.name) else {
                            let ty = self.show(&subject.ty);
                            let mut d = Diag::new("E0104", name.span, format!("{ty} has no case called `{}`", name.name));
                            d.help = suggest(&name.name, kinds.iter().map(|v| v.name.as_str()));
                            if kinds.is_empty() {
                                d = d.help("match on plain values, and use `else` for the rest");
                            }
                            self.err(d);
                            continue;
                        };
                        if std::mem::replace(&mut seen[i], true) {
                            self.err(Diag::new("E0114", name.span, format!("`{}` is already handled above", name.name)));
                        }
                        tags.push(i);
                        let values = &kinds[i].values;
                        if !names.is_empty() && arm.patterns.len() > 1 {
                            self.err(Diag::new("E0112", name.span, "cases that share a block cannot name their values"));
                        } else if !names.is_empty() && names.len() != values.len() {
                            let msg = format!("`{}` holds {} value(s), but {} are named", name.name, values.len(), names.len());
                            self.err(Diag::new("E0112", name.span, msg).help("use `_` for values you do not need"));
                        }
                        for (k, (n, ty)) in names.iter().zip(values).enumerate() {
                            if n.name != "_" {
                                let kind = if own { LocalKind::Let } else { LocalKind::Loop };
                                binds.push((k, self.declare(n, ty.clone(), kind)));
                            }
                        }
                    }
                }
            }
            let test = if kinds.is_empty() { Test::Values(values) } else { Test::Variants(tags) };
            let body = self.block(&arm.body);
            self.scopes.pop();
            out.push(Arm { test, binds, body });
        }
        if els.is_none() && known {
            let missing: Vec<String> =
                kinds.iter().zip(&seen).filter(|k| !k.1).map(|k| format!("`{}`", k.0.name)).collect();
            if kinds.is_empty() || !missing.is_empty() {
                let what = if kinds.is_empty() { "other values".into() } else { missing.join(", ") };
                let d = Diag::new("E0114", span, format!("this `match` does not handle {what}"));
                self.err(d.help("add the missing cases, or an `else { }` for everything else"));
            }
        }
        let els = els.as_ref().map(|e| self.block(e));
        Some(Stmt::Match { subject, own, arms: out, els })
    }

    /// Checks that a place may be modified: it must start at a `var` or `mut`.
    fn require_mutable(&mut self, e: &Expr, verb: &str) {
        let mut root = e;
        while let ExprKind::Field(b, _) | ExprKind::Index(b, _) = &root.kind {
            root = b;
        }
        let ExprKind::Local(id) = root.kind else {
            let d = Diag::new("E0304", e.span, format!("cannot {verb} a temporary value"));
            self.err(d.help("store it in a `var` first"));
            return;
        };
        let l = &self.locals[id];
        let name = &l.name;
        let help = match l.kind {
            LocalKind::Var | LocalKind::Mut => return,
            LocalKind::Let => format!("declare it with `var {name}`"),
            LocalKind::Read => format!("declare the parameter as `mut {name}`"),
            LocalKind::Own => format!("move it into a variable: `var my_{name} = {name}`"),
            LocalKind::Loop => "this only looks at a value held elsewhere; copy it into a `var`, or change the original".into(),
        };
        let d = Diag::new("E0304", e.span, format!("cannot {verb} `{name}`"))
            .label("not allowed to change")
            .note(l.span, "declared here")
            .help(help);
        self.err(d);
    }

    // ---- expressions ----

    fn bad(&self, span: Span) -> Expr {
        Expr { kind: ExprKind::Bool(false), ty: Ty::Error, span }
    }

    fn expect(&mut self, e: &ast::Expr, want: &Ty) -> Expr {
        let got = self.value(e, Some(want));
        if got.ty == *want || got.ty == Ty::Error || *want == Ty::Error {
            return got;
        }
        let (w, g) = (self.show(want), self.show(&got.ty));
        let mut d = Diag::new("E0107", e.span, format!("expected {w}, found {g}")).label(format!("this is {g}"));
        match (want, &got.ty) {
            (Ty::Int(_) | Ty::Float(_), Ty::Int(_) | Ty::Float(_))
            | (Ty::Str, Ty::Int(_) | Ty::Float(_) | Ty::Bool) => d = d.help(format!("convert it with `{w}(...)`")),
            (Ty::Int(_), Ty::Str) => d = d.help("read a number from text with `parse_int(...)`"),
            (Ty::Float(_), Ty::Str) => d = d.help("read a number from text with `parse_float(...)`"),
            (Ty::Option(t), g) if **t == *g => d = d.help("wrap it: `some(...)`"),
            (Ty::Result(t), g) if **t == *g => d = d.help("wrap it: `ok(...)`"),
            (w, Ty::Option(t)) if **t == *w => {
                d = d.help("it may be `none`: use `match`, `?`, or `.get_or(...)` with a fallback");
            }
            (w, Ty::Result(t)) if **t == *w => {
                d = d.help("it may be an error: use `match`, `?`, or `.get_or(...)` with a fallback");
            }
            _ => {}
        }
        self.err(d);
        self.bad(e.span)
    }

    /// An expression that must produce something.
    fn value(&mut self, e: &ast::Expr, want: Option<&Ty>) -> Expr {
        let r = self.expr(e, want);
        if r.ty == Ty::Nothing {
            self.err(Diag::new("E0107", e.span, "this call returns nothing, but a value is needed here"));
            return self.bad(e.span);
        }
        r
    }

    /// Two operands that must have the same type.
    fn pair(&mut self, a: &ast::Expr, b: &ast::Expr) -> (Expr, Expr) {
        if is_flexible(a) && !is_flexible(b) {
            let b = self.value(b, None);
            let ty = b.ty.clone();
            return (self.expect(a, &ty), b);
        }
        let want = if is_flexible(a) { literal_type(a, b, None) } else { None };
        let a = self.value(a, want.as_ref());
        let ty = a.ty.clone();
        let b = self.expect(b, &ty);
        (a, b)
    }

    /// Wraps an operand: values that move are only borrowed by operators.
    fn operand(&self, expr: Expr) -> Arg {
        let mode = if self.moves(&expr.ty) { Mode::Read } else { Mode::Value };
        Arg { mode, expr }
    }

    fn check_operator(&mut self, op: BinOp, l: &Ty, r: &Ty, span: Span) -> Ty {
        if *l == Ty::Error || *r == Ty::Error {
            return Ty::Error;
        }
        let int = matches!(l, Ty::Int(_));
        let num = int || matches!(l, Ty::Float(_));
        let ok = match op {
            BinOp::Eq | BinOp::Ne => {
                let plain = variants(&self.structs, l).is_some_and(|v| v.iter().all(|v| v.values.is_empty()));
                num || plain || matches!(l, Ty::Bool | Ty::Str)
            }
            BinOp::Add => num || *l == Ty::Str,
            BinOp::Lt | BinOp::Le | BinOp::Gt | BinOp::Ge => num || *l == Ty::Str,
            BinOp::Sub | BinOp::Mul | BinOp::Div => num,
            BinOp::Shl | BinOp::Shr => int && matches!(r, Ty::Int(_)),
            BinOp::And | BinOp::Or => *l == Ty::Bool,
            _ => int,
        };
        if !ok {
            let msg = format!("`{}` does not work on {} and {}", op.text(), self.show(l), self.show(r));
            self.err(Diag::new("E0109", span, msg));
            return Ty::Error;
        }
        if op.is_compare() { Ty::Bool } else { l.clone() }
    }

    fn int_literal(&mut self, v: i128, want: Option<&Ty>, span: Span) -> Expr {
        let ty = match want {
            Some(Ty::Int(t)) => *t,
            // Only whole numbers the float type can hold exactly.
            Some(Ty::Float(bits)) if v.abs() <= 1 << if *bits == 32 { 24 } else { 53 } => {
                return Expr { kind: ExprKind::Float(v as f64), ty: Ty::Float(*bits), span };
            }
            _ => IntTy::INT,
        };
        if v < ty.lowest() || v > ty.highest() {
            let name = self.show(&Ty::Int(ty));
            let d = Diag::new("E0110", span, format!("{v} does not fit in {name}"))
                .help(format!("{name} holds {} to {}", ty.lowest(), ty.highest()));
            self.err(d);
            return self.bad(span);
        }
        Expr { kind: ExprKind::Int(v), ty: Ty::Int(ty), span }
    }

    fn expr(&mut self, e: &ast::Expr, want: Option<&Ty>) -> Expr {
        let span = e.span;
        let done = |kind, ty| Expr { kind, ty, span };
        match &e.kind {
            ast::ExprKind::Int(v) => self.int_literal(*v as i128, want, span),
            ast::ExprKind::Float(v) => {
                let ty = if want == Some(&Ty::Float(32)) { Ty::Float(32) } else { Ty::Float(64) };
                done(ExprKind::Float(*v), ty)
            }
            ast::ExprKind::Bool(v) => done(ExprKind::Bool(*v), Ty::Bool),
            ast::ExprKind::Str(parts) => {
                if parts.is_empty() {
                    return done(ExprKind::Str(String::new()), Ty::Str);
                }
                if let [ast::StrPiece::Lit(s)] = &parts[..] {
                    return done(ExprKind::Str(s.clone()), Ty::Str);
                }
                let (mut pieces, mut args) = (vec![], vec![]);
                self.pieces(parts, &mut pieces, &mut args);
                done(ExprKind::Op(Op::Text(pieces), args), Ty::Str)
            }
            ast::ExprKind::Name(name) if name == "none" => {
                let Some(Ty::Option(_)) = want else {
                    let d = Diag::new("E0111", span, "cannot tell what kind of `none` this is");
                    self.err(d.help("add a type, as in `var x: Option[int] = none`"));
                    return self.bad(span);
                };
                done(ExprKind::Op(Op::Variant(0), vec![]), want.unwrap().clone())
            }
            ast::ExprKind::Try(inner) => self.try_expr(inner, span),
            ast::ExprKind::Name(name) => {
                if let Some(id) = self.find(name) {
                    return done(ExprKind::Local(id), self.locals[id].ty.clone());
                }
                let mut d = Diag::new("E0104", span, format!("there is no variable called `{name}`"));
                if self.func_names.contains_key(name) || BUILTINS.contains(&name.as_str()) {
                    d = d.help(format!("`{name}` is a function; call it with `{name}(...)`"));
                } else {
                    d.help = suggest(name, self.scopes.iter().flatten().map(|l| self.locals[*l].name.as_str()));
                }
                self.err(d);
                self.bad(span)
            }
            ast::ExprKind::List(items) => {
                let mut item_ty = match want {
                    Some(Ty::List(t)) | Some(Ty::Array(t, _)) => Some((**t).clone()),
                    _ => None,
                };
                let mut args = vec![];
                for item in items {
                    let v = match &item_ty {
                        Some(t) => self.expect(item, t),
                        None => self.value(item, None),
                    };
                    item_ty.get_or_insert(v.ty.clone());
                    args.push(Arg { mode: Mode::Value, expr: v });
                }
                if let Some(Ty::Array(t, n)) = want {
                    if items.len() != *n {
                        self.err(Diag::new("E0107", span, format!("expected {n} elements for `[{}: {n}]`, got {}", self.show(t), items.len())));
                        return self.bad(span);
                    }
                    if item_ty == Some(Ty::Error) {
                        return self.bad(span);
                    }
                    return done(ExprKind::Op(Op::List, args), Ty::Array(t.clone(), *n));
                }
                match item_ty {
                    Some(Ty::Error) => self.bad(span),
                    Some(t) => done(ExprKind::Op(Op::List, args), Ty::List(Box::new(t))),
                    None => {
                        let d = Diag::new("E0111", span, "cannot tell what this empty list holds");
                        self.err(d.help("add a type, as in `var xs: [int] = []`"));
                        self.bad(span)
                    }
                }
            }
            ast::ExprKind::ArrayRepeat(val, n) => {
                let elem_want = match want {
                    Some(Ty::Array(t, _)) | Some(Ty::List(t)) => Some((**t).clone()),
                    _ => None,
                };
                let v = self.value(val, elem_want.as_ref());
                if v.ty == Ty::Error {
                    return self.bad(span);
                }
                let ty = v.ty.clone();
                done(ExprKind::Op(Op::ArrayRepeat(*n), vec![self.operand(v)]), Ty::Array(Box::new(ty), *n))
            }
            ast::ExprKind::Field(base, field) => {
                if let Some(ty) = self.enum_name(base) {
                    return self.variant(ty, field, &[], span);
                }
                let base = self.value(base, None);
                let Ty::Struct(s) = base.ty else {
                    if base.ty != Ty::Error {
                        let msg = format!("{} has no field `{}`", self.show(&base.ty), field.name);
                        let d = Diag::new("E0104", field.span, msg);
                        let call = self.func_names.contains_key(&field.name) || BUILTINS.contains(&field.name.as_str());
                        self.err(if call { d.help(format!("to call it, write `.{}()`", field.name)) } else { d });
                    }
                    return self.bad(span);
                };
                let st = &self.structs[s];
                if let Some(i) = st.fields.iter().position(|f| f.0 == field.name) {
                    let ty = st.fields[i].1.clone();
                    return done(ExprKind::Field(Box::new(base), i), ty);
                }
                let mut d = Diag::new("E0104", field.span, format!("{} has no field `{}`", st.name, field.name));
                d.help = suggest(&field.name, st.fields.iter().map(|f| f.0.as_str()));
                self.err(d);
                self.bad(span)
            }
            ast::ExprKind::Index(base, index) => {
                let base = self.value(base, None);
                let index = self.expect(index, &Ty::Int(IntTy::INT));
                match base.ty.clone() {
                    Ty::List(t) | Ty::Array(t, _) => done(ExprKind::Index(Box::new(base), Box::new(index)), *t),
                    Ty::Error => self.bad(span),
                    t => {
                        let d = Diag::new("E0107", base.span, format!("cannot index into {}", self.show(&t)));
                        self.err(d);
                        self.bad(span)
                    }
                }
            }
            ast::ExprKind::Unary(op, inner) => {
                if let (UnOp::Neg, ast::ExprKind::Int(v)) = (op, &inner.kind) {
                    return self.int_literal(-(*v as i128), want, span);
                }
                let v = if *op == UnOp::Not { self.expect(inner, &Ty::Bool) } else { self.value(inner, want) };
                let ok = match op {
                    UnOp::Not => true,
                    UnOp::Neg => matches!(v.ty, Ty::Int(IntTy { signed: true, .. }) | Ty::Float(_)),
                    UnOp::BitNot => matches!(v.ty, Ty::Int(_)),
                };
                if v.ty == Ty::Error {
                    return v;
                }
                if !ok {
                    let sign = if *op == UnOp::Neg { "-" } else { "~" };
                    let d = Diag::new("E0109", span, format!("`{sign}` does not work on {}", self.show(&v.ty)));
                    self.err(d);
                    return self.bad(span);
                }
                let ty = v.ty.clone();
                done(ExprKind::Op(Op::Unary(*op), vec![Arg { mode: Mode::Value, expr: v }]), ty)
            }
            ast::ExprKind::Binary(op @ (BinOp::And | BinOp::Or), a, b) => {
                let a = self.expect(a, &Ty::Bool);
                let b = self.expect(b, &Ty::Bool);
                done(ExprKind::Logic(*op == BinOp::And, Box::new(a), Box::new(b)), Ty::Bool)
            }
            ast::ExprKind::Binary(op, a, b) => {
                let (a, b) = if matches!(op, BinOp::Shl | BinOp::Shr) {
                    (self.value(a, want), self.value(b, None))
                } else if is_flexible(a) && is_flexible(b) && !op.is_compare() {
                    let a = self.value(a, literal_type(a, b, want).as_ref());
                    let ty = a.ty.clone();
                    (a, self.expect(b, &ty))
                } else {
                    self.pair(a, b)
                };
                match self.check_operator(*op, &a.ty, &b.ty, span) {
                    Ty::Error => self.bad(span),
                    ty => {
                        let args = vec![self.operand(a), self.operand(b)];
                        done(ExprKind::Op(Op::Binary(*op), args), ty)
                    }
                }
            }
            ast::ExprKind::If(cond, a, b) => {
                let cond = self.expect(cond, &Ty::Bool);
                let (a, b) = if want.is_none() && is_vague(a) && !is_vague(b) {
                    let b = self.value(b, None);
                    let ty = b.ty.clone();
                    (self.expect(a, &ty), b)
                } else {
                    let first = if is_flexible(a) && is_flexible(b) { literal_type(a, b, want) } else { want.cloned() };
                    let a = self.value(a, first.as_ref());
                    if a.ty == Ty::Error && is_vague(b) {
                        return self.bad(span);
                    }
                    let ty = a.ty.clone();
                    (a, self.expect(b, &ty))
                };
                if a.ty == Ty::Error || b.ty == Ty::Error {
                    return self.bad(span);
                }
                let ty = a.ty.clone();
                done(ExprKind::If(Box::new(cond), Box::new(a), Box::new(b)), ty)
            }
            ast::ExprKind::Call { name, type_args, args, method } => self.call(name, type_args, args, *method, span, want),
            ast::ExprKind::Spawn { name, type_args, args } => self.spawn_call(name, type_args, args, span),
        }
    }

    /// The enum type this expression names, as in `Shape` of `Shape.circle`.
    fn enum_name(&self, e: &ast::Expr) -> Option<Ty> {
        let ast::ExprKind::Name(n) = &e.kind else { return None };
        let (i, _) = self.struct_names.get(n)?;
        (self.find(n).is_none() && !self.structs[*i].variants.is_empty()).then_some(Ty::Struct(*i))
    }

    fn variant(&mut self, ty: Ty, name: &ast::Ident, args: &[ast::Arg], span: Span) -> Expr {
        let all = variants(&self.structs, &ty).unwrap();
        let Some(i) = all.iter().position(|v| v.name == name.name) else {
            let mut d = Diag::new("E0104", name.span, format!("{} has no variant `{}`", self.show(&ty), name.name));
            d.help = suggest(&name.name, all.iter().map(|v| v.name.as_str()));
            self.err(d);
            return self.bad(span);
        };
        if args.len() != all[i].values.len() {
            let msg = format!("`{}` holds {} value(s), but got {}", name.name, all[i].values.len(), args.len());
            self.err(Diag::new("E0112", name.span, msg));
            return self.bad(span);
        }
        let mut out = vec![];
        for (a, t) in args.iter().zip(&all[i].values) {
            if let Some(n) = &a.name {
                self.err(Diag::new("E0112", n.span, "values of a variant are given in order, without names"));
            }
            out.push(self.arg(a, "value", Access::Own, t, false));
        }
        Expr { kind: ExprKind::Op(Op::Variant(i), out), ty, span }
    }

    /// `some(x)`, `ok(x)` and `error(message)`.
    fn wrap(&mut self, name: &ast::Ident, a: &ast::Arg, want: Option<&Ty>, span: Span) -> Expr {
        let done = |i, arg, ty| Expr { kind: ExprKind::Op(Op::Variant(i), vec![arg]), ty, span };
        if name.name == "error" {
            let msg = self.arg(a, "message", Access::Own, &Ty::Str, false);
            let Some(ty @ Ty::Result(_)) = want else {
                let d = Diag::new("E0111", span, "`error` only makes sense where a Result is expected");
                self.err(d.help("return it from a function declared `-> Result` or `-> Result[T]`"));
                return self.bad(span);
            };
            return done(1, msg, ty.clone());
        }
        let some = name.name == "some";
        let v = match want {
            Some(Ty::Option(t)) if some => self.expect(&a.expr, t),
            Some(Ty::Result(t)) if !some && **t != Ty::Nothing => self.expect(&a.expr, t),
            _ => self.value(&a.expr, None),
        };
        if v.ty == Ty::Error {
            return self.bad(span);
        }
        let inner = Box::new(v.ty.clone());
        let arg = self.finish_arg(a, v, "value", Access::Own, false);
        if some { done(1, arg, Ty::Option(inner)) } else { done(0, arg, Ty::Result(inner)) }
    }

    fn try_expr(&mut self, inner: &ast::Expr, span: Span) -> Expr {
        let v = self.value(inner, None);
        let ret = self.ret.clone().unwrap();
        let (ty, fits, needs) = match &v.ty {
            Ty::Option(t) => ((**t).clone(), matches!(ret, Ty::Option(_)), "Option"),
            Ty::Result(t) => ((**t).clone(), matches!(ret, Ty::Result(_)), "Result"),
            Ty::Error => return v,
            t => {
                let msg = format!("`?` needs an Option or Result, not {}", self.show(t));
                self.err(Diag::new("E0109", span, msg));
                return self.bad(span);
            }
        };
        if !fits {
            let d = Diag::new("E0115", span, format!("`?` can only pass this on from a function that returns {needs}"));
            self.err(d.help(format!("change the function's return type to {needs}, or handle it here with `match`")));
            return self.bad(span);
        }
        Expr { kind: ExprKind::Try(Box::new(v)), ty, span }
    }

    /// Flattens the parts of a string or `print` into text and values.
    fn pieces(&mut self, parts: &[ast::StrPiece], out: &mut Vec<Piece>, args: &mut Vec<Arg>) {
        for p in parts {
            match p {
                ast::StrPiece::Lit(s) => out.push(Piece::Lit(s.clone())),
                ast::StrPiece::Expr(e) => self.piece(e, out, args),
            }
        }
    }

    fn piece(&mut self, e: &ast::Expr, out: &mut Vec<Piece>, args: &mut Vec<Arg>) {
        if let ast::ExprKind::Str(parts) = &e.kind {
            return self.pieces(parts, out, args);
        }
        let v = self.value(e, None);
        if matches!(v.ty, Ty::List(_) | Ty::Array(..) | Ty::Map(..) | Ty::Task(_) | Ty::Struct(_) | Ty::Option(_) | Ty::Result(_)) {
            let d = Diag::new("E0107", e.span, format!("cannot turn {} into text", self.show(&v.ty)));
            let parts = variants(&self.structs, &v.ty).is_some();
            let help = if parts { "use `match` to get at what is inside" } else { "use its fields or elements one at a time" };
            self.err(d.help(help));
        }
        out.push(Piece::Arg(args.len()));
        args.push(self.operand(v));
    }

    fn call(&mut self, name: &ast::Ident, type_args: &[ast::Type], args: &[ast::Arg], method: bool, span: Span, want: Option<&Ty>) -> Expr {
        if let (true, Some(ty)) = (method, args.first().and_then(|a| self.enum_name(&a.expr))) {
            return self.variant(ty, name, &args[1..], span);
        }
        if let Some(&(s, _)) = self.struct_names.get(&name.name) {
            return self.struct_literal(s, args, span);
        }
        if self.generic_structs.contains_key(&name.name) {
            return self.generic_struct_literal(name, type_args, args, span);
        }
        let own_sort = self.func_names.contains_key("sort") || self.generic_funcs.contains_key("sort");
        if name.name == "sort" && !own_sort && args.len() == 2 && args[1].name.as_ref().is_some_and(|n| n.name == "by") {
            return self.sort_by(args, method, span);
        }
        for a in args {
            if let Some(n) = &a.name {
                self.err(Diag::new("E0112", n.span, "only struct fields are given by name"));
                return self.bad(span);
            }
        }
        if let Some(&f) = self.func_names.get(&name.name) {
            let (params, ret) = (self.sigs[f].params.clone(), self.sigs[f].ret.clone());
            if !self.count(name, args.len(), params.len()) {
                return self.bad(span);
            }
            let mut out = vec![];
            for (i, (arg, (pname, access, ty))) in args.iter().zip(&params).enumerate() {
                out.push(self.arg(arg, pname, *access, ty, method && i == 0));
            }
            return Expr { kind: ExprKind::Op(Op::Call(f), out), ty: ret, span };
        }
        if self.generic_funcs.contains_key(&name.name) {
            return self.call_generic(name, type_args, args, method, span);
        }
        if let Some((_, ty)) = TYPES.iter().find(|t| t.0 == name.name) {
            return self.convert(name, args, ty, span);
        }
        if name.name == "Map" {
            if !self.count(name, args.len(), 0) {
                return self.bad(span);
            }
            let ty = if !type_args.is_empty() {
                if type_args.len() != 2 {
                    self.err(Diag::new("E0104", name.span, "`Map` expects 2 type arguments, like `Map[str, int]`"));
                    return self.bad(span);
                }
                let k = self.ty(&type_args[0]);
                let v = self.ty(&type_args[1]);
                if k == Ty::Error || v == Ty::Error {
                    return self.bad(span);
                }
                if !matches!(k, Ty::Int(_) | Ty::Bool | Ty::Str) {
                    self.err(Diag::new("E0104", name.span, "Map keys must be numbers, `bool`, or `str`"));
                    return self.bad(span);
                }
                Ty::Map(Box::new(k), Box::new(v))
            } else if let Some(Ty::Map(k, v)) = want {
                Ty::Map(k.clone(), v.clone())
            } else {
                self.err(Diag::new("E0104", name.span, "say what types the Map holds, like `Map[str, int]()`"));
                return self.bad(span);
            };
            return Expr { kind: ExprKind::Op(Op::MapNew, vec![]), ty, span };
        }
        if BUILTINS.contains(&name.name.as_str()) || MAP_OPS.contains(&name.name.as_str()) {
            return self.builtin(name, args, method, span, want);
        }
        if name.name == "join" && args.len() == 1 {
            let first = self.value(&args[0].expr, None);
            if let Ty::Task(t) = &first.ty {
                let inner = (**t).clone();
                let a = self.finish_arg(&args[0], first, "task", Access::Own, method);
                return Expr { kind: ExprKind::Op(Op::Join, vec![a]), ty: inner, span };
            }
        }
        if let Some(n) = NATIVES.iter().find(|n| n.name == name.name) {
            if !self.count(name, args.len(), n.params.len()) {
                return self.bad(span);
            }
            let mut n = n;
            let mut out = vec![];
            if n.name == "view_slide" {
                // A slider keeps the type of its variable, `int` or `float`.
                let first = self.value(&args[0].expr, None);
                if first.ty == Ty::Error {
                    return self.bad(span);
                }
                if first.ty == Ty::Int(IntTy::INT) {
                    n = NATIVES.iter().find(|n| n.name == "view_slide_int").unwrap();
                    out.push(self.finish_arg(&args[0], first, "value", Access::Read, false));
                }
            }
            let done = out.len();
            for (i, (a, ty)) in args.iter().zip(&n.params).enumerate().skip(done) {
                out.push(self.arg(a, "value", Access::Read, ty, method && i == 0));
            }
            return Expr { kind: ExprKind::Op(Op::Native(n), out), ty: n.ret.clone(), span };
        }
        for a in args {
            self.expr(&a.expr, None);
        }
        let mut d = Diag::new("E0104", name.span, format!("there is no function called `{}`", name.name));
        let known = self.func_names.keys().map(|s| s.as_str());
        d.help = suggest(&name.name, known.chain(self.struct_names.keys().map(|s| s.as_str())).chain(BUILTINS.iter().copied()).chain(NATIVES.iter().map(|n| n.name)));
        self.err(d);
        self.bad(span)
    }

    /// `songs.sort(by: [artist, -year])`: fields of the struct in the list, `-` for largest first.
    fn sort_by(&mut self, args: &[ast::Arg], method: bool, span: Span) -> Expr {
        fn path<'a>(e: &'a ast::Expr, out: &mut Vec<(&'a str, Span)>) -> bool {
            match &e.kind {
                ast::ExprKind::Name(n) => out.push((n, e.span)),
                ast::ExprKind::Field(b, n) if path(b, out) => out.push((&n.name, n.span)),
                _ => return false,
            }
            true
        }
        let list = self.value(&args[0].expr, None);
        let item = match &list.ty {
            Ty::Error => return self.bad(span),
            Ty::List(t) => (**t).clone(),
            _ => Ty::Error,
        };
        if !matches!(item, Ty::Struct(s) if self.structs[s].variants.is_empty()) {
            self.err(Diag::new("E0109", span, format!("`by` needs a list of structs, not {}", self.show(&list.ty))));
            return self.bad(span);
        }
        let given = match &args[1].expr.kind {
            ast::ExprKind::List(items) if !items.is_empty() => &items[..],
            _ => std::slice::from_ref(&args[1].expr),
        };
        let mut keys = vec![];
        for e in given {
            let (e, down) = match &e.kind {
                ast::ExprKind::Unary(UnOp::Neg, e) => (&**e, true),
                _ => (e, false),
            };
            let mut names = vec![];
            if !path(e, &mut names) {
                let d = Diag::new("E0107", e.span, "`by` takes the names of fields");
                self.err(d.help("as in `songs.sort(by: title)` or `songs.sort(by: [artist, -year])`"));
                return self.bad(span);
            }
            let (mut ty, mut steps) = (item.clone(), vec![]);
            for (name, at) in names {
                let fields = if let Ty::Struct(s) = &ty { self.structs[*s].fields.clone() } else { vec![] };
                let Some(i) = fields.iter().position(|f| f.0 == name) else {
                    let mut d = Diag::new("E0104", at, format!("{} has no field `{name}`", self.show(&ty)));
                    d.help = suggest(name, fields.iter().map(|f| f.0.as_str()));
                    self.err(d);
                    return self.bad(span);
                };
                steps.push(i);
                ty = fields[i].1.clone();
            }
            if !matches!(ty, Ty::Int(_) | Ty::Float(_) | Ty::Bool | Ty::Str) {
                self.err(Diag::new("E0107", e.span, format!("cannot sort by {}", self.show(&ty))).help("sort by a number, a `bool` or a `str`"));
                return self.bad(span);
            }
            keys.push((steps, down));
        }
        let list = self.finish_arg(&args[0], list, "list", Access::Mut, method);
        Expr { kind: ExprKind::Op(Op::SortBy(keys), vec![list]), ty: Ty::Nothing, span }
    }

    fn count(&mut self, name: &ast::Ident, got: usize, want: usize) -> bool {
        if got != want {
            let s = if want == 1 { "" } else { "s" };
            let msg = format!("`{}` takes {want} argument{s}, but got {got}", name.name);
            let mut d = Diag::new("E0112", name.span, msg);
            if let Some(f) = self.func_names.get(&name.name) {
                d = d.note(self.sigs[*f].span, "defined here");
            }
            self.err(d);
        }
        got == want
    }

    /// One argument, checked against how the parameter wants it.
    fn arg(&mut self, a: &ast::Arg, pname: &str, access: Access, ty: &Ty, receiver: bool) -> Arg {
        let expr = self.expect(&a.expr, ty);
        self.finish_arg(a, expr, pname, access, receiver)
    }

    fn finish_arg(&mut self, a: &ast::Arg, expr: Expr, pname: &str, access: Access, receiver: bool) -> Arg {
        if expr.ty == Ty::Error {
            return Arg { mode: Mode::Value, expr };
        }
        if access != Access::Mut {
            if a.is_mut {
                let d = Diag::new("E0305", expr.span, format!("`{pname}` is not a `mut` parameter"));
                self.err(d.help("remove `mut` here"));
            }
            let mode = if access == Access::Read && self.moves(&expr.ty) { Mode::Read } else { Mode::Value };
            return Arg { mode, expr };
        }
        if !expr.is_place() {
            let d = Diag::new("E0304", expr.span, format!("`{pname}` needs a variable it can change"));
            self.err(d.help("store the value in a `var` first"));
        } else if !a.is_mut && !receiver {
            let d = Diag::new("E0305", expr.span, format!("this call may change `{pname}`"));
            self.err(d.help("write `mut` in front of the argument to allow it"));
        } else {
            self.require_mutable(&expr, "change");
        }
        Arg { mode: Mode::Mut, expr }
    }

    fn struct_literal(&mut self, s: usize, args: &[ast::Arg], span: Span) -> Expr {
        if let Some(v) = self.structs[s].variants.first() {
            let n = &self.structs[s].name;
            let d = Diag::new("E0112", span, format!("{n} is an enum, so say which variant"));
            let d = d.help(format!("for example `{n}.{}`", v.name));
            self.err(d);
            return self.bad(span);
        }
        let fields = self.structs[s].fields.clone();
        let mut order: Vec<usize> = vec![];
        let mut out = vec![];
        let sname = self.structs[s].name.clone();
        for a in args {
            let Some(n) = &a.name else {
                let d = Diag::new("E0112", a.expr.span, format!("fields of {sname} are given by name"));
                let example = fields.first().map_or("field", |f| f.0.as_str());
                self.err(d.help(format!("write `{sname}({example}: ...)`")));
                return self.bad(span);
            };
            let Some(i) = fields.iter().position(|f| f.0 == n.name) else {
                let mut d = Diag::new("E0104", n.span, format!("{sname} has no field `{}`", n.name));
                d.help = suggest(&n.name, fields.iter().map(|f| f.0.as_str()));
                self.err(d);
                return self.bad(span);
            };
            if order.contains(&i) {
                self.err(Diag::new("E0112", n.span, format!("`{}` is given twice", n.name)));
            }
            order.push(i);
            out.push(self.arg(a, &n.name, Access::Own, &fields[i].1, false));
        }
        let missing: Vec<String> =
            (0..fields.len()).filter(|i| !order.contains(i)).map(|i| format!("`{}`", fields[i].0)).collect();
        if !missing.is_empty() {
            let d = Diag::new("E0112", span, format!("{sname} is missing {}", missing.join(", ")));
            self.err(d);
        }
        Expr { kind: ExprKind::Op(Op::Struct(order), out), ty: Ty::Struct(s), span }
    }

    fn unify_type(&self, pat: &ast::Type, concrete: &Ty, map: &mut HashMap<String, Ty>) {
        match (pat, concrete) {
            (ast::Type::Name(id), ty) => {
                if !TYPES.iter().any(|t| t.0 == id.name) && !self.struct_names.contains_key(&id.name) {
                    map.entry(id.name.clone()).or_insert_with(|| ty.clone());
                }
            }
            (ast::Type::List(p), Ty::List(c)) => self.unify_type(p, c, map),
            (ast::Type::Of(id, ps), Ty::Option(c)) if id.name == "Option" && ps.len() == 1 => {
                self.unify_type(&ps[0], c, map);
            }
            (ast::Type::Of(id, ps), Ty::Result(c)) if id.name == "Result" && ps.len() == 1 => {
                self.unify_type(&ps[0], c, map);
            }
            _ => {}
        }
    }

    fn generic_struct_literal(&mut self, name: &ast::Ident, type_args: &[ast::Type], args: &[ast::Arg], span: Span) -> Expr {
        if !type_args.is_empty() {
            let resolved: Vec<Ty> = type_args.iter().map(|t| self.ty(t)).collect();
            if resolved.iter().any(|t| *t == Ty::Error) {
                return self.bad(span);
            }
            if let Ty::Struct(s) = self.instantiate_struct(&name.name, &resolved, span) {
                return self.struct_literal(s, args, span);
            }
            return self.bad(span);
        }
        let gs = self.generic_structs[&name.name].clone();
        let mut map = HashMap::new();
        for a in args {
            if let Some(n) = &a.name {
                if let Some((_, fty)) = gs.fields.iter().find(|(fnm, _)| fnm.name == n.name) {
                    let val = self.value(&a.expr, None);
                    self.unify_type(fty, &val.ty, &mut map);
                }
            }
        }
        let mut resolved = Vec::with_capacity(gs.type_params.len());
        for tp in &gs.type_params {
            let Some(ty) = map.get(&tp.name).cloned() else {
                self.err(Diag::new("E0104", name.span, format!("cannot infer type `{}` for `{}`", tp.name, name.name)));
                return self.bad(span);
            };
            resolved.push(ty);
        }
        if let Ty::Struct(s) = self.instantiate_struct(&name.name, &resolved, span) {
            return self.struct_literal(s, args, span);
        }
        self.bad(span)
    }

    fn call_generic(&mut self, name: &ast::Ident, type_args: &[ast::Type], args: &[ast::Arg], method: bool, span: Span) -> Expr {
        let gf = self.generic_funcs[&name.name].clone();
        if !self.count(name, args.len(), gf.params.len()) {
            return self.bad(span);
        }
        let mut map = HashMap::new();
        if !type_args.is_empty() {
            if type_args.len() != gf.type_params.len() {
                self.err(Diag::new("E0104", name.span, format!("`{}` expects {} type argument(s), got {}", name.name, gf.type_params.len(), type_args.len())));
                return self.bad(span);
            }
            for (tp, ta) in gf.type_params.iter().zip(type_args) {
                let t = self.ty(ta);
                if t == Ty::Error {
                    return self.bad(span);
                }
                map.insert(tp.name.clone(), t);
            }
        } else {
            for (a, p) in args.iter().zip(&gf.params) {
                let val = self.value(&a.expr, None);
                self.unify_type(&p.ty, &val.ty, &mut map);
            }
        }
        let mut resolved = Vec::with_capacity(gf.type_params.len());
        for tp in &gf.type_params {
            let Some(ty) = map.get(&tp.name).cloned() else {
                self.err(Diag::new("E0104", name.span, format!("cannot infer type `{}` for `{}`", tp.name, name.name)));
                return self.bad(span);
            };
            resolved.push(ty);
        }
        let mangled = self.mangle(&gf.name.name, &resolved);
        let f_idx = if let Some(&idx) = self.func_names.get(&mangled) {
            idx
        } else {
            let idx = self.sigs.len();
            self.func_names.insert(mangled.clone(), idx);
            let old_subst = std::mem::replace(&mut self.type_subst, map);
            let params: Vec<(String, Access, Ty)> =
                gf.params.iter().map(|p| (p.name.name.clone(), p.access, self.ty(&p.ty))).collect();
            let ret = gf.ret.as_ref().map_or(Ty::Nothing, |t| self.ty(t));
            self.sigs.push(Sig { span: gf.name.span, params: params.clone(), ret: ret.clone() });

            let old_locals = std::mem::take(&mut self.locals);
            let old_scopes = std::mem::replace(&mut self.scopes, vec![vec![]]);
            let old_loops = std::mem::replace(&mut self.loops, 0);
            let old_ret = self.ret.replace(ret.clone());

            let mut param_ids = vec![];
            for (i, p) in gf.params.iter().enumerate() {
                let kind = match p.access {
                    Access::Read => LocalKind::Read,
                    Access::Mut => LocalKind::Mut,
                    Access::Own => LocalKind::Own,
                };
                param_ids.push(self.declare(&p.name, params[i].2.clone(), kind));
            }
            let body = self.block(&gf.body);
            if !is_nothing(&ret) && !always_leaves(&body) {
                let d = Diag::new("E0105", gf.end, format!("`{}` can end without returning a value", gf.name.name))
                    .label("the end is reachable")
                    .note(gf.name.span, format!("promises to return {}", self.show(&ret)));
                self.err(d);
            }
            let compiled = Func {
                is_extern: false,
                at: gf.name.span,
                name: mangled,
                params: param_ids,
                ret,
                locals: std::mem::take(&mut self.locals),
                body,
            };
            self.mono_funcs.push((idx, compiled));

            self.locals = old_locals;
            self.scopes = old_scopes;
            self.loops = old_loops;
            self.ret = old_ret;
            self.type_subst = old_subst;
            idx
        };

        let (params, ret) = (self.sigs[f_idx].params.clone(), self.sigs[f_idx].ret.clone());
        let mut out = vec![];
        for (i, (arg, (pname, access, ty))) in args.iter().zip(&params).enumerate() {
            out.push(self.arg(arg, pname, *access, ty, method && i == 0));
        }
        Expr { kind: ExprKind::Op(Op::Call(f_idx), out), ty: ret, span }
    }

    fn spawn_call(&mut self, name: &ast::Ident, type_args: &[ast::Type], args: &[ast::Arg], span: Span) -> Expr {
        let call = self.call(name, type_args, args, false, span, None);
        if let ExprKind::Op(Op::Call(f_idx), call_args) = call.kind {
            for a in &call_args {
                if a.mode != Mode::Value {
                    self.err(Diag::new("E0302", a.expr.span, "`spawn` functions must take their arguments by value or `own`"));
                    return self.bad(span);
                }
            }
            return Expr {
                kind: ExprKind::Op(Op::Spawn(f_idx), call_args),
                ty: Ty::Task(Box::new(call.ty)),
                span,
            };
        }
        self.bad(span)
    }

    fn convert(&mut self, name: &ast::Ident, args: &[ast::Arg], to: &Ty, span: Span) -> Expr {
        if !self.count(name, args.len(), 1) {
            return self.bad(span);
        }
        if *to == Ty::Str {
            let (mut pieces, mut out) = (vec![], vec![]);
            self.piece(&args[0].expr, &mut pieces, &mut out);
            return Expr { kind: ExprKind::Op(Op::Text(pieces), out), ty: Ty::Str, span };
        }
        let want = if is_flexible(&args[0].expr) { Some(to) } else { None };
        let v = self.value(&args[0].expr, want);
        let v = self.finish_arg(&args[0], v, "value", Access::Read, false);
        let from = &v.expr.ty;
        if *from == Ty::Error {
            return self.bad(span);
        }
        if !matches!((from, to), (Ty::Int(_) | Ty::Float(_), Ty::Int(_) | Ty::Float(_))) {
            let d = Diag::new("E0109", span, format!("cannot convert {} to {}", self.show(from), self.show(to)));
            self.err(d);
            return self.bad(span);
        }
        Expr { kind: ExprKind::Op(Op::Convert, vec![v]), ty: to.clone(), span }
    }

    fn builtin(&mut self, name: &ast::Ident, args: &[ast::Arg], method: bool, span: Span, want: Option<&Ty>) -> Expr {
        let op = |op, args, ty| Expr { kind: ExprKind::Op(op, args), ty, span };
        if name.name == "print" {
            let (mut pieces, mut out) = (vec![], vec![]);
            for (i, a) in args.iter().enumerate() {
                if i > 0 {
                    pieces.push(Piece::Lit(" ".into()));
                }
                self.piece(&a.expr, &mut pieces, &mut out);
            }
            pieces.push(Piece::Lit("\n".into()));
            return op(Op::Print(pieces), out, Ty::Nothing);
        }
        if name.name == "ok" && args.is_empty() {
            return op(Op::Variant(0), vec![], Ty::Result(Box::new(Ty::Nothing)));
        }
        let two = matches!(name.name.as_str(), "push" | "remove" | "reserve" | "get_or" | "get" | "has" | "del");
        let three = name.name == "set";
        if !self.count(name, args.len(), 1 + two as usize + 2 * three as usize) {
            return self.bad(span);
        }
        if name.name == "assert" {
            let a = self.arg(&args[0], "condition", Access::Read, &Ty::Bool, method);
            return op(Op::Assert, vec![a], Ty::Nothing);
        }
        if let "some" | "ok" | "error" = name.name.as_str() {
            return self.wrap(name, &args[0], want, span);
        }
        let first = self.value(&args[0].expr, if name.name == "clone" { want } else { None });
        let ty = first.ty.clone();
        if ty == Ty::Error {
            return self.bad(span);
        }
        let wrong = |c: &Checker, needs: &str| {
            Diag::new("E0109", first.span, format!("`{}` needs {needs}, not {}", name.name, c.show(&ty)))
        };
        match (name.name.as_str(), &ty) {
            ("len", Ty::List(_) | Ty::Map(..) | Ty::Str) => {
                let a = self.finish_arg(&args[0], first, "value", Access::Read, method);
                op(Op::Len, vec![a], Ty::Int(IntTy::INT))
            }
            ("len", Ty::Array(_, n)) => {
                let _ = self.finish_arg(&args[0], first, "value", Access::Read, method);
                Expr { kind: ExprKind::Int(*n as i128), ty: Ty::Int(IntTy::INT), span }
            }
            ("set", Ty::Map(k, v)) => {
                let map = self.finish_arg(&args[0], first, "map", Access::Mut, method);
                let key = self.arg(&args[1], "key", Access::Own, k, false);
                let val = self.arg(&args[2], "value", Access::Own, v, false);
                op(Op::MapSet, vec![map, key, val], Ty::Nothing)
            }
            ("get", Ty::Map(k, v)) => {
                let map = self.finish_arg(&args[0], first, "map", Access::Read, method);
                let key = self.arg(&args[1], "key", Access::Read, k, false);
                op(Op::MapGet, vec![map, key], Ty::Option(v.clone()))
            }
            ("has", Ty::Map(k, _)) => {
                let map = self.finish_arg(&args[0], first, "map", Access::Read, method);
                let key = self.arg(&args[1], "key", Access::Read, k, false);
                op(Op::MapHas, vec![map, key], Ty::Bool)
            }
            ("del", Ty::Map(k, _)) => {
                let map = self.finish_arg(&args[0], first, "map", Access::Mut, method);
                let key = self.arg(&args[1], "key", Access::Read, k, false);
                op(Op::MapDel, vec![map, key], Ty::Bool)
            }
            ("keys", Ty::Map(k, _)) => {
                let map = self.finish_arg(&args[0], first, "map", Access::Read, method);
                op(Op::MapKeys, vec![map], Ty::List(k.clone()))
            }
            ("clone", _) => {
                let a = self.finish_arg(&args[0], first, "value", Access::Read, method);
                op(Op::Clone, vec![a], ty)
            }
            ("sqrt", Ty::Float(_)) => {
                let a = self.finish_arg(&args[0], first, "value", Access::Read, method);
                op(Op::Sqrt, vec![a], ty)
            }
            ("pop", Ty::List(t)) => {
                let a = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                op(Op::Pop, vec![a], (**t).clone())
            }
            ("clear", Ty::List(_)) => {
                let a = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                op(Op::Clear, vec![a], Ty::Nothing)
            }
            ("reverse", Ty::List(_)) => {
                let a = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                op(Op::Reverse, vec![a], Ty::Nothing)
            }
            ("sort", Ty::List(t)) if matches!(**t, Ty::Int(_) | Ty::Float(_) | Ty::Str | Ty::Bool) => {
                let a = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                op(Op::Sort, vec![a], Ty::Nothing)
            }
            ("sort", Ty::List(t)) if matches!(**t, Ty::Struct(_)) => {
                let d = Diag::new("E0109", span, format!("`sort` does not know how to order {}", self.show(t)));
                self.err(d.help("say which field to sort by, as in `songs.sort(by: title)`"));
                self.bad(span)
            }
            ("reserve", Ty::List(_)) => {
                let list = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                let cap = self.arg(&args[1], "capacity", Access::Read, &Ty::Int(IntTy::INT), false);
                op(Op::Reserve, vec![list, cap], Ty::Nothing)
            }
            ("push", Ty::List(t)) => {
                let list = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                let item = self.arg(&args[1], "item", Access::Own, t, false);
                op(Op::Push, vec![list, item], Ty::Nothing)
            }
            ("remove", Ty::List(t)) => {
                let list = self.finish_arg(&args[0], first, "list", Access::Mut, method);
                let index = self.arg(&args[1], "index", Access::Read, &Ty::Int(IntTy::INT), false);
                op(Op::Remove, vec![list, index], (**t).clone())
            }
            ("get_or", Ty::Option(t) | Ty::Result(t)) if **t != Ty::Nothing => {
                let from = self.finish_arg(&args[0], first, "value", Access::Own, method);
                let other = self.arg(&args[1], "fallback", Access::Own, t, false);
                op(Op::GetOr, vec![from, other], (**t).clone())
            }
            (n, _) => {
                let needs = match n {
                    "get_or" => "an Option or Result with a value",
                    "len" => "a list or str",
                    "sqrt" => "a float",
                    _ => "a list",
                };
                let d = wrong(self, needs);
                self.err(d);
                self.bad(span)
            }
        }
    }
}

/// A type as it is written in the source.
pub fn show(structs: &[Struct], ty: &Ty) -> String {
    match ty {
        Ty::Struct(i) => structs[*i].name.clone(),
        Ty::List(t) => format!("[{}]", show(structs, t)),
        Ty::Array(t, n) => format!("[{}: {n}]", show(structs, t)),
        Ty::Map(k, v) => format!("Map[{}, {}]", show(structs, k), show(structs, v)),
        Ty::Task(t) => format!("Task[{}]", show(structs, t)),
        Ty::Option(t) => format!("Option[{}]", show(structs, t)),
        Ty::Result(t) if **t == Ty::Nothing => "Result".into(),
        Ty::Result(t) => format!("Result[{}]", show(structs, t)),
        Ty::Nothing => "nothing".into(),
        Ty::Error => "?".into(),
        _ => TYPES.iter().find(|t| t.1 == *ty).unwrap().0.into(),
    }
}

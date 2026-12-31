//! Tokens to syntax tree.

use crate::ast::*;
use crate::diag::{Diag, Span};
use crate::lexer::{StrPart, Tok, Token};

/// Keeps hostile input from overflowing the compiler's stack.
const MAX_DEPTH: usize = 200;

pub struct Parser {
    toks: Vec<Token>,
    i: usize,
    depth: usize,
    diags: Vec<Diag>,
    pub(crate) place: crate::ui::Place,
    /// The function being read: where it starts and a number made of its name.
    pub(crate) home: (usize, u64),
}

/// The error has already been recorded; the caller should recover.
pub(crate) struct Failed;
pub(crate) type Res<T> = Result<T, Failed>;

pub fn parse(toks: Vec<Token>) -> (Program, Vec<Diag>) {
    let mut p = Parser { toks, i: 0, depth: 0, diags: vec![], place: Default::default(), home: (0, 0) };
    let mut prog = Program::default();
    loop {
        p.skip_newlines();
        if p.tok() == &Tok::Eof {
            break;
        }
        let start = p.i;
        let r = if p.is("fn") || p.is("extern") {
            p.func().map(|f| prog.funcs.push(f))
        } else if p.is("struct") {
            p.structure().map(|s| prog.structs.push(s))
        } else if p.is("enum") {
            p.enumeration().map(|e| prog.enums.push(e))
        } else if p.is("import") {
            p.import().map(|i| prog.imports.push(i))
        } else if matches!(p.tok(), Tok::Ident(s) if s == "test") {
            p.test_block().map(|t| prog.tests.push(t))
        } else if matches!(p.tok(), Tok::Ident(s) if s == "bundle") {
            p.import().map(|b| prog.bundles.push(b))
        } else if matches!(p.tok(), Tok::Ident(s) if s == "style") {
            p.style_def().map(|f| prog.funcs.push(f))
        } else if matches!(p.tok(), Tok::Ident(s) if s == "view") {
            p.view().map(|f| prog.funcs.push(f))
        } else {
            p.fail(
                "expected a function, struct, enum or import here",
                "only `fn`, `struct`, `enum` and `import` can appear outside a function",
            )
        };
        if r.is_err() {
            if p.i == start {
                p.i += 1;
            }
            while !(p.starts_view() || p.is("fn") || p.is("extern") || p.is("struct") || p.is("enum") || p.is("import") || p.tok() == &Tok::Eof) {
                p.i += 1;
            }
        }
    }
    (prog, p.diags)
}

impl Parser {
    pub(crate) fn peek(&self, ahead: usize) -> &Tok {
        self.toks.get(self.i + ahead).map_or(&Tok::Eof, |t| &t.tok)
    }
    pub(crate) fn peek_is(&self, ahead: usize, s: &str) -> bool {
        matches!(self.peek(ahead), Tok::Sym(t) if *t == s)
    }
    pub(crate) fn report(&mut self, d: Diag) {
        self.diags.push(d);
    }
    /// A `view` at the start of a line, for finding the next definition.
    fn starts_view(&self) -> bool {
        matches!(self.tok(), Tok::Ident(s) if s == "view" || s == "style" || s == "bundle")
            && matches!(self.peek(1), Tok::Ident(_) | Tok::Str(_))
            && self.i > 0
            && self.toks[self.i - 1].tok == Tok::Newline
    }
    pub(crate) fn tok(&self) -> &Tok {
        &self.toks[self.i].tok
    }
    pub(crate) fn span(&self) -> Span {
        self.toks[self.i].span
    }
    fn prev(&self) -> Span {
        self.toks[self.i.saturating_sub(1)].span
    }
    pub(crate) fn bump(&mut self) {
        if self.i + 1 < self.toks.len() {
            self.i += 1;
        }
    }
    pub(crate) fn is(&self, s: &str) -> bool {
        matches!(self.tok(), Tok::Sym(t) if *t == s)
    }
    fn eat(&mut self, s: &str) -> bool {
        let yes = self.is(s);
        if yes {
            self.bump();
        }
        yes
    }
    fn skip_newlines(&mut self) {
        while self.tok() == &Tok::Newline {
            self.bump();
        }
    }
    fn found(&self) -> String {
        match self.tok() {
            Tok::Newline => "the end of the line".into(),
            Tok::Eof => "the end of the file".into(),
            Tok::Sym(s) => format!("`{s}`"),
            Tok::Ident(s) => format!("`{s}`"),
            Tok::Int(_) | Tok::Float(_) => "a number".into(),
            Tok::Str(_) => "a string".into(),
        }
    }
    pub(crate) fn fail<T>(&mut self, msg: impl Into<String>, help: &str) -> Res<T> {
        let mut d = Diag::new("E0002", self.span(), msg).label(format!("found {}", self.found()));
        if !help.is_empty() {
            d = d.help(help);
        }
        self.diags.push(d);
        Err(Failed)
    }
    pub(crate) fn expect(&mut self, s: &str, place: &str) -> Res<()> {
        if self.eat(s) {
            return Ok(());
        }
        self.fail(format!("expected `{s}` {place}"), "")
    }
    pub(crate) fn ident(&mut self, what: &str) -> Res<Ident> {
        if let Tok::Ident(name) = self.tok() {
            let id = Ident { name: name.clone(), span: self.span() };
            self.bump();
            return Ok(id);
        }
        self.fail(format!("expected {what}"), "")
    }
    fn nested<T>(&mut self, f: impl FnOnce(&mut Self) -> Res<T>) -> Res<T> {
        if self.depth == MAX_DEPTH {
            return self.fail("this code is nested too deeply", "split it into smaller pieces");
        }
        self.depth += 1;
        let r = f(self);
        self.depth -= 1;
        r
    }

    fn test_block(&mut self) -> Res<Test> {
        let sp = self.span();
        self.bump();
        let name = if let Tok::Str(parts) = self.tok().clone() {
            if parts.len() == 1 {
                if let StrPart::Lit(s) = &parts[0] {
                    let s = s.clone();
                    self.bump();
                    s
                } else {
                    return self.fail("expected a plain string name for `test`", "");
                }
            } else {
                return self.fail("expected a plain string name for `test`", "");
            }
        } else {
            return self.fail("expected a test name string, like `test \"adds\" { ... }`", "");
        };
        let body = self.block()?;
        Ok(Test { name, span: sp, body, end: self.prev() })
    }

    fn import(&mut self) -> Res<(String, Span)> {
        self.bump();
        let sp = self.span();
        if let Tok::Str(parts) = self.tok().clone() {
            if parts.len() == 1 {
                if let StrPart::Lit(path) = &parts[0] {
                    let path = path.clone();
                    self.bump();
                    return Ok((path, sp));
                }
            }
            return self.fail("expected a plain string path here", "");
        }
        self.fail("expected a string path, as in `import \"math.rev\"`", "")
    }

    fn type_params(&mut self) -> Res<Vec<Ident>> {
        let mut out = vec![];
        if !self.eat("[") {
            return Ok(out);
        }
        while !self.is("]") {
            out.push(self.ident("a type parameter name")?);
            if !self.eat(",") {
                break;
            }
        }
        self.expect("]", "after the type parameters")?;
        Ok(out)
    }

    pub(crate) fn func(&mut self) -> Res<Func> {
        let is_extern = self.eat("extern");
        if is_extern {
            self.expect("fn", "after `extern`")?;
        } else {
            self.bump();
        }
        let name = self.ident("a function name")?;
        self.home = (name.span.lo, crate::diag::number(name.name.as_bytes()) & 0xffff_ffff);
        let type_params = self.type_params()?;
        self.expect("(", "after the function name")?;
        let mut params = vec![];
        while !self.is(")") {
            let access = if self.eat("mut") {
                Access::Mut
            } else if self.eat("own") {
                Access::Own
            } else {
                Access::Read
            };
            let name = self.ident("a parameter name")?;
            self.expect(":", "and a type after the parameter name")?;
            params.push(Param { name, access, ty: self.ty()? });
            if !self.eat(",") {
                break;
            }
        }
        self.expect(")", "after the parameters")?;
        let ret = if self.eat("->") { Some(self.ty()?) } else { None };
        let body = if is_extern { vec![] } else { self.block()? };
        Ok(Func { is_extern, name, type_params, params, ret, body, end: self.prev() })
    }

    fn structure(&mut self) -> Res<Struct> {
        self.bump();
        let name = self.ident("a struct name")?;
        let type_params = self.type_params()?;
        self.expect("{", "after the struct name")?;
        let mut fields = vec![];
        loop {
            self.skip_newlines();
            if self.eat("}") {
                return Ok(Struct { name, type_params, fields });
            }
            let f = self.ident("a field name")?;
            self.expect(":", "and a type after the field name")?;
            fields.push((f, self.ty()?));
            if !self.eat(",") && !self.is("}") && self.tok() != &Tok::Newline {
                return self.fail("expected a new line or `,` after this field", "");
            }
        }
    }

    fn enumeration(&mut self) -> Res<Enum> {
        self.bump();
        let name = self.ident("an enum name")?;
        let type_params = self.type_params()?;
        self.expect("{", "after the enum name")?;
        let mut variants = vec![];
        loop {
            self.skip_newlines();
            if self.eat("}") {
                return Ok(Enum { name, type_params, variants });
            }
            let v = self.ident("a variant name")?;
            let mut fields = vec![];
            if self.eat("(") {
                while !self.is(")") {
                    let f = self.ident("a name for this value")?;
                    self.expect(":", "and a type after the name")?;
                    fields.push((f, self.ty()?));
                    if !self.eat(",") {
                        break;
                    }
                }
                self.expect(")", "after the variant's values")?;
            }
            variants.push((v, fields));
            if !self.eat(",") && !self.is("}") && self.tok() != &Tok::Newline {
                return self.fail("expected a new line or `,` after this variant", "");
            }
        }
    }

    fn match_stmt(&mut self) -> Res<StmtKind> {
        self.bump();
        let own = self.eat("own");
        let subject = self.expr()?;
        self.expect("{", "to start the cases")?;
        let (mut arms, mut els) = (vec![], None);
        loop {
            self.skip_newlines();
            if self.eat("}") {
                return Ok(StmtKind::Match { subject, own, arms, els });
            }
            if els.is_some() {
                return self.fail("`else` must be the last case", "");
            }
            if self.eat("else") {
                els = Some(self.block()?);
                continue;
            }
            let mut patterns = vec![];
            loop {
                patterns.push(self.pattern()?);
                if !self.eat(",") {
                    break;
                }
                self.skip_newlines();
            }
            arms.push(Arm { patterns, body: self.block()? });
        }
    }

    fn pattern(&mut self) -> Res<Pattern> {
        if !matches!(self.tok(), Tok::Ident(_)) {
            return Ok(Pattern::Value(self.unary()?));
        }
        let name = self.ident("a case")?;
        let mut binds = vec![];
        if self.eat("(") {
            while !self.is(")") {
                binds.push(self.ident("a name for the value inside, or `_`")?);
                if !self.eat(",") {
                    break;
                }
            }
            self.expect(")", "after the names")?;
        }
        Ok(Pattern::Variant { name, binds })
    }

    fn ty(&mut self) -> Res<Type> {
        if self.eat("[") {
            let inner = self.nested(|p| p.ty())?;
            if self.eat(":") {
                if let Tok::Int(n) = self.tok().clone() {
                    if n == 0 || n > 1_000_000 {
                        return self.fail("array length must be between 1 and 1,000,000", "");
                    }
                    self.bump();
                    self.expect("]", "after the array length")?;
                    return Ok(Type::Array(Box::new(inner), n as usize));
                }
                return self.fail("expected a constant array length after `:`", "");
            }
            self.expect("]", "after the list's element type")?;
            return Ok(Type::List(Box::new(inner)));
        }
        let mut name = self.ident("a type")?;
        self.of_package(&mut name)?;
        if self.eat("[") {
            let mut args = vec![];
            while !self.is("]") {
                args.push(self.nested(|p| p.ty())?);
                if !self.eat(",") {
                    break;
                }
            }
            self.expect("]", "after the type inside")?;
            return Ok(Type::Of(name, args));
        }
        Ok(Type::Name(name))
    }

    /// `greet.Item` where only a type or a function can be. See names.rs.
    fn of_package(&mut self, name: &mut Ident) -> Res<()> {
        if self.eat(".") {
            let inner = self.ident("a name from the package after `.`")?;
            name.name = format!("{}.{}", name.name, inner.name);
            name.span = name.span.to(inner.span);
        }
        Ok(())
    }

    pub(crate) fn block(&mut self) -> Res<Block> {
        self.nested(|p| {
            let open = p.span();
            p.expect("{", "to start a block")?;
            let mut out = vec![];
            loop {
                p.skip_newlines();
                if p.eat("}") {
                    return Ok(out);
                }
                if p.tok() == &Tok::Eof {
                    let d = Diag::new("E0002", open, "this `{` is never closed").label("opened here");
                    p.diags.push(d);
                    return Err(Failed);
                }
                match p.stmt() {
                    Ok(s) => {
                        out.push(s);
                        if p.tok() != &Tok::Newline && !p.is("}") {
                            let _ = p.fail::<()>("expected the end of the statement", "put each statement on its own line");
                            p.recover();
                        }
                    }
                    Err(Failed) => p.recover(),
                }
            }
        })
    }

    /// Skips to the end of the current statement, stepping over whole blocks.
    fn recover(&mut self) {
        let mut open = 0;
        loop {
            match self.tok() {
                Tok::Eof => return,
                Tok::Newline if open == 0 => return,
                Tok::Sym("{") => open += 1,
                Tok::Sym("}") if open == 0 => return,
                Tok::Sym("}") => open -= 1,
                _ => {}
            }
            self.bump();
        }
    }

    fn stmt(&mut self) -> Res<Stmt> {
        let start = self.span();
        if let Some(r) = self.ui_stmt() {
            return r.map(|kind| Stmt { kind, span: start.to(self.prev()) });
        }
        let kind = match self.tok() {
            Tok::Sym(k @ ("let" | "var")) => {
                let var = *k == "var";
                self.bump();
                let name = self.ident("a variable name")?;
                let ty = if self.eat(":") { Some(self.ty()?) } else { None };
                if !self.is("=") {
                    return self.fail("expected `=` and a value", "every variable needs a starting value");
                }
                self.bump();
                StmtKind::Let { var, name, ty, init: self.expr()? }
            }
            Tok::Sym("if") => self.if_stmt()?,
            Tok::Sym("match") => self.match_stmt()?,
            Tok::Sym("while") => {
                self.bump();
                StmtKind::While { cond: self.expr()?, body: self.in_loop()? }
            }
            Tok::Sym("unsafe") => {
                self.bump();
                StmtKind::Unsafe(self.block()?)
            }
            Tok::Sym("for") => {
                self.bump();
                let name = self.ident("a loop variable name")?;
                self.expect("in", "after the loop variable")?;
                if self.place.active && matches!(self.tok(), Tok::Ident(n) if n == "rows") && self.peek_is(1, "(") {
                    return Ok(Stmt { kind: self.rows(name)?, span: start });
                }
                let lo = self.expr()?;
                let iter = if self.is("..") || self.is("..=") {
                    let inclusive = self.is("..=");
                    self.bump();
                    Iter::Range { lo, hi: self.expr()?, inclusive }
                } else {
                    Iter::Each(lo)
                };
                StmtKind::For { name, iter, body: self.in_loop()? }
            }
            Tok::Sym("return") => {
                self.check_leave("return")?;
                self.bump();
                let none = self.tok() == &Tok::Newline || self.is("}");
                StmtKind::Return(if none { None } else { Some(self.expr()?) })
            }
            Tok::Sym("break") => {
                self.check_leave("break")?;
                self.bump();
                StmtKind::Break
            }
            Tok::Sym("continue") => {
                self.check_leave("continue")?;
                self.bump();
                StmtKind::Continue
            }
            _ => {
                let e = self.expr()?;
                let op = match self.tok() {
                    Tok::Sym("=") => Some(None),
                    Tok::Sym(s) => match s.strip_suffix('=').and_then(BinOp::parse) {
                        Some((op, _)) if !op.is_compare() => Some(Some(op)),
                        _ => None,
                    },
                    _ => None,
                };
                match op {
                    Some(op) => {
                        self.bump();
                        StmtKind::Assign { target: e, op, value: self.expr()? }
                    }
                    None => StmtKind::Expr(e),
                }
            }
        };
        Ok(Stmt { kind, span: start.to(self.prev()) })
    }

    fn if_stmt(&mut self) -> Res<StmtKind> {
        self.bump();
        let cond = self.expr()?;
        let then = self.block()?;
        // `else` may start the line after the closing brace.
        let mut j = self.i;
        while self.toks[j].tok == Tok::Newline {
            j += 1;
        }
        let mut els = vec![];
        if self.toks[j].tok == Tok::Sym("else") {
            self.i = j + 1;
            let start = self.span();
            if self.is("if") {
                let kind = self.nested(|p| p.if_stmt())?;
                els.push(Stmt { kind, span: start.to(self.prev()) });
            } else {
                els = self.block()?;
            }
        }
        Ok(StmtKind::If { cond, then, els })
    }

    pub(crate) fn expr(&mut self) -> Res<Expr> {
        if self.is("if") {
            return self.nested(|p| p.if_value());
        }
        self.nested(|p| p.binary(0))
    }

    /// `if cond { a } else { b }` as a value.
    fn if_value(&mut self) -> Res<Expr> {
        let start = self.span();
        self.bump();
        let cond = self.expr()?;
        let then = self.one_value()?;
        self.skip_lines();
        if !self.eat("else") {
            return self.fail("an `if` that gives a value needs an `else`", "write `if ready { 1 } else { 0 }`");
        }
        let other = if self.is("if") { self.nested(|p| p.if_value())? } else { self.one_value()? };
        Ok(Expr { kind: ExprKind::If(Box::new(cond), Box::new(then), Box::new(other)), span: start.to(self.prev()) })
    }

    fn one_value(&mut self) -> Res<Expr> {
        self.expect("{", "before the value")?;
        self.skip_lines();
        let e = self.expr()?;
        self.skip_lines();
        if !self.eat("}") {
            return self.fail("each side of an `if` that gives a value holds one value", "to do more, set a `var` in an ordinary `if`");
        }
        Ok(e)
    }

    fn skip_lines(&mut self) {
        while self.tok() == &Tok::Newline {
            self.bump();
        }
    }

    fn binary(&mut self, min: u8) -> Res<Expr> {
        let start = self.span();
        let mut left = if self.is("not") {
            self.bump();
            let e = self.nested(|p| p.binary(BinOp::NOT_LEVEL))?;
            Expr { span: start.to(e.span), kind: ExprKind::Unary(UnOp::Not, Box::new(e)) }
        } else {
            self.unary()?
        };
        let mut compared = false;
        loop {
            let Tok::Sym(s) = self.tok() else { return Ok(left) };
            let Some((op, level)) = BinOp::parse(s) else { return Ok(left) };
            if level < min {
                return Ok(left);
            }
            if level == BinOp::COMPARE_LEVEL {
                if compared {
                    return self.fail("comparisons cannot be chained", "write `a < b and b < c`");
                }
                compared = true;
            }
            self.bump();
            let right = self.nested(|p| p.binary(level + 1))?;
            let span = left.span.to(right.span);
            left = Expr { kind: ExprKind::Binary(op, Box::new(left), Box::new(right)), span };
        }
    }

    fn unary(&mut self) -> Res<Expr> {
        let op = match self.tok() {
            Tok::Sym("-") => UnOp::Neg,
            Tok::Sym("~") => UnOp::BitNot,
            _ => return self.postfix(),
        };
        let start = self.span();
        self.bump();
        let e = self.nested(|p| p.unary())?;
        Ok(Expr { span: start.to(e.span), kind: ExprKind::Unary(op, Box::new(e)) })
    }

    fn postfix(&mut self) -> Res<Expr> {
        let mut e = self.atom()?;
        loop {
            let start = e.span;
            let kind = if self.eat("[") {
                let i = self.expr()?;
                self.expect("]", "after the index")?;
                ExprKind::Index(Box::new(e), Box::new(i))
            } else if self.eat(".") {
                let name = self.ident("a field or function name after `.`")?;
                if self.is("(") {
                    let mut args = vec![Arg { name: None, is_mut: false, expr: e }];
                    self.args(&mut args)?;
                    ExprKind::Call { name, type_args: vec![], args, method: true }
                } else {
                    ExprKind::Field(Box::new(e), name)
                }
            } else if self.eat("?") {
                ExprKind::Try(Box::new(e))
            } else if self.is("(") {
                return self.fail("only a named function can be called", "");
            } else {
                return Ok(e);
            };
            e = Expr { kind, span: start.to(self.prev()) };
        }
    }

    pub(crate) fn args(&mut self, out: &mut Vec<Arg>) -> Res<()> {
        self.bump();
        while !self.is(")") {
            let named = matches!(self.tok(), Tok::Ident(_)) && self.toks[self.i + 1].tok == Tok::Sym(":");
            let name = if named {
                let id = self.ident("a field name")?;
                self.bump();
                Some(id)
            } else {
                None
            };
            let is_mut = self.eat("mut");
            out.push(Arg { name, is_mut, expr: self.expr()? });
            if !self.eat(",") {
                break;
            }
        }
        self.expect(")", "after the arguments")
    }

    fn try_type_args(&mut self) -> Res<Vec<Type>> {
        self.bump();
        let mut out = vec![];
        while !self.is("]") {
            out.push(self.nested(|p| p.ty())?);
            if !self.eat(",") {
                break;
            }
        }
        self.expect("]", "after type arguments")?;
        Ok(out)
    }

    fn atom(&mut self) -> Res<Expr> {
        let span = self.span();
        let kind = match self.tok().clone() {
            Tok::Int(v) => ExprKind::Int(v),
            Tok::Float(v) => ExprKind::Float(v),
            Tok::Sym("true") => ExprKind::Bool(true),
            Tok::Sym("false") => ExprKind::Bool(false),
            Tok::Str(parts) => {
                let mut out = vec![];
                for part in parts {
                    out.push(match part {
                        StrPart::Lit(s) => StrPiece::Lit(s),
                        StrPart::Expr(toks) => StrPiece::Expr(self.embedded(toks)?),
                    });
                }
                ExprKind::Str(out)
            }
            Tok::Ident(name) => {
                self.bump();
                if self.is("[") {
                    let saved = self.i;
                    let saved_diags = self.diags.len();
                    if let Ok(type_args) = self.try_type_args() {
                        if self.is("(") {
                            let mut args = vec![];
                            self.args(&mut args)?;
                            let name = Ident { name, span };
                            return Ok(Expr {
                                kind: ExprKind::Call { name, type_args, args, method: false },
                                span: span.to(self.prev()),
                            });
                        }
                    }
                    self.i = saved;
                    self.diags.truncate(saved_diags);
                }
                if self.is("(") {
                    let mut args = vec![];
                    self.args(&mut args)?;
                    let name = Ident { name, span };
                    return Ok(Expr {
                        kind: ExprKind::Call { name, type_args: vec![], args, method: false },
                        span: span.to(self.prev()),
                    });
                }
                return Ok(Expr { kind: ExprKind::Name(name), span });
            }
            Tok::Sym("(") => {
                self.bump();
                let e = self.expr()?;
                self.expect(")", "to close this group")?;
                return Ok(Expr { kind: e.kind, span: span.to(self.prev()) });
            }
            Tok::Sym("spawn") => {
                self.bump();
                let mut name = self.ident("a function name after `spawn`")?;
                self.of_package(&mut name)?;
                let type_args = if self.is("[") { self.try_type_args()? } else { vec![] };
                let mut args = vec![];
                self.args(&mut args)?;
                return Ok(Expr {
                    kind: ExprKind::Spawn { name, type_args, args },
                    span: span.to(self.prev()),
                });
            }
            Tok::Sym("[") => {
                self.bump();
                if !self.is("]") {
                    let first = self.expr()?;
                    if self.eat(":") {
                        if let Tok::Int(n) = self.tok().clone() {
                            if n == 0 || n > 1_000_000 {
                                return self.fail("array length must be between 1 and 1,000,000", "");
                            }
                            self.bump();
                            self.expect("]", "to close this array")?;
                            return Ok(Expr {
                                kind: ExprKind::ArrayRepeat(Box::new(first), n as usize),
                                span: span.to(self.prev()),
                            });
                        }
                        return self.fail("expected a constant array length after `:`", "");
                    }
                    let mut items = vec![first];
                    while self.eat(",") {
                        if self.is("]") {
                            break;
                        }
                        items.push(self.expr()?);
                    }
                    self.expect("]", "to close this list")?;
                    return Ok(Expr { kind: ExprKind::List(items), span: span.to(self.prev()) });
                }
                self.expect("]", "to close this list")?;
                return Ok(Expr { kind: ExprKind::List(vec![]), span: span.to(self.prev()) });
            }
            _ => return self.fail("expected a value here", ""),
        };
        self.bump();
        Ok(Expr { kind, span })
    }

    /// Parses the tokens of one `{...}` inside a string.
    fn embedded(&mut self, toks: Vec<Token>) -> Res<Expr> {
        let outer = std::mem::replace(&mut self.toks, toks);
        let at = std::mem::replace(&mut self.i, 0);
        let mut r = self.expr();
        if r.is_ok() && self.tok() != &Tok::Eof {
            r = self.fail("expected `}` after this value", "");
        }
        self.toks = outer;
        self.i = at;
        r
    }
}

//! The typed tree: every name resolved, every type known.

use crate::ast::{BinOp, UnOp};
use crate::builtins::Native;
use crate::diag::Span;

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub struct IntTy {
    pub signed: bool,
    pub bits: u32,
}

impl IntTy {
    pub const INT: IntTy = IntTy { signed: true, bits: 64 };
    pub fn lowest(self) -> i128 {
        if self.signed { -(1 << (self.bits - 1)) } else { 0 }
    }
    pub fn highest(self) -> i128 {
        (1 << (self.bits - self.signed as u32)) - 1
    }
}

#[derive(Clone, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Ty {
    Int(IntTy),
    Float(u32),
    Bool,
    Str,
    List(Box<Ty>),
    Array(Box<Ty>, usize),
    Map(Box<Ty>, Box<Ty>),
    Task(Box<Ty>),
    /// Variants, in order: `none`, `some(value)`.
    Option(Box<Ty>),
    /// Variants, in order: `ok(value)`, `error(message)`. `Nothing` inside
    /// means `ok` carries no value.
    Result(Box<Ty>),
    /// A struct or an enum.
    Struct(usize),
    /// The result of a function that returns nothing.
    Nothing,
    /// Already reported; silences follow-on errors.
    Error,
}

pub struct Program {
    pub structs: Vec<Struct>,
    pub funcs: Vec<Func>,
    pub main: usize,
}

pub struct Struct {
    pub name: String,
    pub fields: Vec<(String, Ty)>,
    /// Not empty for enums, which have no `fields`.
    pub variants: Vec<Variant>,
    /// Holds a `str` or list somewhere, so it has an owner and moves.
    pub moves: bool,
}

#[derive(Clone)]
pub struct Variant {
    pub name: String,
    pub values: Vec<Ty>,
}

/// The variants of an enum, `Option` or `Result`; `None` for other types.
pub fn variants(structs: &[Struct], ty: &Ty) -> Option<Vec<Variant>> {
    let v = |name: &str, values| Variant { name: name.into(), values };
    match ty {
        Ty::Option(t) => Some(vec![v("none", vec![]), v("some", vec![(**t).clone()])]),
        Ty::Result(t) => {
            let ok = if **t == Ty::Nothing { vec![] } else { vec![(**t).clone()] };
            Some(vec![v("ok", ok), v("error", vec![Ty::Str])])
        }
        Ty::Struct(i) if !structs[*i].variants.is_empty() => Some(structs[*i].variants.clone()),
        _ => None,
    }
}

pub fn moves(structs: &[Struct], ty: &Ty) -> bool {
    match ty {
        Ty::Str | Ty::List(_) | Ty::Map(..) | Ty::Task(_) | Ty::Result(_) => true,
        Ty::Array(t, _) => moves(structs, t),
        Ty::Option(t) => moves(structs, t),
        Ty::Struct(i) => structs[*i].moves,
        _ => false,
    }
}

pub struct Func {
    pub is_extern: bool,
    /// Its name in the source.
    pub at: Span,
    pub name: String,
    pub params: Vec<LocalId>,
    pub ret: Ty,
    pub locals: Vec<Local>,
    pub body: Vec<Stmt>,
}

pub type LocalId = usize;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LocalKind {
    Let,
    Var,
    /// `x: T`
    Read,
    /// `mut x: T`
    Mut,
    /// `own x: T`
    Own,
    /// The variable of a `for` loop, or a name for part of a matched variable.
    Loop,
}

pub struct Local {
    pub name: String,
    pub ty: Ty,
    pub kind: LocalKind,
    pub span: Span,
}

pub enum Stmt {
    Let(LocalId, Expr),
    Assign { target: Expr, value: Expr },
    /// `value.mode` is `Value` or `Read`.
    Update { target: Expr, op: BinOp, value: Arg, span: Span },
    Expr(Expr),
    If { cond: Expr, then: Vec<Stmt>, els: Vec<Stmt> },
    While { cond: Expr, body: Vec<Stmt> },
    Unsafe(Vec<Stmt>),
    ForRange { var: LocalId, lo: Expr, hi: Expr, inclusive: bool, body: Vec<Stmt> },
    ForEach { var: LocalId, list: Expr, body: Vec<Stmt> },
    /// `own` means the subject is taken apart rather than looked into.
    Match { subject: Expr, own: bool, arms: Vec<Arm>, els: Option<Vec<Stmt>> },
    Return(Option<Expr>),
    Break,
    Continue,
}

pub struct Arm {
    pub test: Test,
    /// Which value of the variant each name stands for.
    pub binds: Vec<(usize, LocalId)>,
    pub body: Vec<Stmt>,
}

pub enum Test {
    Variants(Vec<usize>),
    Values(Vec<Expr>),
}

pub struct Expr {
    pub kind: ExprKind,
    pub ty: Ty,
    pub span: Span,
}

pub enum ExprKind {
    Int(i128),
    Float(f64),
    Bool(bool),
    Str(String),
    Local(LocalId),
    Field(Box<Expr>, usize),
    Index(Box<Expr>, Box<Expr>),
    /// Short-circuiting `and` (true) or `or` (false).
    Logic(bool, Box<Expr>, Box<Expr>),
    /// Only one of the two values is evaluated.
    If(Box<Expr>, Box<Expr>, Box<Expr>),
    /// `value?`: leaves the function on `none` or `error`.
    Try(Box<Expr>),
    /// Everything that takes operands. All share one evaluation rule.
    Op(Op, Vec<Arg>),
}

impl Expr {
    pub fn is_place(&self) -> bool {
        matches!(self.kind, ExprKind::Local(_) | ExprKind::Field(..) | ExprKind::Index(..))
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    /// Copied or moved in.
    Value,
    /// Borrowed for reading.
    Read,
    /// Borrowed exclusively.
    Mut,
}

pub struct Arg {
    pub mode: Mode,
    pub expr: Expr,
}

pub enum Op {
    Call(usize),
    Binary(BinOp),
    Unary(UnOp),
    Convert,
    /// Argument `i` initialises field `order[i]`.
    Struct(Vec<usize>),
    List,
    ArrayRepeat(usize),
    Spawn(usize),
    Join,
    /// Builds variant number `.0`.
    Variant(usize),
    Native(&'static Native),
    GetOr,
    Text(Vec<Piece>),
    Print(Vec<Piece>),
    Len,
    Push,
    Pop,
    Remove,
    Clear,
    Reserve,
    Sort,
    /// Keys in order of importance: the fields that lead to each, and whether the largest comes first.
    SortBy(Vec<(Vec<usize>, bool)>),
    Reverse,
    Clone,
    Assert,
    Sqrt,
    MapNew,
    MapSet,
    MapGet,
    MapHas,
    MapDel,
    MapKeys,
}

pub enum Piece {
    Lit(String),
    Arg(usize),
}

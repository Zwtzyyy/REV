//! The syntax tree: what was written, before names and types are known.

use crate::diag::Span;

#[derive(Clone, Debug)]
pub struct Ident {
    pub name: String,
    pub span: Span,
}

#[derive(Default, Debug)]
pub struct Program {
    pub imports: Vec<(String, Span)>,
    /// Files that travel inside the program.
    pub bundles: Vec<(String, Span)>,
    pub structs: Vec<Struct>,
    pub enums: Vec<Enum>,
    pub funcs: Vec<Func>,
    pub tests: Vec<Test>,
}

#[derive(Clone, Debug)]
pub struct Test {
    pub name: String,
    pub span: Span,
    pub body: Block,
    pub end: Span,
}

#[derive(Clone, Debug)]
pub struct Struct {
    pub name: Ident,
    pub type_params: Vec<Ident>,
    pub fields: Vec<(Ident, Type)>,
}

#[derive(Clone, Debug)]
pub struct Enum {
    pub name: Ident,
    pub type_params: Vec<Ident>,
    pub variants: Vec<(Ident, Vec<(Ident, Type)>)>,
}

#[derive(Clone, Debug)]
pub struct Func {
    pub is_extern: bool,
    pub name: Ident,
    pub type_params: Vec<Ident>,
    pub params: Vec<Param>,
    pub ret: Option<Type>,
    pub body: Block,
    /// The closing brace (or signature end for `extern fn`).
    pub end: Span,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Access {
    Read,
    Mut,
    Own,
}

#[derive(Clone, Debug)]
pub struct Param {
    pub name: Ident,
    pub access: Access,
    pub ty: Type,
}

#[derive(Clone, Debug)]
pub enum Type {
    Name(Ident),
    List(Box<Type>),
    /// Fixed-size stack array `[T; N]`.
    Array(Box<Type>, usize),
    /// `Option[T]`, `Result[T]`, `Map[K, V]`, `Task[T]`.
    Of(Ident, Vec<Type>),
}

pub type Block = Vec<Stmt>;

#[derive(Clone, Debug)]
pub struct Stmt {
    pub kind: StmtKind,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum StmtKind {
    Let { var: bool, name: Ident, ty: Option<Type>, init: Expr },
    Assign { target: Expr, op: Option<BinOp>, value: Expr },
    Expr(Expr),
    If { cond: Expr, then: Block, els: Block },
    While { cond: Expr, body: Block },
    Unsafe(Block),
    For { name: Ident, iter: Iter, body: Block },
    Match { subject: Expr, own: bool, arms: Vec<Arm>, els: Option<Block> },
    Return(Option<Expr>),
    Break,
    Continue,
}

#[derive(Clone, Debug)]
pub struct Arm {
    pub patterns: Vec<Pattern>,
    pub body: Block,
}

#[derive(Clone, Debug)]
pub enum Pattern {
    Variant { name: Ident, binds: Vec<Ident> },
    Value(Expr),
}

#[derive(Clone, Debug)]
pub enum Iter {
    Range { lo: Expr, hi: Expr, inclusive: bool },
    Each(Expr),
}

#[derive(Clone, Debug)]
pub struct Expr {
    pub kind: ExprKind,
    pub span: Span,
}

#[derive(Clone, Debug)]
pub enum ExprKind {
    Int(u64),
    Float(f64),
    Bool(bool),
    Str(Vec<StrPiece>),
    Name(String),
    List(Vec<Expr>),
    ArrayRepeat(Box<Expr>, usize),
    Field(Box<Expr>, Ident),
    Index(Box<Expr>, Box<Expr>),
    /// `method` means it was written `args[0].name(...)`.
    Call { name: Ident, type_args: Vec<Type>, args: Vec<Arg>, method: bool },
    /// `spawn func(args...)`
    Spawn { name: Ident, type_args: Vec<Type>, args: Vec<Arg> },
    /// `value?`
    Try(Box<Expr>),
    Unary(UnOp, Box<Expr>),
    Binary(BinOp, Box<Expr>, Box<Expr>),
    /// `if cond { a } else { b }` where a value is needed.
    If(Box<Expr>, Box<Expr>, Box<Expr>),
}

#[derive(Clone, Debug)]
pub enum StrPiece {
    Lit(String),
    Expr(Expr),
}

#[derive(Clone, Debug)]
pub struct Arg {
    pub name: Option<Ident>,
    pub is_mut: bool,
    pub expr: Expr,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum UnOp {
    Neg,
    Not,
    BitNot,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BinOp {
    Or,
    And,
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    BitOr,
    BitXor,
    BitAnd,
    Shl,
    Shr,
    Add,
    Sub,
    AddWrap,
    SubWrap,
    Mul,
    Div,
    Rem,
    MulWrap,
}

impl BinOp {
    pub const ALL: &'static [(BinOp, &'static str, u8)] = &[
        (BinOp::Or, "or", 1),
        (BinOp::And, "and", 2),
        (BinOp::Eq, "==", 4),
        (BinOp::Ne, "!=", 4),
        (BinOp::Lt, "<", 4),
        (BinOp::Le, "<=", 4),
        (BinOp::Gt, ">", 4),
        (BinOp::Ge, ">=", 4),
        (BinOp::BitOr, "|", 5),
        (BinOp::BitXor, "^", 6),
        (BinOp::BitAnd, "&", 7),
        (BinOp::Shl, "<<", 8),
        (BinOp::Shr, ">>", 8),
        (BinOp::Add, "+", 9),
        (BinOp::Sub, "-", 9),
        (BinOp::AddWrap, "+%", 9),
        (BinOp::SubWrap, "-%", 9),
        (BinOp::Mul, "*", 10),
        (BinOp::Div, "/", 10),
        (BinOp::Rem, "%", 10),
        (BinOp::MulWrap, "*%", 10),
    ];
    pub const NOT_LEVEL: u8 = 3;
    pub const COMPARE_LEVEL: u8 = 4;

    /// The operator and its binding strength.
    pub fn parse(s: &str) -> Option<(BinOp, u8)> {
        Self::ALL.iter().find(|o| o.1 == s).map(|o| (o.0, o.2))
    }
    pub fn text(self) -> &'static str {
        Self::ALL.iter().find(|o| o.0 == self).unwrap().1
    }
    pub fn is_compare(self) -> bool {
        matches!(self, BinOp::Eq | BinOp::Ne | BinOp::Lt | BinOp::Le | BinOp::Gt | BinOp::Ge)
    }
}

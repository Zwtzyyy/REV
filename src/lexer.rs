//! Text to tokens.
//!
//! A line end becomes a token only where it can end a statement: after a token
//! that can finish one, and not inside `( )` or `[ ]`.

use crate::diag::{Diag, Span};

#[derive(Clone, Debug, PartialEq)]
pub enum Tok {
    Int(u64),
    Float(f64),
    Str(Vec<StrPart>),
    Ident(String),
    /// Keywords and punctuation.
    Sym(&'static str),
    Newline,
    Eof,
}

#[derive(Clone, Debug, PartialEq)]
pub enum StrPart {
    Lit(String),
    Expr(Vec<Token>),
}

#[derive(Clone, Debug, PartialEq)]
pub struct Token {
    pub tok: Tok,
    pub span: Span,
}

const KEYWORDS: &[&str] = &[
    "and", "break", "continue", "else", "enum", "extern", "false", "fn", "for", "if", "import", "in", "let", "match",
    "mut", "not", "or", "own", "return", "spawn", "struct", "true", "unsafe", "var", "while",
];
const RESERVED: &[&str] = &[
    "as", "async", "await", "const", "defer", "impl", "pub", "trait", "type",
];
/// Longest first, so that `..=` wins over `..`.
const PUNCT: &[&str] = &[
    "..=", "+%=", "-%=", "*%=", "<<=", ">>=", "..", "->", "==", "!=", "<=", ">=", "<<", ">>", "+%", "-%", "*%", "+=",
    "-=", "*=", "/=", "%=", "&=", "|=", "^=", "(", ")", "[", "]", "{", "}", ",", ":", ".", "=", "<", ">", "+", "-",
    "*", "/", "%", "&", "|", "^", "~", "?",
];
const MAX_STRING_NESTING: usize = 8;

pub struct Lexer<'a> {
    src: &'a str,
    pos: usize,
    depth: usize,
    pub diags: Vec<Diag>,
}

/// Moves tokens to where their file starts among all files.
pub fn shift(toks: &mut [Token], by: usize) {
    for t in toks {
        t.span.lo += by;
        t.span.hi += by;
        if let Tok::Str(parts) = &mut t.tok {
            for p in parts {
                if let StrPart::Expr(inner) = p { shift(inner, by); }
            }
        }
    }
}

pub fn lex(src: &str) -> (Vec<Token>, Vec<Diag>) {
    let mut lx = Lexer { src, pos: 0, depth: 0, diags: vec![] };
    if src.starts_with('\u{feff}') {
        lx.pos = 3;
    }
    let toks = lx.run(false);
    (toks, lx.diags)
}

impl<'a> Lexer<'a> {
    fn peek(&self) -> Option<char> {
        self.src[self.pos..].chars().next()
    }
    fn byte(&self, ahead: usize) -> u8 {
        *self.src.as_bytes().get(self.pos + ahead).unwrap_or(&0)
    }
    fn err(&mut self, lo: usize, msg: impl Into<String>) {
        let hi = self.pos.max(lo);
        self.diags.push(Diag::new("E0001", Span { lo, hi }, msg));
    }

    /// Lexes a whole file, or, when `nested`, one `{...}` part of a string up
    /// to (not including) its closing brace.
    fn run(&mut self, nested: bool) -> Vec<Token> {
        let mut out: Vec<Token> = vec![];
        let mut open: Vec<&'static str> = if nested { vec!["("] } else { vec![] };
        loop {
            let lo = self.pos;
            let Some(c) = self.peek() else { break };
            let tok = match c {
                '\n' if nested => break,
                '\n' => {
                    self.pos += 1;
                    let inside = matches!(open.last(), Some(&"(") | Some(&"["));
                    let ends = match out.last().map(|t| &t.tok) {
                        Some(Tok::Sym(s)) => {
                            matches!(*s, ")" | "]" | "}" | "?" | "return" | "break" | "continue" | "true" | "false")
                        }
                        Some(Tok::Newline) | None => false,
                        _ => true,
                    };
                    if inside || !ends {
                        continue;
                    }
                    Tok::Newline
                }
                ' ' | '\t' | '\r' => {
                    self.pos += 1;
                    continue;
                }
                '#' => {
                    self.pos += self.src[self.pos..].find('\n').unwrap_or(self.src.len() - self.pos);
                    continue;
                }
                '"' => self.string(),
                '0'..='9' => self.number(),
                'a'..='z' | 'A'..='Z' | '_' => {
                    while matches!(self.byte(0), b'a'..=b'z' | b'A'..=b'Z' | b'0'..=b'9' | b'_') {
                        self.pos += 1;
                    }
                    let word = &self.src[lo..self.pos];
                    if let Some(k) = KEYWORDS.iter().find(|k| **k == word) {
                        Tok::Sym(k)
                    } else {
                        if RESERVED.contains(&word) {
                            self.err(lo, format!("`{word}` is reserved for a future version of Rev"));
                        }
                        Tok::Ident(word.to_string())
                    }
                }
                _ => {
                    let Some(p) = PUNCT.iter().find(|p| self.src[lo..].starts_with(**p)) else {
                        self.pos += c.len_utf8();
                        self.err(lo, format!("unexpected character `{c}`"));
                        let help = match c {
                            ';' => "Rev statements end at the end of the line; remove the `;`",
                            '!' => "write `not x` instead of `!x`",
                            '\'' => "strings use double quotes",
                            _ => continue,
                        };
                        self.diags.last_mut().unwrap().help = Some(help.into());
                        continue;
                    };
                    if nested && *p == "}" && open.len() == 1 {
                        break;
                    }
                    self.pos += p.len();
                    match *p {
                        "(" | "[" | "{" => open.push(p),
                        ")" | "]" | "}" => {
                            open.pop();
                        }
                        _ => {}
                    }
                    Tok::Sym(p)
                }
            };
            out.push(Token { tok, span: Span { lo, hi: self.pos } });
        }
        let end = Span { lo: self.pos, hi: self.pos };
        if !nested && !matches!(out.last().map(|t| &t.tok), Some(Tok::Newline) | None) {
            out.push(Token { tok: Tok::Newline, span: end });
        }
        out.push(Token { tok: Tok::Eof, span: end });
        out
    }

    fn number(&mut self) -> Tok {
        let lo = self.pos;
        let radix = match (self.byte(0), self.byte(1)) {
            (b'0', b'x') => 16,
            (b'0', b'b') => 2,
            _ => 10,
        };
        if radix != 10 {
            self.pos += 2;
        }
        let digits = self.pos;
        let mut float = false;
        loop {
            match self.byte(0) {
                b'0'..=b'9' | b'_' => self.pos += 1,
                b'a'..=b'f' | b'A'..=b'F' if radix == 16 => self.pos += 1,
                b'.' if radix == 10 && !float && self.byte(1).is_ascii_digit() => {
                    float = true;
                    self.pos += 1;
                }
                b'e' | b'E'
                    if radix == 10
                        && (self.byte(1).is_ascii_digit()
                            || (matches!(self.byte(1), b'-' | b'+') && self.byte(2).is_ascii_digit())) =>
                {
                    self.pos += 2;
                    while self.byte(0).is_ascii_digit() {
                        self.pos += 1;
                    }
                    float = true;
                    break;
                }
                _ => break,
            }
        }
        let text = self.src[digits..self.pos].replace('_', "");
        if self.byte(0).is_ascii_alphanumeric() || self.byte(0) == b'_' {
            while self.byte(0).is_ascii_alphanumeric() || self.byte(0) == b'_' {
                self.pos += 1;
            }
            self.err(lo, "this is not a valid number");
            return Tok::Int(0);
        }
        if float {
            let v: f64 = text.parse().unwrap_or(f64::INFINITY);
            if v.is_infinite() {
                self.err(lo, "this number is too large for a float");
            }
            return Tok::Float(v);
        }
        match u64::from_str_radix(&text, radix) {
            Ok(v) => Tok::Int(v),
            Err(_) => {
                let why = if text.is_empty() { "this number has no valid digits" } else { "this number is too large" };
                self.err(lo, why);
                Tok::Int(0)
            }
        }
    }

    fn string(&mut self) -> Tok {
        let lo = self.pos;
        self.pos += 1;
        let mut parts = vec![];
        let mut lit = String::new();
        loop {
            let at = self.pos;
            let c = match self.peek() {
                None | Some('\n') => {
                    self.err(lo, "this string is never closed");
                    break;
                }
                Some(c) => c,
            };
            self.pos += c.len_utf8();
            match c {
                '"' => break,
                '\\' => {
                    let e = self.peek().unwrap_or('\n');
                    let v = match e {
                        'n' => '\n',
                        't' => '\t',
                        'r' => '\r',
                        '0' => '\0',
                        '\\' | '"' => e,
                        '\n' => continue,
                        _ => {
                            self.pos += e.len_utf8();
                            self.err(at, format!("unknown escape `\\{e}`"));
                            continue;
                        }
                    };
                    self.pos += 1;
                    lit.push(v);
                }
                '{' | '}' if self.peek() == Some(c) => {
                    self.pos += 1;
                    lit.push(c);
                }
                '}' => {
                    self.err(at, "a lone `}` in a string");
                    self.diags.last_mut().unwrap().help = Some("write `}}` for a literal brace".into());
                }
                '{' => {
                    if self.depth == MAX_STRING_NESTING {
                        self.err(at, "strings are nested too deeply");
                        self.pos = self.src.len();
                        break;
                    }
                    self.depth += 1;
                    let errors = self.diags.len();
                    let toks = self.run(true);
                    self.depth -= 1;
                    if self.peek() != Some('}') {
                        self.diags.truncate(errors);
                        self.err(at, "this `{` in a string is never closed");
                        self.diags.last_mut().unwrap().help = Some("write `{{` for a literal brace".into());
                        break;
                    }
                    self.pos += 1;
                    if !lit.is_empty() {
                        parts.push(StrPart::Lit(std::mem::take(&mut lit)));
                    }
                    parts.push(StrPart::Expr(toks));
                }
                _ => lit.push(c),
            }
        }
        if !lit.is_empty() {
            parts.push(StrPart::Lit(lit));
        }
        Tok::Str(parts)
    }
}

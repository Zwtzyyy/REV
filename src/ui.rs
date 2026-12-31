//! `app` and `view`: layout and animation syntax.
//!
//! This is parsed straight into ordinary statements that call `view_*`
//! runtime functions, so names, types and ownership are checked by the same
//! code as everything else. An `app` is a loop: its body runs again when
//! something happens. The numbers here must match `runtime/view.h`.

use crate::ast::*;
use crate::diag::Span;
use crate::lexer::Tok;
use crate::parser::{Failed, Parser, Res};

/// Where the parser is, as far as elements are concerned.
#[derive(Clone, Copy, Default)]
pub struct Place {
    /// Elements may be written here.
    pub(crate) active: bool,
    in_app: bool,
    in_loop: bool,
    /// Elements open since the innermost loop, and since the function started.
    loop_open: usize,
    fn_open: usize,
    element: &'static str,
}

const ELEMENTS: &[(&str, u64)] = &[
    ("column", 1), ("row", 2), ("stack", 3), ("grid", 4), ("scroll", 5),
    ("text", 6), ("button", 7), ("input", 8), ("canvas", 9), ("space", 10),
    ("image", 11), ("icon", 12), ("slider", 13),
];
const STYLES: &[(&str, u64)] = &[("hover", 1), ("press", 2), ("focus", 3), ("enter", 4), ("loop", 5), ("leave", 6)];
const SHAPES: &[(&str, u64, usize)] = &[("line", 0, 4), ("circle", 1, 3), ("triangle", 2, 6)];
const EVENTS: &[(&str, u64)] = &[("click", 1), ("change", 2), ("submit", 3), ("key", 4),
    ("drag", 6), ("drop", 7), ("right_click", 8), ("double_click", 9)];

#[derive(Clone, Copy, PartialEq)]
enum Kind {
    Num,
    Color,
    Flag,
    Word(&'static [(&'static str, u64)]),
    Text,
}
const ALIGN: &[(&str, u64)] = &[("start", 1), ("center", 2), ("end", 3), ("stretch", 4)];
const JUSTIFY: &[(&str, u64)] = &[("start", 1), ("center", 2), ("end", 3), ("between", 4)];
const FIT: &[(&str, u64)] = &[("cover", 0), ("contain", 1), ("stretch", 2)];
const ART: &[(&str, u64)] = &[("none", 0), ("pixel", 1), ("ascii", 2)];
const EASE: &[(&str, u64)] = &[("linear", 0), ("smooth", 1), ("out", 2), ("spring", 3), ("bounce", 4)];

/// Properties that decide where things go.
const LAYOUT: &[(&str, u64, Kind)] = &[
    ("width", 0, Kind::Num), ("height", 1, Kind::Num), ("grow", 2, Kind::Num), ("gap", 3, Kind::Num),
    ("pad_x", 4, Kind::Num), ("pad_y", 5, Kind::Num), ("pad", 20, Kind::Num), ("max_width", 6, Kind::Num),
    ("columns", 7, Kind::Num), ("lines", 8, Kind::Num), ("size", 9, Kind::Num), ("weight", 10, Kind::Num),
    ("align", 11, Kind::Word(ALIGN)), ("justify", 12, Kind::Word(JUSTIFY)),
    ("animate", 13, Kind::Num), ("delay", 14, Kind::Num), ("ease", 15, Kind::Word(EASE)),
    ("disabled", 16, Kind::Flag), ("live", 17, Kind::Flag),
    ("float", 21, Kind::Flag), ("drag", 22, Kind::Flag), ("spacing", 23, Kind::Num), ("leading", 24, Kind::Num),
    ("italic", 25, Kind::Flag), ("underline", 26, Kind::Flag), ("angle", 27, Kind::Num),
    ("fit", 28, Kind::Word(FIT)), ("art", 29, Kind::Word(ART)), ("cell", 30, Kind::Num),
    // An icon has no columns, so its drawing size shares that slot.
    ("stroke", 31, Kind::Num), ("box", 7, Kind::Num),
    // The same two slots on a slider, and the first on an image.
    ("track", 31, Kind::Num), ("knob", 7, Kind::Num), ("fade", 31, Kind::Num),
    ("font", 0, Kind::Text), ("chars", 1, Kind::Text),
    // What a screen reader says.
    ("label", 2, Kind::Text), ("checked", 99, Kind::Flag),
];
/// Properties that only change how an element is drawn, so any state may set them.
const LOOK: &[(&str, u64, Kind)] = &[
    ("opacity", 32, Kind::Num), ("x", 33, Kind::Num), ("y", 34, Kind::Num), ("scale", 35, Kind::Num),
    ("rotate", 36, Kind::Num), ("radius", 37, Kind::Num), ("border", 38, Kind::Num), ("shadow", 39, Kind::Num),
    ("fill", 40, Kind::Color), ("to", 41, Kind::Color), ("color", 42, Kind::Color),
    ("border_color", 43, Kind::Color), ("shadow_color", 44, Kind::Color),
];
const LOOP: &[(&str, u64, Kind)] = &[("time", 18, Kind::Num), ("back", 19, Kind::Flag), ("ease", 15, Kind::Word(EASE))];

/// These tables as members of a JSON object, for editors.
pub fn words() -> String {
    let quote = |n: &str| format!("\"{n}\"");
    let names = |v: Vec<&str>| v.into_iter().map(quote).collect::<Vec<_>>().join(",");
    let props = |tables: &[&[(&'static str, u64, Kind)]]| tables.iter().copied().flatten().map(|(name, _, kind)| {
        let value = match kind {
            Kind::Num => quote("number"),
            Kind::Color => quote("color"),
            Kind::Flag => quote("flag"),
            Kind::Text => quote("text"),
            Kind::Word(all) => format!("[{}]", names(all.iter().map(|w| w.0).collect())),
        };
        format!("\"{name}\":{value}")
    }).collect::<Vec<_>>().join(",");
    format!(r#""elements":[{}],"states":[{}],"shapes":[{}],"events":[{},"tick"],"properties":{{{}}},"loop":{{{}}}"#,
        names(ELEMENTS.iter().map(|e| e.0).collect()), names(STYLES.iter().map(|e| e.0).collect()),
        names(SHAPES.iter().map(|e| e.0).collect()), names(EVENTS.iter().map(|e| e.0).collect()), props(&[LAYOUT, LOOK]), props(&[LOOP]))
}

fn allowed(element: &str, prop: &str) -> bool {
    match prop {
        _ if element == "style" => true,
        "columns" => element == "grid",
        "size" => matches!(element, "text" | "button" | "input" | "icon"),
        "weight" | "spacing" | "italic" => matches!(element, "text" | "button" | "input"),
        "leading" | "underline" => matches!(element, "text" | "button"),
        "stroke" | "box" => element == "icon",
        "track" | "knob" => element == "slider",
        "fit" | "art" | "cell" | "chars" | "fade" => element == "image",
        "lines" => matches!(element, "text" | "input"),
        "live" => matches!(element, "app" | "canvas"),
        "disabled" => matches!(element, "button" | "input" | "slider"),
        "label" => !matches!(element, "app" | "space"),
        "checked" => !matches!(element, "app" | "space" | "scroll" | "text" | "input" | "slider" | "canvas"),
        "gap" | "justify" => matches!(element, "app" | "column" | "row" | "stack" | "grid" | "scroll" | "button"),
        "align" => !matches!(element, "canvas" | "space" | "input" | "button" | "image" | "icon" | "slider"),
        "grow" | "max_width" | "opacity" | "x" | "y" | "scale" | "rotate" | "float"
        | "shadow" | "shadow_color" | "delay" => element != "app",
        _ => true,
    }
}

fn expr(kind: ExprKind, span: Span) -> Expr {
    Expr { kind, span }
}
fn int(n: u64, span: Span) -> Expr {
    expr(ExprKind::Int(n), span)
}
fn call(name: &str, args: Vec<Expr>, span: Span) -> Expr {
    let args = args.into_iter().map(|expr| Arg { name: None, is_mut: false, expr }).collect();
    expr(ExprKind::Call { name: Ident { name: name.into(), span }, type_args: vec![], args, method: false }, span)
}
fn run(name: &str, args: Vec<Expr>, span: Span) -> Stmt {
    Stmt { kind: StmtKind::Expr(call(name, args, span)), span }
}
fn float(e: Expr) -> Expr {
    let span = e.span;
    call("float", vec![e], span)
}
/// Any printable value as text.
fn text(e: Expr) -> Expr {
    let span = e.span;
    if matches!(e.kind, ExprKind::Str(_)) { e } else { expr(ExprKind::Str(vec![StrPiece::Expr(e)]), span) }
}
fn empty(span: Span) -> Expr {
    expr(ExprKind::Str(vec![]), span)
}
fn group(body: Block, span: Span) -> StmtKind {
    StmtKind::If { cond: expr(ExprKind::Bool(true), span), then: body, els: vec![] }
}
/// Changes the name at each end of `if ... { center } else { none }` to a value.
/// Gives back the first end that is not one of the known names.
fn named(e: &mut Expr, value: &dyn Fn(&str) -> Option<ExprKind>) -> Option<Span> {
    if let ExprKind::If(_, a, b) = &mut e.kind {
        let first = named(a, value);
        let second = named(b, value);
        return first.or(second);
    }
    let ExprKind::Name(n) = &e.kind else { return Some(e.span) };
    let Some(v) = value(n) else { return Some(e.span) };
    e.kind = v;
    None
}
fn names(list: impl Iterator<Item = &'static str>) -> String {
    list.map(|n| format!("`{n}`")).collect::<Vec<_>>().join(", ")
}

impl Parser {
    /// Tells one element from another. Counts from the start of the function, so
    /// that a change above it does not make it a different element.
    fn site(&self, span: Span) -> Expr {
        int(self.home.1 << 30 | (span.lo.saturating_sub(self.home.0) as u64 & 0x3fff_ffff), span)
    }

    /// `view name(params) { ... }` is a function that may hold elements.
    pub(crate) fn view(&mut self) -> Res<Func> {
        let outer = std::mem::replace(&mut self.place, Place { active: true, ..Place::default() });
        let f = self.func();
        self.place = outer;
        let f = f?;
        if let Some(Type::Name(t)) = &f.ret {
            let d = crate::diag::Diag::new("E0002", t.span, "a view shows elements and cannot return a value")
                .help("change a `mut` parameter instead, or use `fn`");
            self.report(d);
            return Err(Failed);
        }
        Ok(f)
    }

    /// `style name(props) { hover(...) }` is a function that dresses the element
    /// it is called in, so styles can be imported and can use any expression.
    pub(crate) fn style_def(&mut self) -> Res<Func> {
        let span = self.span();
        self.bump();
        let mut name = self.ident("a style name")?;
        name.name.insert_str(0, "style_");
        let mut args = vec![];
        if self.is("(") {
            self.args(&mut args)?;
        }
        self.positional(&mut args, 0, "style", "only named properties", span)?;
        let mut body = vec![];
        self.props(args, "style", &[LAYOUT, LOOK], &mut body)?;
        if self.is("{") {
            body.extend(self.body(Place { active: true, element: "style", ..Place::default() })?);
        }
        Ok(Func { is_extern: false, name, type_params: vec![], params: vec![], ret: None, body, end: span })
    }

    pub(crate) fn in_loop(&mut self) -> Res<Block> {
        let outer = self.place;
        self.place.in_loop = true;
        self.place.loop_open = 0;
        let r = self.block();
        self.place = outer;
        r
    }

    /// `for i in rows(count, height: 56) { }` in a `scroll` only makes the rows
    /// that can be seen. The runtime says which, and keeps the space of the others.
    pub(crate) fn rows(&mut self, name: Ident) -> Res<StmtKind> {
        let span = self.span();
        self.bump();
        let mut args = vec![];
        self.args(&mut args)?;
        let what = "how many there are and their height, as in `rows(len(songs), height: 56)`";
        let height = args.iter().position(|a| a.name.as_ref().is_some_and(|n| n.name == "height")).map(|i| args.remove(i).expr);
        let count = self.positional(&mut args, 1, "rows", what, span)?.remove(0).expr;
        let Some(height) = height else { return self.fail("`rows` needs a `height`", what) };
        let mut body = self.in_loop()?;
        body.insert(0, run("view_row", vec![expr(ExprKind::Name(name.name.clone()), name.span)], span));
        let iter = Iter::Range { lo: call("view_rows", vec![count, float(height)], span), hi: call("view_rows_to", vec![], span), inclusive: false };
        Ok(group(vec![
            Stmt { kind: StmtKind::For { name, iter, body }, span },
            run("view_rows_end", vec![], span),
        ], span))
    }

    /// Leaving half way through an element would leave it open.
    pub(crate) fn check_leave(&mut self, word: &str) -> Res<()> {
        let p = self.place;
        if word == "return" && p.in_app {
            return self.fail("`return` cannot leave an `app`", "use `break` outside any loop to close the app");
        }
        let quits = word == "break" && p.in_app && !p.in_loop;
        if word == "continue" && p.in_app && !p.in_loop {
            return self.fail("`continue` cannot skip the rest of an `app`", "put the rest inside an `if`");
        }
        if !quits && (if word == "return" { p.fn_open } else { p.loop_open }) > 0 {
            return self.fail(format!("`{word}` cannot leave an element half way"), "put the rest inside an `if`");
        }
        Ok(())
    }

    /// The statement here, if it belongs to the UI syntax.
    pub(crate) fn ui_stmt(&mut self) -> Option<Res<StmtKind>> {
        let Tok::Ident(name) = self.tok() else { return None };
        let name = name.clone();
        let opens = self.peek_is(1, "(");
        if name == "app" && opens && self.call_has_block() {
            return Some(self.app());
        }
        let known = ELEMENTS.iter().find(|e| e.0 == name);
        if !self.place.active {
            if known.is_some() && opens && self.call_has_block() {
                return Some(self.fail(
                    format!("`{name}` can only be used inside an `app` or a `view`"),
                    "write `view` instead of `fn` for a function that shows elements",
                ));
            }
            return None;
        }
        if self.place.element == "style" && (known.is_some() || name == "on") {
            return Some(self.fail("a `style` only describes a look", "it takes properties and `hover`, `press`, `focus`, `enter`, `leave` or `loop`"));
        }
        if name == "on" && matches!(self.peek(1), Tok::Ident(_)) {
            return Some(self.event());
        }
        // An element with nothing to say may drop its parentheses: `column { ... }`.
        if !opens {
            return known.filter(|_| self.peek_is(1, "{")).map(|e| self.element(e));
        }
        if self.place.element == "canvas" {
            if let Some(s) = SHAPES.iter().find(|s| s.0 == name) {
                return Some(self.shape(s));
            }
        }
        if let Some(s) = STYLES.iter().find(|s| s.0 == name) {
            return Some(self.style(s));
        }
        known.map(|e| self.element(e))
    }

    fn call_has_block(&self) -> bool {
        let (mut j, mut open) = (1, 0);
        loop {
            match self.peek(j) {
                Tok::Eof => return false,
                Tok::Sym("(") => open += 1,
                Tok::Sym(")") if open == 1 => return self.peek_is(j + 1, "{"),
                Tok::Sym(")") => open -= 1,
                _ => {}
            }
            j += 1;
        }
    }

    fn body(&mut self, place: Place) -> Res<Block> {
        let outer = std::mem::replace(&mut self.place, place);
        let r = self.block();
        self.place = outer;
        r
    }

    fn app(&mut self) -> Res<StmtKind> {
        let span = self.span();
        if self.place.in_app || self.place.active {
            return self.fail("an `app` cannot be inside another `app` or a `view`", "");
        }
        self.bump();
        let mut args = vec![];
        self.args(&mut args)?;
        let title = self.positional(&mut args, 1, "app", "a title, as in `app(\"My app\")`", span)?.remove(0);
        let mut size = [int(960, span), int(640, span)];
        let mut frame = true;
        args.retain(|a| match a.name.as_ref().map(|n| n.name.as_str()) {
            Some("frame") if matches!(&a.expr.kind, ExprKind::Name(n) if n == "none") => { frame = false; false }
            Some("width") => { size[0] = a.expr.clone(); false }
            Some("height") => { size[1] = a.expr.clone(); false }
            _ => true,
        });
        let mut inner = vec![];
        self.props(args, "app", &[LAYOUT, LOOK], &mut inner)?;
        inner.extend(self.body(Place { active: true, in_app: true, element: "app", ..Place::default() })?);
        let [w, h] = size;
        let cond = call("view_frame", vec![], span);
        Ok(group(vec![
            run("view_open", vec![text(title.expr), float(w), float(h), expr(ExprKind::Bool(frame), span)], span),
            Stmt { kind: StmtKind::While { cond, body: inner }, span },
            run("view_shut", vec![], span),
        ], span))
    }

    fn element(&mut self, &(name, code): &(&'static str, u64)) -> Res<StmtKind> {
        let span = self.span();
        self.bump();
        let mut args = vec![];
        if self.is("(") {
            self.args(&mut args)?;
        }
        let mut label = empty(span);
        let mut bound = None;
        match name {
            "text" => {
                label = text(self.positional(&mut args, 1, name, "what to show, as in `text(\"Hello\")`", span)?.remove(0).expr)
            }
            "image" => {
                label = text(self.positional(&mut args, 1, name, "a picture, as in `image(\"sky.jpg\")`", span)?.remove(0).expr)
            }
            "icon" => {
                label = text(self.positional(&mut args, 1, name, "an SVG path, as in `icon(\"M4 12h16\")`", span)?.remove(0).expr)
            }
            "button" => {
                if args.first().is_some_and(|a| a.name.is_none()) {
                    label = text(self.positional(&mut args, 1, name, "one label", span)?.remove(0).expr);
                }
            }
            "input" | "slider" => {
                let a = self.positional(&mut args, 1, name, &format!("a variable, as in `{name}(mut value)`"), span)?.remove(0);
                if !a.is_mut {
                    let d = crate::diag::Diag::new("E0002", a.expr.span, format!("`{name}` changes its variable"))
                        .help(format!("write `mut` before it, as in `{name}(mut value)`"));
                    self.report(d);
                    return Err(Failed);
                }
                bound = Some(a.expr);
            }
            _ => {
                self.positional(&mut args, 0, name, "only named properties", span)?;
            }
        }
        let mut take = |want: &str| {
            let i = args.iter().position(|a| a.name.as_ref().is_some_and(|n| n.name == want))?;
            Some(args.remove(i).expr)
        };
        let key = take("key").map_or_else(|| empty(span), text);
        if name == "input" {
            label = take("hint").map_or(label, text);
        }
        let mut range = vec![];
        if name == "slider" {
            range = [("min", 0), ("max", 1), ("step", 0)].map(|(n, or)| float(take(n).unwrap_or_else(|| int(or, span)))).into();
        }
        let mut out = vec![run("view_begin", vec![int(code, span), self.site(span), key, label], span)];
        self.props(args, name, &[LAYOUT, LOOK], &mut out)?;
        if let Some(target) = bound {
            range.insert(0, target.clone());
            let value = call(if name == "input" { "view_input" } else { "view_slide" }, range, target.span);
            out.push(Stmt { kind: StmtKind::Assign { target, op: None, value }, span });
        }
        if self.is("{") {
            let p = self.place;
            out.extend(self.body(Place { loop_open: p.loop_open + 1, fn_open: p.fn_open + 1, element: name, ..p })?);
        }
        out.push(run("view_end", vec![], span));
        Ok(group(out, span))
    }

    fn style(&mut self, &(name, code): &(&'static str, u64)) -> Res<StmtKind> {
        let span = self.span();
        if self.place.element == "app" || self.place.element.is_empty() {
            return self.fail(format!("`{name}` belongs inside an element"), "as in `button(\"Go\") { hover(scale: 1.05) }`");
        }
        self.bump();
        let mut args = vec![];
        self.args(&mut args)?;
        self.positional(&mut args, 0, name, "only named properties", span)?;
        let mut out = vec![run("view_style", vec![int(code, span)], span)];
        let tables: &[_] = if name == "loop" { &[LOOK, LOOP] } else { &[LOOK] };
        self.props(args, name, tables, &mut out)?;
        out.push(run("view_style", vec![int(0, span)], span));
        Ok(group(out, span))
    }

    fn shape(&mut self, &(name, code, count): &(&'static str, u64, usize)) -> Res<StmtKind> {
        let span = self.span();
        self.bump();
        let mut args = vec![];
        self.args(&mut args)?;
        let points = self.positional(&mut args, count, name, &format!("{count} numbers, then `color:`"), span)?;
        let (mut width, mut color) = (int(1, span), None);
        for a in args {
            let n = a.name.unwrap();
            match n.name.as_str() {
                "color" => color = Some(a.expr),
                "width" if name == "line" => width = a.expr,
                _ => return self.unknown(&n, name, if name == "line" { "`color`, `width`" } else { "`color`" }.into()),
            }
        }
        let Some(color) = color else {
            self.report(crate::diag::Diag::new("E0002", span, format!("`{name}` needs a `color:`")));
            return Err(Failed);
        };
        let mut all = vec![int(code, span)];
        all.extend(points.into_iter().map(|a| float(a.expr)));
        while all.len() < 7 {
            all.push(float(int(0, span)));
        }
        all.push(float(width));
        all.push(color);
        Ok(StmtKind::Expr(call("view_draw", all, span)))
    }

    fn event(&mut self) -> Res<StmtKind> {
        let start = self.span();
        self.bump();
        let ev = self.ident("an event")?;
        let element = self.place.element;
        let cond = if ev.name == "tick" {
            self.expect("(", "and milliseconds, as in `on tick(500)`")?;
            let ms = self.expr()?;
            self.expect(")", "after the milliseconds")?;
            call("view_tick", vec![self.site(start), float(ms)], ev.span)
        } else {
            let known = EVENTS.iter().find(|e| e.0 == ev.name);
            let Some(&(name, code)) = known else {
                return self.unknown(&ev, "on", names(EVENTS.iter().map(|e| e.0).chain(["tick"])));
            };
            let fits = match name {
                "click" | "double_click" | "drag" => !matches!(element, "app" | "" | "input" | "slider"),
                "drop" => !matches!(element, "app" | "" | "input"),
                "change" => matches!(element, "input" | "slider"),
                "submit" => element == "input",
                _ => true,
            };
            if !fits {
                let help = match name {
                    "submit" => "put it inside an `input`",
                    "change" => "put it inside an `input` or a `slider`",
                    _ => "put it inside a `button` or another element",
                };
                self.report(crate::diag::Diag::new("E0002", ev.span, format!("`on {name}` does not work here")).help(help));
                return Err(Failed);
            }
            let mut key = empty(ev.span);
            if name == "key" {
                self.expect("(", "and a key name, as in `on key(\"space\")`")?;
                key = self.expr()?;
                self.expect(")", "after the key name")?;
            }
            call("view_event", vec![int(code, ev.span), key], ev.span)
        };
        // Handlers are plain code; elements inside one would only flash up.
        let p = self.place;
        let then = self.body(Place { active: false, ..p })?;
        Ok(StmtKind::If { cond, then, els: vec![] })
    }

    /// Takes the unnamed arguments, which come first.
    fn positional(&mut self, args: &mut Vec<Arg>, want: usize, name: &str, what: &str, span: Span) -> Res<Vec<Arg>> {
        let count = args.iter().take_while(|a| a.name.is_none()).count();
        let late = args[count..].iter().find(|a| a.name.is_none()).map(|a| a.expr.span);
        if count != want || late.is_some() {
            let at = late.or(args.get(want).filter(|_| count > want).map(|a| a.expr.span)).unwrap_or(span);
            self.report(crate::diag::Diag::new("E0002", at, format!("`{name}` takes {what}")));
            return Err(Failed);
        }
        Ok(args.drain(..count).collect())
    }

    fn unknown<T>(&mut self, id: &Ident, place: &str, list: String) -> Res<T> {
        let d = crate::diag::Diag::new("E0002", id.span, format!("`{place}` has no `{}`", id.name))
            .help(format!("it takes {list}"));
        self.report(d);
        Err(Failed)
    }

    fn props(&mut self, args: Vec<Arg>, place: &str, tables: &[&[(&'static str, u64, Kind)]], out: &mut Block) -> Res<()> {
        let layout = tables.len() == 2 && place != "loop";
        let fits = |name: &str| !layout || allowed(place, name);
        let mut seen: Vec<String> = vec![];
        let mut args = args;
        // A style comes first, whatever the order, so the element's own properties win.
        if let Some(i) = args.iter().position(|a| layout && a.name.as_ref().is_some_and(|n| n.name == "style")) {
            let a = args.remove(i);
            let style = match &a.expr.kind {
                ExprKind::Name(s) => Some(format!("style_{s}")),
                // From a package.
                ExprKind::Field(b, s) => if let ExprKind::Name(p) = &b.kind { Some(format!("{p}.style_{}", s.name)) } else { None },
                _ => None,
            };
            let Some(style) = style else {
                self.report(crate::diag::Diag::new("E0002", a.expr.span, "`style` takes the name of a style")
                    .help("define one with `style pill(radius: 20)` outside any function"));
                return Err(Failed);
            };
            out.push(run(&style, vec![], a.expr.span));
        }
        for mut a in args {
            let id = a.name.unwrap();
            let Some(&(name, code, kind)) = tables.iter().flat_map(|t| t.iter()).find(|p| p.0 == id.name && fits(p.0)) else {
                let mut list = names(tables.iter().flat_map(|t| t.iter()).map(|p| p.0).filter(|n| fits(n)));
                if layout {
                    list += if place == "app" { ", `style`, `width`, `height`, `frame`" } else { ", `style`" };
                }
                if layout && !matches!(place, "app" | "style") {
                    list += match place {
                        "input" => ", `key`, `hint`",
                        "slider" => ", `key`, `min`, `max`, `step`",
                        _ => ", `key`",
                    };
                }
                return self.unknown(&id, place, list);
            };
            if a.is_mut || seen.contains(&id.name) {
                let why = if a.is_mut { "is only read, so it takes no `mut`" } else { "is given twice" };
                self.report(crate::diag::Diag::new("E0002", id.span, format!("`{name}` {why}")));
                return Err(Failed);
            }
            seen.push(id.name.clone());
            let span = a.expr.span;
            let code = int(code, id.span);
            out.push(match kind {
                Kind::Num => run("view_num", vec![code, float(a.expr)], span),
                Kind::Color => {
                    // 0x00ffffff is the same number as 0xffffff, so clear needs its own name.
                    named(&mut a.expr, &|n| (n == "none").then(|| ExprKind::Unary(UnOp::Neg, Box::new(int(1, span)))));
                    run("view_color", vec![code, a.expr], span)
                }
                Kind::Text => run("view_word", vec![code, text(a.expr)], span),
                Kind::Flag => run("view_flag", vec![code, a.expr], span),
                Kind::Word(words) => {
                    if let Some(at) = named(&mut a.expr, &|n| words.iter().find(|w| w.0 == n).map(|w| ExprKind::Int(w.1))) {
                        let list = names(words.iter().map(|w| w.0));
                        self.report(crate::diag::Diag::new("E0002", at, format!("`{name}` must be one of {list}")));
                        return Err(Failed);
                    }
                    run("view_num", vec![code, float(a.expr)], span)
                }
            });
        }
        Ok(())
    }
}

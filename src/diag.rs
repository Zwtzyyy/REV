//! Compile errors and how they are shown.

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct Span {
    pub lo: usize,
    pub hi: usize,
}

impl Span {
    pub fn to(self, end: Span) -> Span {
        Span { lo: self.lo, hi: end.hi.max(self.lo) }
    }
}

#[derive(Clone, Debug)]
pub struct Diag {
    pub code: &'static str,
    pub msg: String,
    pub span: Span,
    pub label: String,
    pub notes: Vec<(Span, String)>,
    pub help: Option<String>,
}

impl Diag {
    pub fn new(code: &'static str, span: Span, msg: impl Into<String>) -> Diag {
        Diag { code, msg: msg.into(), span, label: String::new(), notes: vec![], help: None }
    }
    pub fn label(mut self, s: impl Into<String>) -> Diag {
        self.label = s.into();
        self
    }
    pub fn note(mut self, span: Span, s: impl Into<String>) -> Diag {
        self.notes.push((span, s.into()));
        self
    }
    pub fn help(mut self, s: impl Into<String>) -> Diag {
        self.help = Some(s.into());
        self
    }
}

pub struct Source {
    pub name: String,
    pub text: String,
    line_starts: Vec<usize>,
}

impl Source {
    pub fn new(name: String, text: String) -> Source {
        let mut line_starts = vec![0];
        line_starts.extend(text.match_indices('\n').map(|(i, _)| i + 1));
        Source { name, text, line_starts }
    }

    /// 1-based line and column (in characters).
    pub fn pos(&self, at: usize) -> (usize, usize) {
        let line = self.line_starts.partition_point(|&s| s <= at);
        let start = self.line_starts[line - 1];
        (line, self.text[start..at].chars().count() + 1)
    }

    fn line(&self, n: usize) -> &str {
        let start = self.line_starts[n - 1];
        self.text[start..].lines().next().unwrap_or("")
    }

    pub fn json(&self, diagnostics: &[Diag]) -> String {
        fn quote(s: &str) -> String {
            let mut out = String::from("\"");
            for ch in s.chars() {
                match ch {
                    '"' => out.push_str("\\\""),
                    '\\' => out.push_str("\\\\"),
                    c if c < ' ' => out.push_str(&format!("\\u{:04x}", c as u32)),
                    _ => out.push(ch),
                }
            }
            out.push('"');
            out
        }
        let items = diagnostics.iter().map(|d| {
            let location = if self.text.get(d.span.lo..d.span.hi).is_some() {
                let (line, col) = self.pos(d.span.lo);
                format!(r#""line":{line},"column":{col},"start":{},"end":{}"#, d.span.lo, d.span.hi)
            } else {
                String::from(r#""line":null,"column":null,"start":null,"end":null"#)
            };
            format!(r#"{{"code":{},"message":{},"help":{},{location}}}"#,
                quote(d.code), quote(&d.msg), d.help.as_deref().map(quote).unwrap_or_else(|| "null".into()))
        }).collect::<Vec<_>>().join(",");
        format!(r#"{{"file":{},"ok":{},"diagnostics":[{}]}}"#, quote(&self.name), diagnostics.is_empty(), items)
    }

    pub fn render(&self, d: &Diag) -> String {
        let (line, col) = self.pos(d.span.lo);
        let mut marks = vec![(d.span, '^', d.label.as_str())];
        marks.extend(d.notes.iter().map(|(s, m)| (*s, '-', m.as_str())));
        marks.sort_by_key(|m| self.pos(m.0.lo).0);
        let width = marks.iter().map(|m| self.pos(m.0.lo).0.to_string().len()).max().unwrap();
        let pad = " ".repeat(width);
        let mut out = format!("error[{}]: {}\n{pad}--> {}:{line}:{col}\n{pad} |\n", d.code, d.msg, self.name);
        let mut last = 0;
        for (span, ch, text) in marks {
            let (l, c) = self.pos(span.lo);
            let src = self.line(l).replace('\t', " ");
            if l != last {
                out += &format!("{l:>width$} | {src}\n");
                last = l;
            }
            let room = (src.chars().count() + 1).saturating_sub(c).max(1);
            let len = self.text[span.lo..span.hi].chars().count().clamp(1, room);
            let marker = ch.to_string().repeat(len);
            out += format!("{pad} | {}{marker} {text}", " ".repeat(c - 1)).trim_end();
            out.push('\n');
        }
        if let Some(h) = &d.help {
            out += &format!("{pad} = help: {h}\n");
        }
        out
    }
}

/// Finds the closest name, for "did you mean" hints.
pub fn suggest<'a>(name: &str, options: impl Iterator<Item = &'a str>) -> Option<String> {
    options
        .map(|o| (distance(name, o), o))
        .filter(|(d, o)| *d <= (name.len().max(o.len()) / 3).max(1) && *d < name.len())
        .min()
        .map(|(_, o)| format!("did you mean `{o}`?"))
}

fn distance(a: &str, b: &str) -> usize {
    let b: Vec<char> = b.chars().collect();
    let mut row: Vec<usize> = (0..=b.len()).collect();
    for (i, ca) in a.chars().enumerate() {
        let mut diag = row[0];
        row[0] = i + 1;
        for (j, cb) in b.iter().enumerate() {
            let cost = diag + (ca != *cb) as usize;
            diag = row[j + 1];
            row[j + 1] = cost.min(row[j] + 1).min(diag + 1);
        }
    }
    row[b.len()]
}

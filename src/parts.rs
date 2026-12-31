//! Builds a program from small parts, compiling only those that changed.
//!
//! `rev run`, `test` and `inspect` come here; `rev build` compiles everything
//! together for the fastest program. A part is a few functions and exactly the
//! types, helpers and small functions they use. Its compiled form is kept under
//! a name made from its text, so it can never be out of date: other text means
//! another name. If anything here does not work out, the caller builds the
//! ordinary way, so a failure costs time but never a wrong program.

use crate::codegen::{engine_file, Code, HOOK, NO_FILES, OTHER_FILES};
use crate::diag::number;
use std::collections::{HashMap, HashSet};
use std::hash::{Hash, Hasher};
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};

const COMMON: [&str; 8] = ["-std=gnu11", "-w", "-ffp-contract=off", "-fno-math-errno", "-fno-asynchronous-unwind-tables", "-fno-ident",
    "-ffunction-sections", "-fdata-sections"];
/// Functions up to this many bytes of C are copied into every part that calls them,
/// so that they can still be inlined.
const SMALL: usize = 700;
const PART: usize = 16 << 10;
const API: &str = "#define REV_API static __attribute__((unused))\n";

struct Source {
    text: String,
    /// What its name is made from, if not the text.
    key: Option<String>,
    assembly: bool,
    fast: bool,
}

/// A piece of C outside any function body: a type, a declaration or a function.
struct Item {
    text: String,
    uses: HashSet<String>,
}

fn words(text: &str) -> HashSet<String> {
    text.split(|c: char| !(c.is_ascii_alphanumeric() || c == '_'))
        .filter(|w| w.starts_with(|c: char| c.is_ascii_alphabetic() || c == '_')).map(String::from).collect()
}

fn name_of(item: &str) -> Option<String> {
    let word = |s: &str| s.rsplit(|c: char| !(c.is_ascii_alphanumeric() || c == '_')).next().filter(|w| !w.is_empty()).map(String::from);
    if item.starts_with("typedef") {
        return word(item.trim_end().strip_suffix(';')?.trim_end());
    }
    if let Some(rest) = ["struct ", "union ", "enum "].iter().find_map(|k| item.strip_prefix(k)) {
        if rest.split_once('{').is_some_and(|(head, _)| !head.contains('(')) {
            return rest.split([' ', '{']).next().map(String::from);
        }
    }
    let plain = match item.split_once("__attribute__((") {
        Some((a, b)) => format!("{a}{}", b.split_once("))")?.1),
        None => item.to_string(),
    };
    word(plain.split_once('(')?.0.trim_end())
}

/// Cuts generated C into its top-level pieces.
fn items(text: &str) -> Option<Vec<String>> {
    let (mut out, mut now, mut depth, mut skip) = (vec![], String::new(), 0i32, false);
    for line in text.lines() {
        match line.trim() {
            "#ifdef _WIN32" => { skip = false; continue }
            "#else" => { skip = true; continue }
            "#endif" => { skip = false; continue }
            l if l.starts_with('#') => return None,
            "" => continue,
            _ if skip => continue,
            _ => {}
        }
        now += line;
        now.push('\n');
        depth += line.matches('{').count() as i32 - line.matches('}').count() as i32;
        if depth == 0 && line.ends_with([';', '}']) {
            out.push(std::mem::take(&mut now));
        }
    }
    (now.is_empty() && depth == 0).then_some(out)
}

struct Pool {
    items: Vec<Item>,
    by_name: HashMap<String, Vec<usize>>,
}

impl Pool {
    fn add(&mut self, text: String) -> Option<()> {
        self.by_name.entry(name_of(&text)?).or_default().push(self.items.len());
        self.items.push(Item { uses: words(&text), text });
        Some(())
    }

    /// Everything that `text` needs, in the order it was added, then `text`.
    fn complete(&self, text: &str) -> String {
        let mut left: Vec<String> = words(text).into_iter().collect();
        let (mut seen, mut take) = (HashSet::new(), vec![]);
        while let Some(w) = left.pop() {
            if !seen.insert(w.clone()) { continue; }
            for &i in self.by_name.get(&w).into_iter().flatten() {
                take.push(i);
                left.extend(self.items[i].uses.iter().filter(|u| !seen.contains(*u)).cloned());
            }
        }
        take.sort();
        let mut lines: Vec<_> = seen.iter().filter(|w| w.starts_with("rl_")).collect();
        lines.sort();
        let mut out: String = lines.iter().map(|l| format!("extern const int {l};\n")).collect();
        out.extend(take.iter().map(|&i| self.items[i].text.as_str()));
        out + text
    }
}

fn plan(code: &Code, inspect: bool, files: &str, files_key: String) -> Option<Vec<Source>> {
    if code.defs.contains("#define REV_WEBVIEW\n") { return None; }
    let c = |text: String| Source { text, key: None, assembly: false, fast: false };
    let (head, tail) = code.runtime.split_once(API)?;
    let hooked = head.replace("/* REV_PANIC_HOOK */", HOOK);
    let mut out = vec![];

    let mut flags = String::new();
    if inspect { flags += "#define REV_INSPECT\n"; }
    for l in code.defs.lines().filter(|l| ["#define REV_VIEW", "#define COBJMACROS", "#define REV_TYPES", "#define REV_LIVE"].contains(l)) {
        if !flags.lines().any(|f| f == l) { flags += &format!("{l}\n"); }
    }
    if !code.view.is_empty() {
        out.push(Source { fast: true, ..c(engine_file(&flags, &code.view.replace("/* REV_BUNDLES */", OTHER_FILES))) });
        let table = files.replace("static const rvw_file", "const rvw_file");
        out.push(Source { key: Some(files_key), ..c(format!("typedef struct {{ const char *name; const unsigned char *data, *end; }} rvw_file;\n{table}")) });
    }
    // The runtime's own functions, as one part that hardly ever changes.
    let com = !code.images.is_empty();
    let defs: String = code.defs.lines().filter(|l| !matches!(*l, "#define REV_VIEW" | "#define REV_TYPES" | "#define REV_LIVE") && (com || *l != "#define COBJMACROS"))
        .map(|l| format!("{l}\n")).collect();
    // `rev inspect` gives music the simulated time of the app.
    let time = if code.defs.contains("#define REV_SOUND_APP\n") { "double rev_app_time(int line, int col);\n" } else { "" };
    out.push(Source { fast: true, ..c(format!(
        "{defs}{hooked}#undef REV_FN\n#define REV_FN\n#define REV_API\n{tail}\n{time}{}\n{}\n{NO_FILES}\
         void rev_base_start(int argc, char **argv) {{ rev_start(argc, argv); }}\nint rev_base_finish(void) {{ return rev_finish(); }}\n\
         int rev_base_failed(rev_str why) {{ return rev_failed(why); }}\n", code.images, code.compute)) });

    let small: HashSet<&str> = code.bodies.iter()
        .filter(|(name, _, text)| text.len() <= SMALL && *name != code.main && !words(text.split_once('{').map_or("", |b| b.1)).contains(name))
        .map(|b| b.0.as_str()).collect();
    let mut pool = Pool { items: vec![], by_name: HashMap::new() };
    for l in tail.lines().chain(code.images.lines()).chain(code.compute.lines()).chain(code.view.lines()) {
        if let Some((head, _)) = l.strip_prefix("REV_API ").or_else(|| l.strip_prefix("REV_FN ")).and_then(|l| l.split_once(") {")) {
            // Of two versions, the first is the one for Windows.
            let text = format!("{head});\n");
            if !pool.by_name.contains_key(&name_of(&text)?) { pool.add(text)?; }
        }
    }
    for i in items(&code.types)? { pool.add(i)?; }
    for i in items(&code.heads)? {
        let own = small.contains(name_of(&i)?.as_str());
        pool.add(if own { i } else { i.strip_prefix("REV_FN ").unwrap_or(&i).to_string() })?;
    }
    for i in items(&code.spawn)? { pool.add(i)?; }
    for (_, _, text) in code.bodies.iter().filter(|b| small.contains(b.0.as_str())) { pool.add(text.clone())?; }

    // Where a part ends depends on names, so adding a function moves no others.
    let mut now = String::new();
    let mut parts = vec![];
    for (name, _, text) in code.bodies.iter().filter(|b| !small.contains(b.0.as_str())) {
        now += text.strip_prefix("REV_FN ")?;
        if now.len() > PART || number(name.as_bytes()) >> 7 & 3 == 0 { parts.push(std::mem::take(&mut now)); }
    }
    if !now.is_empty() { parts.push(now); }
    out.extend(parts.iter().map(|p| c(format!("{hooked}{NO_FILES}{}", pool.complete(p)))));

    // Lines are data of their own, as they change with every edit above a function.
    let lines: String = code.bodies.iter().map(|(name, line, _)| format!(".globl rl_{name}\n.balign 4\nrl_{name}: .long {line}\n")).collect();
    out.push(Source { assembly: true, ..c(format!(".section {READ_ONLY}\n{lines}")) });
    let start = pool.complete(&format!(
        "void rev_base_start(int argc, char **argv);\nint rev_base_finish(void);\nint rev_base_failed(rev_str why);\n\
         __attribute__((cold, noreturn)) void rev_app_panic(const char *msg, int line, int col) {{ rev_panic(msg, line, col); }}\n\
         int main(int argc, char **argv) {{\n    rev_base_start(argc, argv);\n    {}\n    return rev_base_finish();\n}}\n",
        code.start.replace("rev_failed(", "rev_base_failed(")));
    out.push(c(format!("{head}static const char *const rev_files[] = {{{}}};\n{start}", code.files)));
    Some(out)
}

fn hash(parts: &[&[u8]]) -> String {
    let one = |salt: u8| {
        let mut h = std::hash::DefaultHasher::new();
        (salt, parts).hash(&mut h);
        h.finish()
    };
    format!("{:016x}{:016x}", one(0), one(1))
}

/// The commands that GCC would run, so that they can be started without it.
struct Tools {
    id: String,
    fast: Vec<String>,
    quick: Vec<String>,
    assemble: Vec<String>,
    link: Vec<String>,
}

fn find(cc: &str) -> Option<PathBuf> {
    let name = if Path::new(cc).extension().is_some() { cc.to_string() } else { format!("{cc}{}", std::env::consts::EXE_SUFFIX) };
    if Path::new(&name).components().count() > 1 { return Path::new(&name).is_file().then(|| name.into()); }
    std::env::split_paths(&std::env::var_os("PATH")?).map(|d| d.join(&name)).find(|p| p.is_file())
}

/// The part of a program that holds data nobody may change.
pub const READ_ONLY: &str = if cfg!(windows) { ".rdata,\"dr\"" } else { ".rodata,\"a\"" };

/// Reads one command as `gcc -###` prints it.
fn arguments(line: &str) -> Vec<String> {
    let (mut out, mut now, mut quoted, mut any) = (vec![], String::new(), false, false);
    let mut chars = line.trim().chars();
    while let Some(c) = chars.next() {
        match c {
            '"' => { quoted = !quoted; any = true; }
            '\\' if quoted => now.extend(chars.next()),
            ' ' if !quoted => if any || !now.is_empty() { out.push(std::mem::take(&mut now)); any = false; },
            _ => now.push(c),
        }
    }
    if any || !now.is_empty() { out.push(now); }
    out
}

impl Tools {
    fn load(cc: &str, ours: bool, link: &[String], cache: &Path) -> Option<Tools> {
        let gcc = find(cc)?;
        let info = std::fs::metadata(&gcc).ok()?;
        // The settings that GCC itself reads, and our own.
        let set = ["CPATH", "C_INCLUDE_PATH", "LIBRARY_PATH", "GCC_EXEC_PREFIX", "COMPILER_PATH"].map(|v| format!("{:?}", std::env::var_os(v)));
        let with = format!("{COMMON:?} {link:?} {set:?} {}", env!("CARGO_PKG_VERSION"));
        let place = format!("{} {:?}", gcc.display(), info.modified().ok()?);
        // The GCC that comes with Rev is the same on every computer, and so are
        // the parts that were compiled ahead with it.
        let id = hash(&[&info.len().to_le_bytes(), with.as_bytes(), if ours { b"ours" } else { place.as_bytes() }]);
        let file = cache.join(format!("gcc-{}.txt", hash(&[id.as_bytes(), place.as_bytes()])));
        let read = |text: &str| {
            let mut l = text.lines().map(|l| l.split('\t').map(String::from).collect::<Vec<_>>());
            let t = Tools { id: id.clone(), fast: l.next()?, quick: l.next()?, assemble: l.next()?, link: l.next()? };
            [&t.fast, &t.quick, &t.assemble, &t.link].iter().all(|c| Path::new(&c[0]).is_file()).then_some(t)
        };
        if let Some(t) = std::fs::read_to_string(&file).ok().and_then(|t| read(&t)) { return Some(t); }
        let dir = cache.join(format!("ask{}", std::process::id()));
        std::fs::create_dir_all(&dir).ok()?;
        for f in ["IN.c", "IN.s", "IN.o"] { std::fs::write(dir.join(f), "").ok()?; }
        let ask = |args: &[&str], tool: &str| {
            let o = Command::new(&gcc).current_dir(&dir).arg("-###").args(args).output().ok()?;
            let text = String::from_utf8(o.stderr).ok()?;
            let found = text.lines().filter(|l| l.starts_with(' ')).map(arguments)
                .find(|a| Path::new(&a[0]).file_stem().is_some_and(|s| s == tool))?;
            Some(found)
        };
        let compile = |level: &str| ask(&[&COMMON[..], &[level, "-S", "IN.c", "-o", "OUT.s"]].concat(), "cc1");
        let made = (|| {
            let extra: Vec<&str> = link.iter().map(String::as_str).collect();
            let mut linking = ask(&[&["IN.o", "-o", "OUT.exe", "-s", "-Wl,--gc-sections", if cfg!(windows) { "-static" } else { "-pthread" }], &extra[..]].concat(), "collect2")?;
            let ld = Command::new(&gcc).arg("-print-prog-name=ld").output().ok()?;
            linking[0] = String::from_utf8(ld.stdout).ok()?.trim().to_string();
            // Only needed for link-time optimisation.
            if let Some(i) = linking.iter().position(|a| a == "-plugin") { linking.drain(i..i + 2); }
            linking.retain(|a| !a.starts_with("-plugin-opt"));
            Some([compile("-O3")?, compile("-O2")?, ask(&["-c", "IN.s", "-o", "OUT.o"], "as")?, linking])
        })();
        let _ = std::fs::remove_dir_all(&dir);
        let mut made = made?;
        for c in &mut made {
            let tool = PathBuf::from(&c[0]);
            if !tool.is_file() { c[0] = find(&c[0])?.to_string_lossy().into_owned(); }
        }
        let text = made.iter().map(|c| c.join("\t")).collect::<Vec<_>>().join("\n");
        let _ = std::fs::write(&file, &text);
        read(&text)
    }
}

fn run(command: &[String], from: &[(&str, &str)]) -> bool {
    let args = command[1..].iter().map(|a| from.iter().find(|f| f.0 == a).map_or(a.as_str(), |f| f.1));
    match Command::new(&command[0]).args(args).output() {
        Ok(o) if o.status.success() => true,
        Ok(o) => {
            if std::env::var_os("REV_PARTS").is_some() { eprintln!("{}", String::from_utf8_lossy(&o.stderr)); }
            false
        }
        Err(_) => false,
    }
}

fn compile(tools: &Tools, s: &Source, object: &Path) -> bool {
    let mine = |ext: &str| object.with_extension(format!("{}.{ext}", std::process::id())).to_string_lossy().into_owned();
    let (c, asm, o) = (mine("c"), mine("s"), mine("o"));
    let ok = if s.assembly { std::fs::write(&asm, &s.text).is_ok() } else {
        std::fs::write(&c, &s.text).is_ok() && run(if s.fast { &tools.fast } else { &tools.quick }, &[("IN.c", &c), ("OUT.s", &asm)])
    } && run(&tools.assemble, &[("IN.s", &asm), ("OUT.o", &o)]) && (std::fs::rename(&o, object).is_ok() || object.is_file());
    for f in [c, asm, o] { let _ = std::fs::remove_file(f); }
    ok
}

/// Deletes what was not used for longest. Leaves what was used in the last ten
/// minutes, as another Rev may be about to start it.
fn prune(dir: &Path, keep: usize) {
    let mut all: Vec<_> = std::fs::read_dir(dir).into_iter().flatten().flatten()
        .filter_map(|e| Some((e.metadata().ok()?.modified().ok()?, e.path()))).collect();
    if all.len() > keep {
        all.sort();
        for (_, p) in &all[..all.len() - keep] {
            // Looks again, because it may have been used since the list was made.
            let used = std::fs::metadata(p).and_then(|m| m.modified()).ok().and_then(|t| t.elapsed().ok());
            if used.is_some_and(|t| t.as_secs() > 600) { let _ = std::fs::remove_file(p); }
        }
    }
}

fn touch(p: &Path) {
    let _ = std::fs::File::options().write(true).open(p).and_then(|f| f.set_modified(std::time::SystemTime::now()));
}

/// Gives the program, ready to run, or `None` to build it the ordinary way.
/// `ready` is a folder of parts that came with Rev. `files` makes the C table of
/// bundled files, whose content `files_key` names.
#[allow(clippy::too_many_arguments)]
pub fn build(cc: &str, ready: Option<&Path>, code: &Code, inspect: bool, link: &[String], own_libs: bool, cache: &Path,
    files_key: impl Fn() -> Option<String>, files: impl FnOnce() -> Option<String>) -> Option<PathBuf> {
    // Says what was compiled and how long each step took.
    let report = std::env::var_os("REV_PARTS").is_some();
    let clock = std::time::Instant::now();
    let say = |what: &str| if report { eprintln!("parts: {what} ({} ms)", clock.elapsed().as_millis()) };
    let (parts, apps) = (cache.join("parts"), cache.join("apps"));
    std::fs::create_dir_all(&parts).ok()?;
    std::fs::create_dir_all(&apps).ok()?;
    let tools = Tools::load(cc, ready.is_some(), link, cache)?;
    let key = files_key()?;
    let sources = {
        let mut s = plan(code, inspect, "", key.clone())?;
        let named = |s: &Source| {
            let name = hash(&[tools.id.as_bytes(), &[s.fast as u8], s.key.as_ref().unwrap_or(&s.text).as_bytes()]) + ".o";
            ready.map(|r| r.join("parts").join(&name)).filter(|p| p.is_file()).unwrap_or_else(|| parts.join(name))
        };
        let missing = s.iter().any(|s| s.key.is_some() && !named(s).is_file());
        // Unpacking fonts takes a while, so only do it when it is needed.
        if missing {
            let table = files()?.replace("static const rvw_file", "const rvw_file");
            s.iter_mut().filter(|s| s.key.is_some()).for_each(|s| s.text += &table);
        }
        s.into_iter().map(|s| (named(&s), s)).collect::<Vec<_>>()
    };
    let objects: Vec<String> = sources.iter().map(|s| s.0.to_string_lossy().replace('\\', "/")).collect();
    let app = apps.join(hash(&[objects.join("\n").as_bytes(), tools.id.as_bytes()]) + std::env::consts::EXE_SUFFIX);
    // A library of the user's own may have changed, so always link those again.
    if !own_libs && app.is_file() {
        touch(&app);
        // Another Rev may have deleted it just before that.
        if app.is_file() {
            say("nothing changed");
            return Some(app);
        }
    }
    let todo: Vec<_> = sources.iter().filter(|s| !s.0.is_file()).collect();
    let (next, ok) = (AtomicUsize::new(0), AtomicBool::new(true));
    let workers = std::thread::available_parallelism().map_or(2, |n| n.get().saturating_sub(1).max(1)).min(todo.len());
    std::thread::scope(|scope| for _ in 0..workers {
        scope.spawn(|| while let Some((object, s)) = todo.get(next.fetch_add(1, Ordering::Relaxed)) {
            if !compile(&tools, s, object) { ok.store(false, Ordering::Relaxed); }
        });
    });
    if !ok.into_inner() { return None; }
    say(&format!("{} of {} compiled", todo.len(), sources.len()));
    if todo.iter().any(|s| s.1.key.is_some()) && files_key().as_ref() != Some(&key) {
        // A bundled file changed while it was being read.
        for s in todo.iter().filter(|s| s.1.key.is_some()) { let _ = std::fs::remove_file(&s.0); }
        return None;
    }
    let (list, exe) = (app.with_extension(format!("{}.txt", std::process::id())), app.with_extension(format!("{}.exe", std::process::id())));
    std::fs::write(&list, objects.iter().map(|o| format!("\"{o}\"\n")).collect::<String>()).ok()?;
    let linked = run(&tools.link, &[("IN.o", &format!("@{}", list.to_string_lossy().replace('\\', "/"))), ("OUT.exe", &exe.to_string_lossy())]);
    let _ = std::fs::remove_file(&list);
    say("linked");
    if !linked {
        // Perhaps one of them was damaged on disk.
        for s in &sources { let _ = std::fs::remove_file(&s.0); }
        return None;
    }
    if std::fs::rename(&exe, &app).is_err() {
        // Another copy of it is running.
        let _ = std::fs::remove_file(&exe);
        if !app.is_file() { return None; }
    }
    for s in &sources { touch(&s.0); }
    prune(&parts, 600);
    prune(&apps, 40);
    say("ready");
    Some(app)
}

/// A name for the content of bundled files.
pub fn files_key(list: &[(String, PathBuf)]) -> Option<String> {
    let mut out = String::from("files");
    for (name, path) in list {
        out += &format!("\n{name} {}", hash(&[&std::fs::read(path).ok()?]));
    }
    Some(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_and_items() {
        let text = "typedef struct A A;\nstruct A {\n    int64_t x;\n};\nREV_FN void drop_A(A *v);\nstatic __attribute__((cold, noinline, unused)) void grow_A(A *v) {\n    if (v) { }\n}\n\
                    #ifdef _WIN32\nstatic unsigned long __stdcall go(void *p) {\n#else\nstatic void *go(void *p) {\n#endif\n    return 0;\n}\ntypedef struct { int64_t a0; } args_1;\n";
        let names: Vec<_> = items(text).unwrap().iter().map(|i| name_of(i).unwrap()).collect();
        assert_eq!(names, ["A", "A", "drop_A", "grow_A", "go", "args_1"]);
    }

    #[test]
    fn commands_are_read_back() {
        assert_eq!(arguments(r#" "C:\\a b\\cc1.exe" -quiet "" -o "x \"y\".s""#), ["C:\\a b\\cc1.exe", "-quiet", "", "-o", "x \"y\".s"]);
    }
}

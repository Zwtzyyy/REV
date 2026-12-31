//! Runs every program under tests/. See docs/ARCHITECTURE.md for the format.

use std::path::{Path, PathBuf};
use std::io::Write;
use std::process::{Command, Output, Stdio};
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;

fn files(dir: &str) -> Vec<PathBuf> {
    let root = Path::new(env!("CARGO_MANIFEST_DIR")).join("tests").join(dir);
    let mut v: Vec<PathBuf> = std::fs::read_dir(root).unwrap().map(|f| f.unwrap().path()).collect();
    v.retain(|p| p.extension().is_some_and(|e| e == "rev"));
    v.sort();
    assert!(!v.is_empty(), "no tests in {dir}");
    v
}

/// Runs `rev` in a fresh empty folder, so tests may write files.
fn rev(args: &[&str], file: &Path, input: &str) -> Output {
    static NEXT: AtomicUsize = AtomicUsize::new(0);
    // It listens on a fixed port, and several tests run it.
    static PORT: Mutex<()> = Mutex::new(());
    let _turn = file.ends_with("net_and_json.rev").then(|| PORT.lock().unwrap_or_else(|e| e.into_inner()));
    let n = NEXT.fetch_add(1, Ordering::Relaxed);
    let dir = std::env::temp_dir().join(format!("rev-test-{}-{n}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let mut child = Command::new(env!("CARGO_BIN_EXE_rev"))
        .args(args)
        .arg(file)
        .env("REV_PARTS", "1")
        .current_dir(&dir)
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .unwrap();
    // Programs that never read their input may already be gone.
    let _ = child.stdin.take().unwrap().write_all(input.as_bytes());
    let out = child.wait_with_output().unwrap();
    let _ = std::fs::remove_dir_all(&dir);
    out
}

/// The text after each `# key: ` marker, wherever it appears on a line.
fn marks(text: &str, key: &str) -> Vec<String> {
    let key = format!("# {key}:");
    text.lines()
        .filter_map(|l| l.split_once(&key))
        .map(|(_, v)| v.strip_prefix(' ').unwrap_or(v).to_string())
        .collect()
}

fn each(dir: &str, test: impl Fn(&Path, &str) -> Result<(), String> + Sync) {
    let failed: Vec<String> = std::thread::scope(|s| {
        let all: Vec<_> = files(dir)
            .into_iter()
            .map(|p| {
                let test = &test;
                s.spawn(move || {
                    let text = std::fs::read_to_string(&p).unwrap().replace('\r', "");
                    test(&p, &text).err().map(|e| format!("--- {}\n{e}", p.display()))
                })
            })
            .collect();
        all.into_iter().filter_map(|t| t.join().unwrap()).collect()
    });
    assert!(failed.is_empty(), "\n{}", failed.join("\n"));
}

#[test]
fn programs_print_what_they_should() {
    each("run", |p, text| {
        let want: String = marks(text, "expect").iter().map(|l| format!("{l}\n")).collect();
        let o = rev(&["run", "--checked"], p, &marks(text, "input").iter().map(|l| format!("{l}\n")).collect::<String>());
        let (got, err) = (String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr));
        if o.status.code() != Some(0) || got != want {
            return Err(format!("exit {:?}\nwanted:\n{want}\ngot:\n{got}\n{err}", o.status.code()));
        }
        Ok(())
    });
}

/// The same programs built from parts, as `rev run` does. Each one must really
/// have been built that way.
#[cfg(windows)]
#[test]
fn programs_work_built_from_parts() {
    each("run", |p, text| {
        let want: String = marks(text, "expect").iter().map(|l| format!("{l}\n")).collect();
        let o = rev(&["run"], p, &marks(text, "input").iter().map(|l| format!("{l}\n")).collect::<String>());
        let (got, err) = (String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr));
        if o.status.code() != Some(0) || got != want || !err.contains("parts: ready") && !err.contains("parts: nothing changed") {
            return Err(format!("exit {:?}\nwanted:\n{want}\ngot:\n{got}\n{err}", o.status.code()));
        }
        Ok(())
    });
    each("panic", |p, text| {
        let want = marks(text, "panic").concat();
        let line = text.lines().position(|l| l.contains("# panic:")).unwrap() + 1;
        let o = rev(&["run"], p, "");
        let err = String::from_utf8_lossy(&o.stderr).to_string();
        let at = format!("{}:{line}:", p.file_name().unwrap().to_str().unwrap());
        if o.status.code() != Some(101) || !err.contains(&format!("panic: {want}\n")) || !err.contains(&at) || !err.contains("parts: ") {
            return Err(format!("exit {:?}, wanted `{want}` at line {line}\n{err}", o.status.code()));
        }
        Ok(())
    });
}

/// Debug builds leave out optimisations and mark every line, but must do the same.
#[test]
fn programs_work_in_a_debug_build() {
    each("run", |p, text| {
        let want: String = marks(text, "expect").iter().map(|l| format!("{l}\n")).collect();
        let o = rev(&["run", "--debug"], p, &marks(text, "input").iter().map(|l| format!("{l}\n")).collect::<String>());
        let (got, err) = (String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr));
        if o.status.code() != Some(0) || got != want {
            return Err(format!("exit {:?}\nwanted:\n{want}\ngot:\n{got}\n{err}", o.status.code()));
        }
        Ok(())
    });
}

/// Each `# panic:` file holds one `main` and stops with that message and line.
#[test]
fn bad_operations_panic() {
    each("panic", |p, text| {
        let want = marks(text, "panic").concat();
        let line = text.lines().position(|l| l.contains("# panic:")).unwrap() + 1;
        let o = rev(&["run", "--checked"], p, "");
        let err = String::from_utf8_lossy(&o.stderr).to_string();
        let at = format!("{}:{line}:", p.file_name().unwrap().to_str().unwrap());
        if o.status.code() != Some(101) || !err.contains(&format!("panic: {want}\n")) || !err.contains(&at) {
            return Err(format!("exit {:?}, wanted `{want}` at line {line}\n{err}", o.status.code()));
        }
        Ok(())
    });
}

/// `# error: CODE` sits on the line where the error must point.
#[test]
fn bad_programs_are_rejected() {
    each("fail", |p, text| {
        let mut want: Vec<String> = vec![];
        for (i, l) in text.lines().enumerate() {
            let codes = marks(l, "error").concat();
            want.extend(codes.split_whitespace().map(|c| format!("{c} @ {}", i + 1)));
        }
        let o = rev(&["check"], p, "");
        let err = String::from_utf8_lossy(&o.stderr).replace('\r', "");
        let mut got = vec![];
        let mut code = "";
        for l in err.lines() {
            if let Some(r) = l.strip_prefix("error[") {
                code = r.split(']').next().unwrap();
            } else if l.trim_start().starts_with("--> ") {
                got.push(format!("{code} @ {}", l.rsplit(':').nth(1).unwrap()));
            }
        }
        if o.status.code() != Some(1) || got != want {
            return Err(format!("exit {:?}\nwanted {want:?}\ngot    {got:?}\n{err}", o.status.code()));
        }
        Ok(())
    });
}

//! `rev run --live`: builds again whenever a file is saved and swaps the new
//! program in. The programs pass on their variables themselves; see runtime/live.h.
//! An edit that does not compile, or that stops at once, leaves the old one open.

use crate::diag::Source;
use std::path::{Path, PathBuf};
use std::process::{Child, Command};
use std::time::{Duration, Instant, SystemTime};

struct Built {
    exe: PathBuf,
    window: bool,
}

/// Also lists the files that were read, even if there are mistakes in them.
fn build(file: &str, libs: &[String], files: &mut Vec<PathBuf>) -> Option<Built> {
    let text = std::fs::read_to_string(file).map_err(|e| eprintln!("rev: cannot read {file}: {e}")).ok()?;
    let mut src = Source::new(file.replace('\\', "/"), text);
    let mut bundles = vec![];
    let prog = crate::analyse(&mut src, false, &mut bundles);
    let read = src.file_names().map(PathBuf::from).chain(bundles.iter().map(|b| b.1.clone()));
    let read: Vec<PathBuf> = read.collect();
    // After a mistake the list can end early, so the files known before stay in it.
    if prog.is_ok() { files.clear(); }
    files.extend(read);
    files.sort();
    files.dedup();
    let prog = prog.map_err(|d| crate::report(&src, d)).ok()?;
    let proof = crate::prove::prove(&prog);
    let made = crate::quick(&prog, &src, &proof, &mut bundles, libs, false, true);
    if made.is_none() { eprintln!("rev: this could not be built in parts, which `--live` needs; `rev run` may say why"); }
    made.map(|(exe, window)| Built { exe, window })
}

fn times(files: &[PathBuf]) -> Vec<Option<SystemTime>> {
    files.iter().map(|f| std::fs::metadata(f).and_then(|m| m.modified()).ok()).collect()
}

fn stop(mut c: Child) {
    let _ = c.kill();
    let _ = c.wait();
}

/// Waits until the new program shows its window. False if it ended or never did.
fn shown(c: &mut Child, note: &Path) -> bool {
    let id = c.id().to_string();
    let from = Instant::now();
    while from.elapsed() < Duration::from_secs(15) {
        if std::fs::read_to_string(note).is_ok_and(|t| t.split(' ').nth(1) == Some(&id)) { return true; }
        if !matches!(c.try_wait(), Ok(None)) { return false; }
        std::thread::sleep(Duration::from_millis(10));
    }
    false
}

pub fn run(file: &str, args: &[String], libs: &[String]) -> i32 {
    let dir = std::env::temp_dir().join(format!("rev-live-{}", std::process::id()));
    if let Err(e) = std::fs::create_dir_all(&dir) { return crate::fail(format!("cannot create {}: {e}", dir.display())); }
    let code = watch(file, args, libs, &dir);
    let _ = std::fs::remove_dir_all(&dir);
    code
}

fn watch(file: &str, args: &[String], libs: &[String], dir: &Path) -> i32 {
    let note = dir.join("window");
    let mut files = vec![PathBuf::from(file)];
    let mut seen = times(&files);
    let mut now: Option<Child> = None;
    let mut running = PathBuf::new();
    let (mut due, mut window) = (true, true);
    loop {
        if due {
            due = false;
            let clock = Instant::now();
            let before = seen.clone();
            let made = build(file, libs, &mut files);
            // Only compiles, so that a packed REV can bring those parts along.
            if std::env::var("REV_PARTS").is_ok_and(|v| v == "only") { return made.is_none() as i32; }
            // A file saved during the build counts as a new change.
            let after = times(&files);
            if before.len() == after.len() && before != after { due = true; }
            seen = after;
            if let Some(b) = made.filter(|b| now.is_none() || b.exe != running) {
                if !b.window || now.is_none() {
                    if let Some(c) = now.take() { stop(c); }
                    let _ = std::fs::remove_file(&note);
                }
                let mut next = match Command::new(&b.exe).args(args).env("REV_LIVE", dir).spawn() {
                    Ok(c) => c,
                    Err(e) => { eprintln!("rev: cannot start the program: {e}"); continue; }
                };
                if let Some(mut old) = now.take() {
                    if shown(&mut next, &note) {
                        // It was told to stop. One that is stuck does not hear that.
                        let from = Instant::now();
                        while matches!(old.try_wait(), Ok(None)) && from.elapsed() < Duration::from_secs(1) { std::thread::sleep(Duration::from_millis(5)); }
                        stop(old);
                        eprintln!("rev: updated in {:.2} s", clock.elapsed().as_secs_f64());
                    } else {
                        eprintln!("rev: the new version did not open a window, so the old one stays");
                        stop(next);
                        now = Some(old);
                        continue;
                    }
                }
                running = b.exe;
                window = b.window;
                now = Some(next);
            } else if now.is_some() && !due {
                eprintln!("rev: the open app stays as it is");
            }
        }
        if let Some(c) = &mut now {
            match c.try_wait() {
                Ok(None) => {}
                Ok(Some(s)) if !s.success() => {
                    eprintln!("rev: the program stopped with {}. Save a change to start it again.", s.code().unwrap_or(101));
                    now = None;
                }
                _ if window => return 0,
                _ => {
                    eprintln!("rev: finished. Save a change to run it again, or press Ctrl+C.");
                    now = None;
                }
            }
        }
        std::thread::sleep(Duration::from_millis(60));
        let mut look = times(&files);
        if look != seen {
            // Editors write in steps, so wait until it is quiet.
            loop {
                std::thread::sleep(Duration::from_millis(40));
                let again = times(&files);
                if again == look { break; }
                look = again;
            }
            seen = look;
            due = true;
        }
    }
}

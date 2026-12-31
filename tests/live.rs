//! `rev run --live` with real windows, and what it carries over with `rev inspect`.
#![cfg(windows)]

use std::io::{BufRead, BufReader, Read};
use std::process::{Child, Command, Stdio};
use std::sync::mpsc::{channel, Receiver};
use std::time::Duration;

#[link(name = "user32")]
extern "system" {
    fn PostMessageW(w: usize, msg: u32, wp: usize, lp: isize) -> i32;
    fn GetWindowRect(w: usize, r: *mut [i32; 4]) -> i32;
    fn SetWindowPos(w: usize, after: usize, x: i32, y: i32, cx: i32, cy: i32, flags: u32) -> i32;
}

struct Live {
    rev: Child,
    said: Receiver<String>,
    file: std::path::PathBuf,
}

impl Live {
    fn start(name: &str, code: &str) -> Live {
        let file = std::env::temp_dir().join(format!("rev-live-test-{name}-{}.rev", std::process::id()));
        std::fs::write(&file, code).unwrap();
        let mut rev = Command::new(env!("CARGO_BIN_EXE_rev")).args(["run", "--live"]).arg(&file)
            .stdout(Stdio::piped()).stderr(Stdio::piped()).spawn().unwrap();
        let (send, said) = channel();
        let err = rev.stderr.take().unwrap();
        std::thread::spawn(move || for l in BufReader::new(err).lines().map_while(Result::ok) { let _ = send.send(l); });
        Live { rev, said, file }
    }
    fn window(&self) -> usize {
        let note = std::env::temp_dir().join(format!("rev-live-{}", self.rev.id())).join("window");
        for _ in 0..600 {
            if let Some(w) = std::fs::read_to_string(&note).ok().and_then(|t| t.split(' ').next()?.parse().ok()) { return w; }
            std::thread::sleep(Duration::from_millis(50));
        }
        panic!("no window: {:?}", self.said.try_iter().collect::<Vec<_>>());
    }
    fn wait(&self, what: &str) {
        let mut all = vec![];
        while let Ok(l) = self.said.recv_timeout(Duration::from_secs(40)) {
            if l.contains(what) { return; }
            all.push(l);
        }
        panic!("never said {what:?}, but {all:#?}");
    }
    fn click(&self) {
        let (w, at) = (self.window(), 20 << 16 | 40);
        unsafe {
            PostMessageW(w, 0x200, 0, at);
            PostMessageW(w, 0x201, 1, at);
            PostMessageW(w, 0x202, 0, at);
        }
        std::thread::sleep(Duration::from_millis(200));
    }
}

impl Drop for Live {
    fn drop(&mut self) {
        let _ = std::fs::remove_file(&self.file);
        if matches!(self.rev.try_wait(), Ok(None)) {
            unsafe { PostMessageW(self.window(), 0x10, 0, 0); }
            std::thread::sleep(Duration::from_millis(500));
            let _ = self.rev.kill();
        }
    }
}

const APP: &str = r#"fn main() {
    var n = 0
    var log: [str] = []
    app("REV live test", width: 300, height: 200) {
        button("Add", height: 60) { on click { n += 1
            log.push("a{n}") } }
        text("{n}")
    }
    print("{n} {join(log, ",")}")
}
"#;

#[test]
fn an_open_app_takes_edits() {
    let mut live = Live::start("app", APP);
    let first = live.window();
    let mut place = [0; 4];
    unsafe { SetWindowPos(first, 0, 90, 70, 0, 0, 0x15); GetWindowRect(first, &mut place); }
    live.click();
    live.click();

    let better = APP.replace("a{n}", "b{n}");
    std::fs::write(&live.file, &better).unwrap();
    live.wait("updated in");
    let second = live.window();
    let mut now = [0; 4];
    unsafe { GetWindowRect(second, &mut now); }
    assert_ne!(first, second);
    assert_eq!(place, now);
    live.click();

    // A mistake, and a program that stops at once, change nothing.
    std::fs::write(&live.file, better.replace("n += 1", "n += oops")).unwrap();
    live.wait("1 error");
    live.wait("stays");
    std::fs::write(&live.file, better.replace("    app(", "    assert(len(log) == 1)\n    app(")).unwrap();
    live.wait("the old one stays");
    assert_eq!(live.window(), second);
    // It goes on after a few seconds at the latest.
    std::thread::sleep(Duration::from_millis(5200));
    live.click();
    unsafe { PostMessageW(second, 0x10, 0, 0); }
    let mut out = String::new();
    live.rev.stdout.take().unwrap().read_to_string(&mut out).unwrap();
    assert_eq!(out.trim(), "4 a1,a2,b3,b4");
    assert_eq!(live.rev.wait().unwrap().code(), Some(0));
}

#[test]
fn a_console_program_runs_again() {
    let mut live = Live::start("text", "fn main() { print(\"one\") }\n");
    live.wait("finished");
    std::fs::write(&live.file, "fn main() { print(\"two\") }\n").unwrap();
    live.wait("finished");
    live.rev.kill().unwrap();
    live.rev.wait().unwrap();
    let mut out = String::new();
    live.rev.stdout.take().unwrap().read_to_string(&mut out).unwrap();
    assert_eq!(out.replace('\r', ""), "one\ntwo\n");
}

/// Runs the same program before and after an edit, with all kinds of variables.
#[test]
fn every_kind_of_value_is_carried_over() {
    let dir = std::env::temp_dir().join(format!("rev-state-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let (file, state) = (dir.join("a.rev"), dir.join("state"));
    let code = r#"enum Shape { dot, box(n: int, t: str), many(list: [Shape]) }
struct Item { name: str, shape: Shape, score: Option[float], ok: bool }
struct Empty { }
fn show(s: Shape) -> str {
    match s {
        dot { return "dot" }
        box(n, t) { return "box {n} {t}" }
        many(list) {
            var out = "many"
            for x in list { out += "/" + show(x) }
            return out
        }
    }
}
fn main() {
    var items: [Item] = []
    var ages: Map[str, int] = Map()
    var grid: [int: 3] = [0: 3]
    var last: Option[str] = none
    var small: u8 = 1
    var ratio = 0.5
    var nothing: [Empty] = []
    var reset = 1
    let fixed = 1
    app("a", width: 300, height: 200) {
        button("go") {
            on click {
                items.push(Item(name: "łódź with a long name, more than fits", shape: Shape.many([Shape.dot, Shape.box(4, "x")]), score: some(1.5), ok: true))
                items.push(Item(name: "", shape: Shape.dot, score: none, ok: false))
                ages.set("ann", 30)
                ages.set("bob", 41)
                grid[2] = 9
                last = some("yes")
                small = 255
                ratio = 0.25
                nothing.push(Empty())
                reset = 5
            }
        }
        text("{len(items)} {fixed}")
        for it in items { text("{it.name}|{show(it.shape)}|{it.score.get_or(-1.0)}|{it.ok}") }
        text("{ages.get("ann").get_or(0)} {ages.get("bob").get_or(0)} {len(ages)} {grid[2]} {clone(last).get_or("no")} {small} {ratio} {len(nothing)} {reset}")
        scroll(height: 50) { for i in 0..20 { text("line {i}", height: 20) } }
    }
}
"#;
    let run = |code: &str, steps: &[&str]| {
        std::fs::write(&file, code).unwrap();
        let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(["inspect"]).arg(&file).arg("--state").arg(&state).args(steps).output().unwrap();
        let tree = String::from_utf8_lossy(&o.stderr).replace('\r', "");
        assert_eq!(o.status.code(), Some(0), "{tree}");
        tree
    };
    let one = run(code, &["--click", "go", "--scroll", "line 1=100"]);
    let want = ["\"łódź with a long name, more than fits|many/dot/box 4 x|1.5|true\"", "\"|dot|-1.0|false\""];
    assert!(want.iter().all(|w| one.contains(w)) && one.contains("\"30 41 2 9 yes 255 0.25 1 5\""), "{one}");
    let edited = code.replace("var reset = 1", "var reset = 2").replace("let fixed = 1", "let fixed = 3");
    let two = run(&edited, &[]);
    assert!(want.iter().all(|w| two.contains(w)), "{two}");
    assert!(two.contains("\"30 41 2 9 yes 255 0.25 1 2\"") && two.contains("\"2 3\""), "{two}");
    let line = |t: &str| t.lines().find(|l| l.contains("\"line 5\"")).unwrap().split("at ").nth(1).unwrap().to_string();
    assert_eq!(line(&one), line(&two));
    // Another type starts fresh, the rest stays.
    let three = run(&edited.replace("ok: bool }", "ok: bool, extra: int }").replace("ok: true)", "ok: true, extra: 1)").replace("ok: false)", "ok: false, extra: 1)"), &[]);
    assert!(three.contains("\"0 3\"") && three.contains("\"30 41 2 9 yes 255 0.25 1 2\""), "{three}");
    // Damaged files are ignored, wherever the damage is.
    let good = std::fs::read(&state).unwrap();
    for cut in [0, 7, 60, good.len() / 2, good.len() - 1] {
        std::fs::write(&state, &good[..cut]).unwrap();
        run(&edited, &["--wait", "16"]);
    }
    for at in (0..good.len()).step_by(good.len() / 12 + 1) {
        let mut bad = good.clone();
        bad[at] ^= 0xff;
        std::fs::write(&state, &bad).unwrap();
        run(&edited, &["--wait", "16"]);
    }
    let _ = std::fs::remove_dir_all(&dir);
}

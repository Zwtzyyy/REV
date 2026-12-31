//! After every kind of edit, `rev run` must act like a build from nothing, and
//! must not compile more than the edit calls for.
#![cfg(any(windows, target_os = "linux"))]

use std::path::PathBuf;
use std::process::Command;

struct Project {
    dir: PathBuf,
}

impl Project {
    fn new(name: &str) -> Project {
        let dir = std::env::temp_dir().join(format!("rev-parts-{name}-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        Project { dir }
    }

    fn write(&self, file: &str, text: &str) {
        std::fs::write(self.dir.join(file), text).unwrap();
    }

    /// What it printed, what it wrote as errors, and how many parts were compiled.
    fn go(&self, args: &[&str]) -> (String, String, usize) {
        let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(args).current_dir(&self.dir)
            .env("REV_CACHE", self.dir.join("cache")).env("REV_PARTS", "1").output().unwrap();
        let err = String::from_utf8_lossy(&o.stderr).to_string();
        let count = match err.lines().find(|l| l.starts_with("parts: ")) {
            Some(l) if l.contains("nothing changed") => 0,
            Some(l) => l["parts: ".len()..].split(' ').next().unwrap().parse().unwrap(),
            None => panic!("not built from parts\n{err}"),
        };
        let err = err.lines().filter(|l| !l.starts_with("parts: ")).map(|l| format!("{l}\n")).collect();
        (String::from_utf8_lossy(&o.stdout).replace('\r', ""), err, count)
    }

    fn run(&self) -> (String, String, usize) {
        self.go(&["run", "main.rev"])
    }
}

impl Drop for Project {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.dir);
    }
}

const MAIN: &str = r#"import "other.rev"

struct Point {
    x: int
    y: int
}

fn show(p: Point) {
    print("{p.x} {p.y}")
}

fn pick(xs: [int], at: int) -> int {
    return xs[at]
}

fn main() {
    show(Point(x: 1, y: 2))
    print(shared(10))
    print(pick([5, 6], 1))
}
"#;
const OTHER: &str = "fn shared(n: int) -> int {\n    return n + 1\n}\n";

#[test]
fn edits_never_give_an_old_result() {
    let p = Project::new("edits");
    p.write("other.rev", OTHER);
    p.write("main.rev", MAIN);
    assert_eq!(p.run().0, "1 2\n11\n6\n");
    let (out, _, count) = p.run();
    assert_eq!((out.as_str(), count), ("1 2\n11\n6\n", 0));

    let edit = |from: &str, to: &str| {
        assert!(MAIN.contains(from));
        p.write("main.rev", &MAIN.replace(from, to));
        p.run()
    };
    assert_eq!(edit("[5, 6]", "[5, 7]").0, "1 2\n11\n7\n");
    assert_eq!(edit("{p.x} {p.y}", "{p.y},{p.x}").0, "2,1\n11\n6\n");
    // Another order and size of fields, which every user of the struct must see.
    assert_eq!(edit("    x: int\n    y: int\n", "    y: int\n    x: u8\n").0, "1 2\n11\n6\n");
    assert_eq!(edit("at: int) -> int {\n    return xs[at]", "at: int) -> str {\n    return \"<{xs[at]}>\"").0, "1 2\n11\n<6>\n");

    // A panic follows its line, and moving code only updates the line table.
    let bad = MAIN.replace("6], 1)", "6], 2)");
    p.write("main.rev", &bad);
    assert!(p.run().1.contains("main.rev:13:"));
    p.write("main.rev", &format!("# one\n# two\n{bad}"));
    let (_, err, count) = p.run();
    assert!(err.contains("main.rev:15:") && count == 1, "{count}\n{err}");
    p.write("main.rev", &bad.replace("    return xs[at]", "    # why\n    return xs[at]"));
    assert!(p.run().1.contains("main.rev:14:"));

    // The imported file, and going back to an earlier version.
    p.write("main.rev", MAIN);
    p.write("other.rev", &OTHER.replace("+ 1", "+ 2"));
    assert_eq!(p.run().0, "1 2\n12\n6\n");
    p.write("other.rev", &format!("\n\n{}", OTHER.replace("n + 1", "[n][1]")));
    assert!(p.run().1.contains("other.rev:4:"));
    p.write("other.rev", OTHER);
    let (out, _, count) = p.run();
    assert_eq!((out.as_str(), count), ("1 2\n11\n6\n", 0));

    // Damaged parts and programs are replaced, not used.
    for e in std::fs::read_dir(p.dir.join("cache/parts")).unwrap() {
        std::fs::write(e.unwrap().path(), "broken").unwrap();
    }
    let _ = std::fs::remove_dir_all(p.dir.join("cache/apps"));
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(["run", "main.rev"]).current_dir(&p.dir)
        .env("REV_CACHE", p.dir.join("cache")).output().unwrap();
    assert_eq!(String::from_utf8_lossy(&o.stdout).replace('\r', ""), "1 2\n11\n6\n");
    assert_eq!(p.run().0, "1 2\n11\n6\n");
}

/// A program of many functions: an edit in one compiles only the part it is in.
#[test]
fn one_edit_compiles_one_part() {
    let p = Project::new("many");
    let write = |change: usize| {
        let mut text = String::new();
        for i in 0..60 {
            let add = if i == change { 1000 } else { 0 };
            text += &format!("fn work{i}(xs: [int]) -> int {{\n    var total = {add}\n    for i in 0..xs.len() {{\n        if xs[i] % 3 == 0 {{ total += xs[i] * {i} }} else {{ total -= xs[i] }}\n\
                              \n        if total > 100000 {{ total = total % 977 }}\n        print(\"{{total}} at {{i}}\")\n    }}\n    return total\n}}\n\n");
        }
        text += "fn main() {\n    var sum = 0\n";
        for i in 0..60 { text += &format!("    sum += work{i}([3, 4])\n"); }
        p.write("main.rev", &(text + "    print(\"sum {sum}\")\n}\n"));
        let (out, err, count) = p.run();
        assert_eq!(err, "");
        (out.lines().last().unwrap().to_string(), count)
    };
    // The sum of 3 * i - 4 for i below 60.
    let (out, all) = write(999);
    assert_eq!(out, "sum 5070");
    assert!(all > 6, "only {all} parts");
    assert_eq!(write(17), ("sum 6070".into(), 1));
    assert_eq!(write(41), ("sum 6070".into(), 1));
}

#[test]
fn bundled_files_are_never_old() {
    let p = Project::new("bundle");
    p.write("main.rev", "bundle \"ramp.png\"\nfn main() {\n    app(\"a\", width: 200, height: 200) { image(\"ramp.png\", width: 100, height: 100) }\n}\n");
    let picture = std::fs::read(concat!(env!("CARGO_MANIFEST_DIR"), "/tests/ramp.png")).unwrap();
    let shot = |name: &str| {
        let count = p.go(&["inspect", "main.rev", "--shot", name]).2;
        (std::fs::read(p.dir.join(name)).unwrap(), count)
    };
    std::fs::write(p.dir.join("ramp.png"), &picture).unwrap();
    let (first, _) = shot("a.png");
    std::fs::write(p.dir.join("ramp.png"), b"not a picture").unwrap();
    let (broken, count) = shot("b.png");
    assert!(first != broken && count == 1, "{count}");
    std::fs::write(p.dir.join("ramp.png"), &picture).unwrap();
    assert_eq!(shot("c.png"), (first, 0));
}

#[test]
fn errors_in_an_import_name_its_file() {
    let p = Project::new("import");
    p.write("main.rev", "import \"other.rev\"\nfn main() { print(shared(1)) }\n");
    p.write("other.rev", "# more text than in the main file, so that positions are past its end\n# and past it again\n\nfn shared(n: int) -> int {\n    return \"no\"\n}\n");
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(["check", "main.rev"]).current_dir(&p.dir).output().unwrap();
    let err = String::from_utf8_lossy(&o.stderr);
    assert!(err.contains("E0107") && err.contains("other.rev:5:12"), "{err}");
}

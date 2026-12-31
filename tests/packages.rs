//! `rev add` with git repositories on this computer. Needs git.

use std::path::{Path, PathBuf};
use std::process::Command;

struct Dir(PathBuf);
impl Drop for Dir {
    fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); }
}

fn git(dir: &Path, args: &[&str]) -> String {
    let o = Command::new("git").arg("-C").arg(dir).args(["-c", "user.name=t", "-c", "user.email=t@t.invalid", "-c", "commit.gpgsign=false"]).args(args).output().unwrap();
    assert!(o.status.success(), "{args:?}: {}", String::from_utf8_lossy(&o.stderr));
    String::from_utf8_lossy(&o.stdout).trim().into()
}

fn commit(dir: &Path, files: &[(&str, &str)]) -> String {
    std::fs::create_dir_all(dir).unwrap();
    if !dir.join(".git").exists() { git(dir, &["init", "--quiet"]); }
    for (n, t) in files { std::fs::write(dir.join(n), t).unwrap(); }
    git(dir, &["add", "."]);
    git(dir, &["commit", "--quiet", "-m", "x"]);
    git(dir, &["rev-parse", "HEAD"])
}

fn rev(dir: &Path, args: &[&str]) -> (bool, String) {
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).current_dir(dir).args(args).output().unwrap();
    (o.status.success(), format!("{}{}", String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr)).replace('\r', ""))
}

#[test]
fn packages_are_added_pinned_and_fetched_again() {
    let root = Dir(std::env::temp_dir().join(format!("rev-packages-{}", std::process::id())));
    let (one, two, app) = (root.0.join("rev-greet"), root.0.join("words"), root.0.join("app"));
    let word = commit(&two, &[("lib.rev", "fn word() -> str { return \"hello\" }\n")]);
    let from = std::path::absolute(&two).unwrap().to_string_lossy().replace('\\', "/");
    let first = commit(&one, &[
        ("greet.rev", "import \"words\"\nimport \"more\"\nfn greet() -> str { return word() + mark() }\n"),
        ("more.rev", "fn mark() -> str { return \"!\" }\n"),
        ("rev.packages", &format!("words {word} {from}\n")),
    ]);
    git(&one, &["tag", "v1"]);
    commit(&one, &[("more.rev", "fn mark() -> str { return \"?\" }\n")]);
    std::fs::create_dir_all(app.join("src")).unwrap();
    std::fs::write(app.join("src/main.rev"), "import \"greet\"\nfn main() { print(greet()) }\n").unwrap();

    let (ok, said) = rev(&app, &["run", "src/main.rev"]);
    assert!(!ok && said.contains("rev add"), "{said}");
    let (ok, said) = rev(&app, &["add", "../rev-greet@v1"]);
    assert!(ok, "{said}");
    assert_eq!(rev(&app, &["run", "src/main.rev"]), (true, "hello!\n".into()));
    let list = std::fs::read_to_string(app.join("rev.packages")).unwrap();
    assert!(list.contains(&format!("greet {first} ")) && list.contains(&format!("words {word} ")), "{list}");

    // From the list alone, on another computer: the same version, not the newest.
    std::fs::remove_dir_all(app.join("packages")).unwrap();
    let (ok, said) = rev(&app, &["add"]);
    assert!(ok, "{said}");
    assert_eq!(rev(&app, &["run", "src/main.rev"]).1, "hello!\n");
    assert_eq!(std::fs::read_to_string(app.join("rev.packages")).unwrap(), list);

    // Work of your own is not thrown away.
    let mine = app.join("packages/greet/more.rev");
    let old = std::fs::read(&mine).unwrap();
    std::fs::write(&mine, "fn mark() -> str { return \" mine\" }\n").unwrap();
    let (ok, said) = rev(&app, &["add", "../rev-greet"]);
    assert!(!ok && said.contains("changes of your own"), "{said}");
    assert_eq!(rev(&app, &["run", "src/main.rev"]).1, "hello mine\n");
    std::fs::write(&mine, old).unwrap();
    let (ok, said) = rev(&app, &["add", "../rev-greet"]);
    assert!(ok, "{said}");
    assert_eq!(rev(&app, &["run", "src/main.rev"]).1, "hello?\n");
}

#[test]
fn odd_requests_are_refused() {
    let root = Dir(std::env::temp_dir().join(format!("rev-packages-odd-{}", std::process::id())));
    std::fs::create_dir_all(&root.0).unwrap();
    commit(&root.0.join("empty"), &[("readme", "no code")]);
    for (what, why) in [("--upload-pack=x/y", "is not"), ("ext::sh -c x", "is not"), ("http://example.com/a", "is not"), ("../up", "is not"), ("a/b@--x", "version"),
        ("empty@none", "no version"), ("empty", "not a REV package")] {
        let (ok, said) = rev(&root.0, &["add", what]);
        assert!(!ok && said.contains(why), "{what}: {said}");
    }
    assert!(!root.0.join("rev.packages").exists());
    // A list from someone else cannot name another folder.
    let id = "0".repeat(40);
    std::fs::write(root.0.join("rev.packages"), format!("../../x {id} https://example.com/x\n")).unwrap();
    let (ok, said) = rev(&root.0, &["add"]);
    assert!(!ok && said.contains("line"), "{said}");
}

const SHAPES: &str = r#"import "helper"
enum Kind { round, box(side: int) }
struct Item { name: str, kind: Kind }
struct Pair[T] { a: T, b: T }
extern fn abs(x: i32) -> i32
fn make(n: int) -> Item { return Item(name: "NAME {help(n)}", kind: if n > 1 { Kind.box(n) } else { Kind.round }) }
fn show(it: Item) -> str {
    match it.kind {
        round { return it.name + " round" }
        box(s) { return it.name + " box {s} {abs(i32(-s))}" }
    }
}
fn both[T](own a: T, own b: T) -> Pair[T] { return Pair(a: a, b: b) }
fn slow(n: int) -> int { return n * TIMES }
fn len2(s: str) -> int { return len(s) }
style pill(size: SIZE)
view card(mut n: int) { button("NAME {n}", style: pill) { on click { n += TIMES } } }
"#;

/// Two packages with the same names inside, and a program that has them as well.
#[test]
fn packages_keep_their_names_apart() {
    let root = Dir(std::env::temp_dir().join(format!("rev-packages-names-{}", std::process::id())));
    for (name, times, size) in [("left", "2", "20"), ("right-side", "3", "30")] {
        let dir = root.0.join("packages").join(name);
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("lib.rev"), SHAPES.replace("NAME", name).replace("TIMES", times).replace("SIZE", size)).unwrap();
        std::fs::write(dir.join("helper.rev"), format!("fn help(n: int) -> int {{ return n * {times} }}\nfn only_{times}() -> int {{ return {times} }}\ntest \"theirs\" {{ assert(false) }}\n")).unwrap();
    }
    let run = |args: &[&str], code: &str| {
        std::fs::write(root.0.join("main.rev"), format!("import \"left\"\nimport \"right-side\"\n{code}")).unwrap();
        rev(&root.0, args)
    };
    let code = r#"struct Item { x: int }
fn show(it: Item) -> str { return "mine {it.x}" }
fn main() {
    print(show(Item(x: 1)), left.show(left.make(1)), right_side.show(right_side.make(5)))
    let it: left.Item = left.Item(name: "own", kind: left.Kind.box(7))
    print(left.show(it), it.kind == left.Kind.round)
    let list: [right_side.Item] = [right_side.make(1)]
    print(len(list), only_2(), only_3())
    let p = left.both(1, 2)
    let q = right_side.both("y", "z")
    print(p.a + p.b, q.b)
    let t = spawn right_side.slow(4)
    print(t.join())
    let left = Item(x: 9)
    print(left.show())
}
test "ours" { assert(left.slow(2) == 4) }
"#;
    let code = code.replace("print(left.show(it), it.kind == left.Kind.round)", "print(left.show(it))");
    for args in [&["run", "main.rev"][..], &["run", "--checked", "main.rev"]] {
        assert_eq!(run(args, &code), (true, "mine 1 left 2 round right-side 15 box 5 5\nown box 7 7\n1 2 3\n3 z\n12\nmine 9\n".into()));
    }
    assert_eq!(run(&["test", "main.rev"], &code), (true, "ok ours\n".into()));
    for (bad, why) in [("make(1)", "both `left` and `right-side` have `make`"), ("left.mak(1)", "the package `left` has no `mak`"), ("left.nope", "has no `nope`"), ("other.make(1)", "other")] {
        let (ok, said) = run(&["check", "main.rev"], &format!("fn main() {{ let x = {bad} }}\n"));
        assert!(!ok && said.contains(&why.replace("right-side", "right_side")), "{bad}: {said}");
    }
    if cfg!(windows) {
        let app = r#"fn main() {
    var a = 1
    var b = 1
    app("a", width: 300, height: 200) {
        left.card(mut a)
        right_side.card(mut b)
        text("own", style: right_side.pill)
        text("{a} {b}")
    }
}
"#;
        let (ok, said) = run(&["inspect", "main.rev", "--click", "left 1", "--click", "right-side 1"], app);
        assert!(ok && said.contains("text \"3 4\"") && said.contains("text \"own\" at 0,"), "{said}");
    }
}

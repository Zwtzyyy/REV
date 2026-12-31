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

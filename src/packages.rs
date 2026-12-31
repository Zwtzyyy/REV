//! `rev add`: other people's code, fetched with git into `packages/`.
//!
//! `rev.packages` lists each one with the exact commit, so everyone who builds the
//! project gets the same code. Nothing in a package runs until your program does.

use std::path::{Path, PathBuf};
use std::process::Command;

const LIST: &str = "rev.packages";
const HEAD: &str = "# Written by `rev add`. Run `rev add` alone to fetch these.\n";

struct Entry {
    name: String,
    commit: String,
    from: String,
}

/// The file that `import "name"` means, seen from a file in `base`: the nearest
/// `packages/name` in this folder or one around it.
pub fn find(base: &Path, name: &str) -> Option<PathBuf> {
    if !good_name(name) { return None; }
    // The folder of plain `main.rev` is written as nothing.
    let base = std::path::absolute(if base.as_os_str().is_empty() { Path::new(".") } else { base }).ok()?;
    base.ancestors().map(|d| d.join("packages").join(name)).find(|d| d.is_dir()).map(|d| {
        let own = d.join(format!("{name}.rev"));
        if own.is_file() { own } else { d.join("lib.rev") }
    })
}

fn good_name(n: &str) -> bool {
    !n.is_empty() && n.len() <= 64 && n.starts_with(|c: char| c.is_ascii_lowercase())
        && n.chars().all(|c| c.is_ascii_lowercase() || c.is_ascii_digit() || c == '_' || c == '-')
}

fn read(dir: &Path) -> Result<Vec<Entry>, String> {
    let text = match std::fs::read_to_string(dir.join(LIST)) {
        Ok(t) => t,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(vec![]),
        Err(e) => return Err(format!("cannot read {LIST}: {e}")),
    };
    text.lines().map(str::trim).filter(|l| !l.is_empty() && !l.starts_with('#')).map(|l| {
        let mut parts = l.splitn(3, ' ');
        match (parts.next(), parts.next(), parts.next()) {
            (Some(n), Some(c), Some(f)) if good_name(n) && matches!(c.len(), 40 | 64) && c.chars().all(|c| c.is_ascii_hexdigit()) =>
                Ok(Entry { name: n.into(), commit: c.into(), from: f.into() }),
            _ => Err(format!("{LIST} has a line that is not `name commit source`: {l}")),
        }
    }).collect()
}

fn write(list: &[Entry]) -> Result<(), String> {
    let body: String = list.iter().map(|e| format!("{} {} {}\n", e.name, e.commit, e.from)).collect();
    std::fs::write(LIST, format!("{HEAD}{body}")).map_err(|e| format!("cannot write {LIST}: {e}"))
}

fn git(dir: Option<&Path>, args: &[&str]) -> Result<String, String> {
    let mut c = Command::new("git");
    if let Some(d) = dir { c.arg("-C").arg(d); }
    // Only plain downloads: no other commands, links out of the folder or questions.
    c.args(["-c", "protocol.allow=never", "-c", "protocol.https.allow=always", "-c", "protocol.file.allow=always",
        "-c", "core.symlinks=false", "-c", "advice.detachedHead=false"]);
    let o = c.args(args).env("GIT_TERMINAL_PROMPT", "0").output().map_err(|e| {
        if e.kind() == std::io::ErrorKind::NotFound { "packages need git; install it from https://git-scm.com".into() } else { format!("cannot run git: {e}") }
    })?;
    if o.status.success() { return Ok(String::from_utf8_lossy(&o.stdout).trim().into()); }
    let why = String::from_utf8_lossy(&o.stderr);
    Err(why.lines().rev().find(|l| l.starts_with("fatal:") || l.starts_with("error:")).unwrap_or(why.trim()).into())
}

/// Where `user/repo`, an https address or a folder is.
fn source(given: &str) -> Result<String, String> {
    if given.starts_with("https://") && !given.contains([' ', '\\']) { return Ok(given.into()); }
    if Path::new(given).join(".git").exists() {
        return std::path::absolute(given).map(|p| p.to_string_lossy().replace('\\', "/")).map_err(|e| e.to_string());
    }
    let plain = |s: &str| !s.is_empty() && !s.starts_with(['-', '.']) && s.chars().all(|c| c.is_ascii_alphanumeric() || "-_.".contains(c));
    match given.split_once('/') {
        Some((user, repo)) if plain(user) && plain(repo) => Ok(format!("https://github.com/{user}/{repo}")),
        _ => Err(format!("`{given}` is not `user/repo` on GitHub, an https address or a folder with a git repository")),
    }
}

/// Puts one package in place. `want` is a commit, tag or branch, or empty for the newest.
fn fetch(name: &str, from: &str, want: &str) -> Result<String, String> {
    let root = Path::new("packages");
    let to = root.join(name);
    if to.exists() {
        if !to.join(".git").exists() { return Err(format!("{} is already there and did not come from `rev add`", to.display())); }
        if git(Some(&to), &["rev-parse", "HEAD"])? == want { return Ok(want.into()); }
        if !git(Some(&to), &["status", "--porcelain"])?.is_empty() {
            return Err(format!("{} has changes of your own; move them away first", to.display()));
        }
    }
    std::fs::create_dir_all(root).map_err(|e| format!("cannot create {}: {e}", root.display()))?;
    let ignore = root.join(".gitignore");
    if !ignore.exists() { let _ = std::fs::write(&ignore, "*\n"); }
    let new = root.join(format!(".new-{}", std::process::id()));
    let made = (|| {
        git(None, &["clone", "--quiet", "--no-checkout", "--", from, &new.to_string_lossy()])?;
        let mut at = String::new();
        for w in if want.is_empty() { vec!["HEAD".into()] } else { vec![format!("refs/tags/{want}"), format!("refs/remotes/origin/{want}"), want.to_string()] } {
            if let Ok(c) = git(Some(&new), &["rev-parse", "--verify", "--quiet", "--end-of-options", &format!("{w}^{{commit}}")]) { at = c; break; }
        }
        if at.is_empty() { return Err(format!("{from} has no version `{want}`")); }
        git(Some(&new), &["checkout", "--quiet", "--detach", &at])?;
        if !new.join(format!("{name}.rev")).is_file() && !new.join("lib.rev").is_file() {
            return Err(format!("{from} is not a REV package: it has no {name}.rev or lib.rev"));
        }
        if to.exists() { std::fs::remove_dir_all(&to).map_err(|e| format!("cannot replace {}: {e}", to.display()))?; }
        std::fs::rename(&new, &to).map_err(|e| format!("cannot create {}: {e}", to.display()))?;
        Ok(at)
    })();
    let _ = std::fs::remove_dir_all(&new);
    made
}

/// `given` is what to add, or nothing to fetch what the list has.
pub fn add(given: Option<&str>) -> Result<(), String> {
    let mut list = read(Path::new("."))?;
    if let Some(given) = given {
        // An `@` before the last `/` belongs to the address.
        let cut = given.rfind('@').filter(|i| !given[*i..].contains(['/', '\\']));
        let (place, want) = cut.map_or((given, ""), |i| (&given[..i], &given[i + 1..]));
        if want.starts_with('-') || cut.is_some() && want.is_empty() { return Err("give a version after `@`".into()); }
        let from = source(place)?;
        let last = from.trim_end_matches('/').rsplit('/').next().unwrap_or("").trim_end_matches(".git").to_ascii_lowercase();
        let name = last.strip_prefix("rev-").unwrap_or(&last).to_string();
        if !good_name(&name) { return Err(format!("`{name}` cannot be the name of a package")); }
        if let Some(old) = list.iter().find(|e| e.name == name && e.from != from) {
            return Err(format!("there already is a package `{name}`, from {}", old.from));
        }
        let commit = fetch(&name, &from, want)?;
        list.retain(|e| e.name != name);
        list.push(Entry { name, commit, from });
    } else if list.is_empty() {
        return Err("say what to add, as in `rev add user/repo`".into());
    }
    // Packages can need others. Those join the list, so that all have one place.
    let mut i = 0;
    while i < list.len() {
        let e = &list[i];
        fetch(&e.name, &e.from, &e.commit).map_err(|w| format!("{}: {w}", e.name))?;
        println!("{} {}", e.name, &e.commit[..10]);
        for more in read(&Path::new("packages").join(&list[i].name))? {
            match list.iter().find(|e| e.name == more.name) {
                None => list.push(more),
                Some(have) if have.from != more.from =>
                    return Err(format!("{} needs `{}` from {}, but it is already here from {}", list[i].name, more.name, more.from, have.from)),
                Some(have) if have.commit != more.commit =>
                    println!("  uses {} {}, though {} was made with {}", have.name, &have.commit[..10], list[i].name, &more.commit[..10]),
                Some(_) => {}
            }
        }
        i += 1;
    }
    list.sort_by(|a, b| a.name.cmp(&b.name));
    write(&list)
}

//! Debugging. See editors/vscode/test/debug.js for what a debugger is asked.

use std::path::Path;
use std::process::Command;

/// An app with every kind of element also has a map, and a program to debug.
#[test]
fn apps_have_a_map() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR"));
    let dir = std::env::temp_dir().join(format!("rev-map-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let (map, exe) = (dir.join("map.json"), dir.join(format!("app{}", std::env::consts::EXE_SUFFIX)));
    let o = Command::new(env!("CARGO_BIN_EXE_rev"))
        .args(["build", "--map"]).arg(&map).arg(root.join("tests/view.rev")).arg("-o").arg(&exe).output().unwrap();
    assert!(o.status.success(), "{}", String::from_utf8_lossy(&o.stderr));
    let text = std::fs::read_to_string(&map).unwrap();
    assert!(exe.exists() && text.contains(r#""rv_main":{"name":"main""#), "{text}");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn a_debugger_can_follow_a_program() {
    let there = |name: &str| Command::new(name).arg("--version").output().is_ok_and(|o| o.status.success());
    if !there("node") || !there("gdb") {
        eprintln!("skipped: needs node and gdb");
        return;
    }
    let script = Path::new(env!("CARGO_MANIFEST_DIR")).join("editors/vscode/test/debug.js");
    let o = Command::new("node").arg(script).arg(env!("CARGO_BIN_EXE_rev")).output().unwrap();
    assert!(o.status.success(), "{}{}", String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr));
}

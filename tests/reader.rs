//! What screen readers are told. On Windows, tests/reader.ps1 is one.

use std::process::Command;

#[test]
fn controls_have_a_name_and_a_state() {
    let o = Command::new(env!("CARGO_BIN_EXE_rev"))
        .args(["inspect", "tests/reader.rev", "--click", "Close it", "--click", "Loud"]).output().unwrap();
    let tree = String::from_utf8_lossy(&o.stderr).replace('\r', "");
    assert_eq!(o.status.code(), Some(0), "{tree}");
    for part in ["button label \"Close it\" at", "button \"Loud\" checked at"] { assert!(tree.contains(part), "{part}\n{tree}"); }
    assert_eq!(tree.matches("UNNAMED").count(), 1, "{tree}");
}

#[cfg(windows)]
#[test]
fn a_screen_reader_can_use_an_app() {
    let exe = std::env::temp_dir().join(format!("rev-reader-{}.exe", std::process::id()));
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(["build", "tests/reader.rev", "-o"]).arg(&exe).output().unwrap();
    assert!(o.status.success(), "{}", String::from_utf8_lossy(&o.stderr));
    let o = Command::new("powershell").args(["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "tests/reader.ps1"]).arg(&exe).output().unwrap();
    let _ = std::fs::remove_file(&exe);
    assert!(o.status.success() && String::from_utf8_lossy(&o.stdout).contains("ok a clean end"),
        "{}{}", String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr));
}

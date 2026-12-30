use std::{path::Path, process::Command};

#[test]
fn shipped_examples_typecheck() {
    let dir = Path::new(env!("CARGO_MANIFEST_DIR")).join("examples");
    for entry in std::fs::read_dir(dir).unwrap() {
        let path = entry.unwrap().path();
        if path.extension().is_some_and(|ext| ext == "rev") {
            let status = Command::new(env!("CARGO_BIN_EXE_rev"))
                .arg("check")
                .arg(&path)
                .status()
                .unwrap();
            assert!(status.success(), "failed to check {}", path.display());
        }
    }
}

#[test]
fn starter_runs_and_refuses_overwrite() {
    let dir = std::env::temp_dir().join(format!("rev-starter-{}", std::process::id()));
    let rev = env!("CARGO_BIN_EXE_rev");
    let new = || Command::new(rev).arg("new").arg(&dir).output().unwrap();
    assert!(new().status.success());
    let path = dir.join("main.rev");
    let result = Command::new(rev).arg("test").arg(&path).output().unwrap();
    assert!(result.status.success());
    assert!(String::from_utf8_lossy(&result.stdout).contains("ok double"));
    std::fs::write(&path, "preserve me").unwrap();
    assert!(!new().status.success());
    assert_eq!(std::fs::read_to_string(&path).unwrap(), "preserve me");
    std::fs::remove_file(path).unwrap();
    std::fs::remove_dir(dir).unwrap();
}

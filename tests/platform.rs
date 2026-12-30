#![cfg(all(windows, target_arch = "x86_64"))]

use std::{path::Path, process::Command};

#[test]
fn operating_system_targets() {
    let compiler = env!("CARGO_BIN_EXE_rev");
    let dir = std::env::temp_dir().join(format!("rev-os-test-{}", std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    let obj = dir.join("kernel.o");
    let efi = dir.join("bootx64.efi");
    let result = Command::new(compiler)
        .args(["build", "--freestanding", "examples/kernel.rev", "-o"])
        .arg(&obj).status().unwrap();
    assert!(result.success());
    assert_eq!(&std::fs::read(&obj).unwrap()[..2], &[0x64, 0x86]);
    assert!(Command::new(compiler)
        .args(["build", "--uefi", "examples/firmware.rev", "-o"])
        .arg(&efi).status().unwrap().success());
    let pe = std::fs::read(&efi).unwrap();
    let offset = u32::from_le_bytes(pe[60..64].try_into().unwrap()) as usize;
    assert_eq!(&pe[offset..offset+6], b"PE\0\0\x64\x86");
    assert_eq!(&pe[offset+92..offset+94], &[10, 0]);
    let invalid = Command::new(compiler)
        .args(["build", "--uefi", "examples/tour.rev", "-o"])
        .arg(&efi).output().unwrap();
    assert!(!invalid.status.success());
    assert_eq!(std::fs::read(&efi).unwrap(), pe);
    std::fs::remove_file(obj).unwrap();
    std::fs::remove_file(efi).unwrap();
    std::fs::remove_dir(dir).unwrap();
}

#[test]
fn image_roundtrip_and_bad_dimensions() {
    let dir = std::env::temp_dir().join(format!("rev-image-test-{}", std::process::id()));
    std::fs::create_dir(&dir).unwrap();
    let run = |file: &str| Command::new(env!("CARGO_BIN_EXE_rev"))
        .current_dir(&dir)
        .args(["run", "--checked"])
        .arg(Path::new(env!("CARGO_MANIFEST_DIR")).join("tests").join(file))
        .output().unwrap();
    let good = run("windows_image.rev");
    assert!(good.status.success(), "{}", String::from_utf8_lossy(&good.stderr));
    let bad = run("windows_invalid.rev");
    assert_eq!(bad.status.code(), Some(101));
    assert!(String::from_utf8_lossy(&bad.stderr).contains("invalid BGRA image"));
    for file in ["raster.png", "invalid.png"] {
        std::fs::remove_file(dir.join(file)).unwrap();
    }
    std::fs::remove_dir(dir).unwrap();
}

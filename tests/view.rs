//! Drives `app` programs through `rev inspect`, where time is simulated.
#![cfg(windows)]

use std::process::Command;

fn inspect(steps: &[&str]) -> (Option<i32>, String, String) {
    let o = Command::new(env!("CARGO_BIN_EXE_rev"))
        .args(["inspect", "--checked"]).arg("tests/view.rev").args(steps).output().unwrap();
    let text = |b: &[u8]| String::from_utf8_lossy(b).replace('\r', "");
    (o.status.code(), text(&o.stdout), text(&o.stderr))
}

#[test]
fn clicks_reach_the_right_element() {
    let (code, out, tree) = inspect(&["--click", "A up", "--click", "B up", "--click", "B up"]);
    assert_eq!(code, Some(0), "{tree}");
    assert!(tree.contains("\"A is 1\"") && tree.contains("\"B is 2\""), "{tree}");
    assert_eq!(out, "closed 1 2 3\n");
    assert!(!tree.contains("OVERFLOWS"), "{tree}");
    // Fixed button, 10 gap, then the text takes what is left of 400 - 2 * 10.
    assert!(tree.contains("text \"A is 1\" at 100,20 size 290x20"), "{tree}");
}

#[test]
fn typing_updates_the_variable() {
    let (_, out, tree) = inspect(&["--click", "name", "--type", "Ada", "--key", "ctrl+s"]);
    assert!(tree.contains("\"hello Ada \""), "{tree}");
    assert!(out.starts_with("saved 0 0 Ada\n"), "{out}");
}

#[test]
fn sizes_move_steadily() {
    // Linear from 100 to 200 over a second.
    let (_, _, tree) = inspect(&["--click", "widen", "--wait", "496"]);
    let width: f32 = tree.split("size ").skip(1).filter_map(|s| s.split_once("x20 moving"))
        .map(|s| s.0.parse().unwrap()).next().unwrap_or_else(|| panic!("nothing moving\n{tree}"));
    assert!((140.0..160.0).contains(&width), "{width}\n{tree}");
    let (_, _, tree) = inspect(&["--click", "widen", "--wait", "1200"]);
    assert!(tree.contains("size 200x20") && !tree.contains("moving"), "{tree}");
}

#[test]
fn removed_items_let_the_rest_glide_up() {
    let y = |tree: &str| -> f32 {
        let line = tree.lines().find(|l| l.contains("text \"three\"")).unwrap();
        line.split("at ").nth(1).unwrap().split([',', ' ']).nth(1).unwrap().parse().unwrap()
    };
    let (_, _, before) = inspect(&["--wait", "0"]);
    let (_, _, during) = inspect(&["--click", "drop one", "--wait", "100"]);
    let (_, out, after) = inspect(&["--click", "drop one"]);
    assert!(!after.contains("\"one\""), "{after}");
    assert_eq!(y(&before) - y(&after), 30.0);
    assert!(y(&during) < y(&before) && y(&during) > y(&after), "{during}");
    assert_eq!(out, "closed 0 0 2\n");
}

#[test]
fn ticks_run_and_break_closes() {
    let (_, _, tree) = inspect(&["--wait", "50"]);
    assert!(tree.lines().any(|l| l.contains("\"stop\"") && l.contains("disabled")), "{tree}");
    // `break` ends the app, so the later step never runs and nothing is printed.
    let (code, out, tree) = inspect(&["--wait", "400", "--click", "stop", "--click", "no such thing"]);
    assert_eq!((code, out.as_str(), tree.as_str()), (Some(0), "closed 0 0 3\n", ""));
    let (code, _, tree) = inspect(&["--click", "no such thing"]);
    assert_eq!(code, Some(2));
    assert!(tree.contains("nothing to click"), "{tree}");
}

#[test]
fn styles_floats_pictures_and_icons() {
    let look = |steps: &[&str]| {
        let o = Command::new(env!("CARGO_BIN_EXE_rev"))
            .args(["inspect", "--checked"]).arg("tests/look.rev").args(steps).output().unwrap();
        let tree = String::from_utf8_lossy(&o.stderr).replace('\r', "");
        assert_eq!(o.status.code(), Some(0), "{tree}");
        tree
    };
    let tree = look(&[]);
    // The element's own height wins even though the style is written after it.
    assert!(tree.contains("button \"styled\" at 0,0 size 200x30"), "{tree}");
    // A float takes no room, so the text still starts right after the button.
    assert!(tree.contains("text \"after\" at 40,"), "{tree}");
    assert!(tree.contains("text \"tip\" at 50,") && tree.contains("opacity 0.00"), "{tree}");
    // Sized by its own shape, 16 by 8.
    assert!(tree.contains("image \"ramp.png\" at 0,70 size 400x8"), "{tree}");
    assert!(tree.contains("cannot open the picture no such.png") && tree.contains("not an SVG path"), "{tree}");
    // Parts of a button react when the button is pointed at.
    let tree = look(&["--hover", "menu"]);
    assert!(!tree.contains("opacity 0.00"), "{tree}");
    // A float is on top: it opens, takes the click and closes.
    assert!(look(&["--click", "styled"]).contains("\"inside\" at 110,110"));
    assert!(!look(&["--click", "styled", "--click", "inside"]).contains("\"inside\""));
}

#[test]
fn text_in_many_languages() {
    let o = Command::new(env!("CARGO_BIN_EXE_rev"))
        .args(["inspect", "--checked"]).arg("tests/languages.rev").output().unwrap();
    let tree = String::from_utf8_lossy(&o.stderr).replace('\r', "");
    // Zero also means that drawing in parts gave the same pixels as drawing at once.
    assert_eq!(o.status.code(), Some(0), "{tree}");
    assert!(!tree.contains("OVERFLOWS"), "{tree}");
}

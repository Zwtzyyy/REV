//! Drives `app` programs through `rev inspect`, where time is simulated.
#![cfg(any(windows, target_os = "linux"))]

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
    // How high a line is depends on the font the system has.
    assert!(tree.contains("text \"A is 1\" at 100,20 size 290x2"), "{tree}");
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

/// Without `--checked`, so this also covers the engine as a file of its own.
/// Exit code zero also means that redrawing parts matched redrawing everything.
fn controls(steps: &[&str]) -> (String, String) {
    let o = Command::new(env!("CARGO_BIN_EXE_rev"))
        .arg("inspect").arg("tests/controls.rev").args(steps).output().unwrap();
    let text = |b: &[u8]| String::from_utf8_lossy(b).replace('\r', "");
    assert_eq!(o.status.code(), Some(0), "{}", text(&o.stderr));
    (text(&o.stdout), text(&o.stderr))
}

#[test]
fn sliders_follow_the_mouse_and_keys() {
    // 400 wide less the 14 of the knob, so 193 is half of the way.
    let (out, _) = controls(&["--drag", "volume=-193,0", "--drag", "count=900,0"]);
    assert!(out.contains("vol 0") && out.contains("count 10 drops 1"), "{out}");
    let (out, tree) = controls(&["--tab", "--key", "right", "--tab", "--key", "left", "--key", "left"]);
    assert!(out.contains("vol 0.55 count 1 "), "{out}");
    assert!(tree.contains("slider = 1 at 10,44 size 200x32 focused"), "{tree}");
}

#[test]
fn dragging_and_other_clicks() {
    let (out, tree) = controls(&["--drag", "box=100,5", "--double-click", "box", "--right-click", "box"]);
    assert!(out.contains("twice 1 box 100.0 "), "{out}");
    // The menu opens at the pointer, in the middle of the moved box.
    assert!(tree.contains("button \"copy\" at 140,"), "{tree}");
    let (_, tree) = controls(&["--right-click", "box", "--click", "copy"]);
    assert!(!tree.contains("\"copy\""), "{tree}");
}

#[test]
fn elements_leave_and_pictures_fade() {
    let (_, tree) = controls(&["--click", "toggle", "--wait", "150"]);
    assert!(tree.lines().any(|l| l.contains("row at") && l.ends_with(" leaving")), "{tree}");
    // What leaves takes up no room any more.
    let (_, gone) = controls(&["--click", "toggle", "--wait", "900"]);
    let picture = |tree: &str| tree.lines().find(|l| l.contains("image \"ramp.png\"")).unwrap().to_string();
    assert_eq!(picture(&tree), picture(&gone), "{tree}");
    let (_, tree) = controls(&["--click", "next", "--wait", "150"]);
    assert_eq!(tree.lines().filter(|l| l.trim().starts_with("image") && !l.ends_with(" leaving")).count(), 1, "{tree}");
    assert_eq!(tree.matches(" leaving").count(), 1, "{tree}");
    let (_, tree) = controls(&["--click", "toggle", "--click", "next", "--wait", "900"]);
    assert!(!tree.contains("leaving") && !tree.contains("\"bye\""), "{tree}");
    // Coming back while the old one still leaves.
    let (_, tree) = controls(&["--click", "toggle", "--click", "toggle", "--wait", "900"]);
    assert_eq!(tree.matches("\"bye\"").count(), 1, "{tree}");
}

#[test]
fn several_lines_of_typing() {
    let (out, tree) = controls(&["--click", "notes", "--type", "a\\nb\\n\\nc"]);
    assert!(out.contains("notes a|b||c"), "{out}");
    assert!(tree.contains("\"lines 4\""), "{tree}");
}

#[test]
fn starter_app_works() {
    let dir = std::env::temp_dir().join(format!("rev-starter-{}", std::process::id()));
    let rev = |args: &[&str]| Command::new(env!("CARGO_BIN_EXE_rev")).args(args).output().unwrap();
    let path = dir.to_str().unwrap();
    assert!(rev(&["new", path, "--app"]).status.success());
    let main = dir.join("main.rev");
    let main = main.to_str().unwrap();
    assert!(rev(&["test", main]).status.success());
    let o = rev(&["inspect", main, "--click", "name", "--type", "Buy milk", "--click", "Add", "--click", "Change this app"]);
    let _ = std::fs::remove_dir_all(&dir);
    let tree = String::from_utf8_lossy(&o.stderr);
    assert!(o.status.success() && tree.contains("text \"1 left\"") && tree.contains("\"Buy milk\"") && !tree.contains("OVERFLOWS"), "{tree}");
}

#[test]
fn engine_errors_name_the_program() {
    let file = std::env::temp_dir().join(format!("rev-bad-{}.rev", std::process::id()));
    std::fs::write(&file, "fn main() {\n    print(\"first\")\n    var x = 0.5\n    app(\"a\") {\n        slider(mut x, min: 2)\n    }\n}\n").unwrap();
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).arg("inspect").arg(&file).output().unwrap();
    let _ = std::fs::remove_file(&file);
    let text = String::from_utf8_lossy(&o.stderr);
    assert_eq!(o.status.code(), Some(101), "{text}");
    assert!(text.contains("panic: a slider needs") && text.contains(".rev:5:"), "{text}");
    assert!(String::from_utf8_lossy(&o.stdout).starts_with("first"));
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

#[test]
fn long_lists_make_only_what_is_seen() {
    let rows = |steps: &[&str]| {
        let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(["inspect", "--checked"]).arg("tests/rows.rev").args(steps).output().unwrap();
        let tree = String::from_utf8_lossy(&o.stderr).replace('\r', "");
        assert_eq!(o.status.code(), Some(0), "{tree}");
        let made: usize = tree.split("made ").nth(1).unwrap().split('"').next().unwrap().parse().unwrap();
        assert!(made < 40, "{made} rows made\n{tree}");
        tree
    };
    let tree = rows(&[]);
    // 36 high and 4 apart, between a head and a foot of 30.
    assert!(tree.contains("button \"row 1\" at 10,90 size 280x36") && tree.contains("text \"Foot\" at 10,400050"), "{tree}");
    let tree = rows(&["--scroll", "list=100000", "--click", "row 2500", "--scroll", "list=-100000"]);
    assert!(tree.contains("picked 2500") && tree.contains("button \"row 0\" at 10,50"), "{tree}");
    let tree = rows(&["--scroll", "Head=99999999"]);
    assert!(tree.contains("\"row 9999\"") && tree.contains("text \"Foot\" at 10,324"), "{tree}");
}

#[cfg(windows)]
#[test]
fn songs_play_and_tell_about_themselves() {
    // A quiet WAV file of three seconds, with tags and a cover.
    let frame = |id: &str, d: &[u8]| [id.as_bytes(), &(d.len() as u32).to_be_bytes(), &[0, 0], d].concat();
    let words = |s: &str| [&[1, 0xff, 0xfe][..], &s.encode_utf16().flat_map(|c| c.to_le_bytes()).collect::<Vec<_>>()].concat();
    let body = [
        frame("TIT2", &words("夜の港")), frame("TPE1", &words("Zoë")), frame("TALB", b"\0Tides"), frame("TRCK", b"\x004/9"),
        frame("APIC", &[b"\0image/png\0\x03\0", &std::fs::read("tests/ramp.png").unwrap()[..]].concat()),
    ].concat();
    let n = body.len() as u32;
    let mut tags = [b"ID3\x03\0\0", &[(n >> 21) as u8 & 127, (n >> 14) as u8 & 127, (n >> 7) as u8 & 127, n as u8 & 127][..], &body].concat();
    if tags.len() % 2 == 1 { tags.push(0) }
    let chunk = |id: &str, d: &[u8]| [id.as_bytes(), &(d.len() as u32).to_le_bytes(), d].concat();
    let format = [1u16, 1, 8000, 0, 16000, 0, 2, 16].iter().flat_map(|v| v.to_le_bytes()).collect::<Vec<_>>();
    let inside = [b"WAVE".to_vec(), chunk("fmt ", &format), chunk("data", &vec![0; 48000]), chunk("id3 ", &tags)].concat();
    let dir = std::env::temp_dir().join(format!("rev-sound-{}-é夜", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let song = dir.join("夜.wav");
    std::fs::write(&song, chunk("RIFF", &inside)).unwrap();
    let sound = |steps: &[&str]| {
        let o = Command::new(env!("CARGO_BIN_EXE_rev")).args(["inspect", "--checked"]).arg("tests/sound.rev").args(steps)
            .env("REV_SONG", &song).output().unwrap();
        let text = |b: &[u8]| String::from_utf8_lossy(b).replace('\r', "");
        assert_eq!(o.status.code(), Some(0), "{}", text(&o.stderr));
        (text(&o.stdout), text(&o.stderr))
    };
    let (out, tree) = sound(&["--pick", dir.to_str().unwrap(), "--wait", "1000", "--click", "Pause", "--wait", "1000"]);
    let want = format!("title=夜の港\nartist=Zoë\nalbum=Tides\ntrack=4\nseconds=3\ncover=yes\nmissing false true\nfolder {}\nplay true 3.0\n", dir.display());
    assert_eq!(out, want);
    assert!(tree.contains("\"at 10 false false\""), "{tree}");
    let (out, tree) = sound(&["--click", "Pause", "--click", "Seek", "--click", "Resume", "--wait", "500"]);
    assert!(out.contains("folder none") && tree.contains("\"at 20 true false\""), "{tree}");
    let (_, tree) = sound(&["--wait", "3500"]);
    assert!(tree.contains("\"at 30 false true\""), "{tree}");
    let _ = std::fs::remove_dir_all(&dir);
}

#[test]
fn stopping_a_loop_redraws_it() {
    let file = std::env::temp_dir().join(format!("rev-loop-{}.rev", std::process::id()));
    std::fs::write(&file, "fn main() {\n    var on = true\n    app(\"a\", width: 200, height: 200) {\n        stack(width: 60, height: 20, fill: 0xff0000) { if on { loop(x: 90, time: 1000) } }\n        on tick(500) { on = false }\n    }\n}\n").unwrap();
    // Compares every partly redrawn picture with a complete one.
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).arg("inspect").arg(&file).args(["--wait", "900"]).output().unwrap();
    let _ = std::fs::remove_file(&file);
    assert_eq!(o.status.code(), Some(0), "{}", String::from_utf8_lossy(&o.stderr));
}

#[test]
fn editors_get_words_and_errors() {
    use std::io::Write;
    let o = Command::new(env!("CARGO_BIN_EXE_rev")).arg("words").output().unwrap();
    let words = String::from_utf8_lossy(&o.stdout);
    assert!(words.contains("\"audio_play\"") && words.contains("\"slider\"") && words.contains("\"right_click\""), "{words}");
    let mut p = Command::new(env!("CARGO_BIN_EXE_rev")).args(["check", "--json", "--stdin", "unsaved.rev"])
        .stdin(std::process::Stdio::piped()).stdout(std::process::Stdio::piped()).stderr(std::process::Stdio::piped()).spawn().unwrap();
    p.stdin.take().unwrap().write_all(b"fn main() {\n    print(nope)\n}\n").unwrap();
    let o = p.wait_with_output().unwrap();
    let text = format!("{}{}", String::from_utf8_lossy(&o.stdout), String::from_utf8_lossy(&o.stderr));
    assert!(text.contains("nope") && text.contains("\"line\":2"), "{text}");
}

#[test]
fn properties_take_an_if() {
    let file = std::env::temp_dir().join(format!("rev-if-{}.rev", std::process::id()));
    std::fs::write(&file, "fn main() {\n    var on = false\n    app(\"a\", width: 300, height: 120) {\n        column(width: 200, height: 40, fill: if on { 0xff0000 } else { none }, align: if on { end } else { start }) {\n            text(\"hi\", width: if on { 20 } else { 14.5 })\n        }\n        button(\"Flip\") { on click { on = not on } }\n    }\n}\n").unwrap();
    let run = |steps: &[&str]| {
        let o = Command::new(env!("CARGO_BIN_EXE_rev")).arg("inspect").arg(&file).args(steps).output().unwrap();
        String::from_utf8_lossy(&o.stderr).replace('\r', "")
    };
    let (off, on) = (run(&[]), run(&["--click", "Flip"]));
    std::fs::write(&file, "fn main() {\n    app(\"a\") {\n        column(align: if true { end } else { middle }) { }\n    }\n}\n").unwrap();
    let wrong = run(&[]);
    let _ = std::fs::remove_file(&file);
    assert!(off.contains("text \"hi\" at 0,0") && on.contains("text \"hi\" at 180,0"), "{off}{on}");
    assert!(wrong.contains("`align` must be one of") && wrong.contains(".rev:3:46"), "{wrong}");
}

//! The `rev` command.

mod ast;
mod builtins;
mod check;
mod codegen;
mod diag;
mod font;
mod hir;
mod lexer;
mod live;
mod names;
mod own;
mod packages;
mod parser;
mod parts;
mod prove;
mod ui;

use diag::{Diag, Source, Span};
use std::path::{Path, PathBuf};
use std::process::{exit, Command};

const USAGE: &str = "\
REV compiler by Zwtzy

  rev new <directory> [--app]    create a small project, or one with a window
  rev add <user/repo>[@version] fetch a package; alone, fetches all in rev.packages
  rev doctor                    check host and C toolchain
  rev --version                 print compiler version

  rev run <file.rev> [args...]  build and run; args go to the program
  rev run --live <file.rev>     the same, and update the open app when you save the code
  rev build <file.rev> [-o out] build a native program
  rev test <file.rev>           run all `test \"...\" { ... }` blocks
  rev check [--json] <file.rev>          report errors only
  rev words                     list everything built in, as JSON for editors
  rev inspect <file.rev> [steps] print an app's layout without opening a window
  rev emit-c <file.rev>         print the generated C

Steps for inspect run in order, with simulated time:
  --click <label>  --hover <label>  --type <text>  --key <name>  --tab  --wait <ms>
  --right-click <label>  --double-click <label>  --drag <label>=<x>,<y>
  --scroll <label>=<distance>  the scroll that this is in
  --size <W>x<H>  window size     --shot <out.png>  save a picture at the end
  --pick <folder> answers pick_folder
  --state <file>  start with the variables in this file, and save them there at the end

`check --stdin` reads the text from standard input, for editors with unsaved files.

Options for run and build (for run, put them before the file):
  --debug     faster build, slower program, debug symbols
  --checked   testing aid: trap undefined behaviour, report leaks
  --freestanding  emit a kernel-linkable object with no hosted runtime
  --uefi      build an x86-64 EFI application with MinGW-w64
  --windowed  Windows GUI application without an extra console
  --native    tune for this CPU (-march=native -flto)
  -l <lib>    link a C library (can be given more than once)

Set REV_CC to choose the C compiler (default: gcc, then clang).";

fn main() {
    // Deeply nested programs recurse deeply here.
    let work = std::thread::Builder::new().stack_size(256 << 20).spawn(real_main).unwrap();
    exit(work.join().unwrap_or(70));
}

fn fail(msg: impl std::fmt::Display) -> i32 {
    eprintln!("rev: {msg}");
    2
}

fn real_main() -> i32 {
    let mut args = std::env::args().skip(1);
    let command = args.next().unwrap_or_default();
    match command.as_str() {
        "--version" | "-V" => {
            println!("REV {} by Zwtzy", env!("CARGO_PKG_VERSION"));
            return 0;
        }
        "new" => {
            let Some(dir) = args.next() else { return fail("expected a new directory name") };
            let app = match args.next().as_deref() {
                None => false,
                Some("--app") if args.next().is_none() => true,
                _ => return fail("give one directory name, then `--app` for a program with a window"),
            };
            if let Err(e) = std::fs::create_dir(&dir) {
                return fail(format!("cannot create {dir}: {e}"));
            }
            let file = Path::new(&dir).join("main.rev");
            let starter = if app { include_str!("starter.rev") } else { "fn double(x: int) -> int {\n    return x * 2\n}\n\ntest \"double\" {\n    assert(double(21) == 42)\n}\n\nfn main() {\n    print(\"Hello from REV\", double(21))\n}\n" };
            if let Err(e) = std::fs::write(&file, starter) {
                return fail(format!("cannot write {}: {e}", file.display()));
            }
            println!("rev run \"{}\"\nrev test \"{}\"", file.display(), file.display());
            return 0;
        }
        "add" => {
            let what = args.next();
            if args.next().is_some() { return fail("add one package at a time"); }
            return match packages::add(what.as_deref()) {
                Ok(()) => 0,
                Err(e) => fail(e),
            };
        }
        "words" => {
            println!("{}", words());
            return 0;
        }
        "doctor" => {
            println!("REV {} by Zwtzy | {} {}", env!("CARGO_PKG_VERSION"), std::env::consts::OS, std::env::consts::ARCH);
            let dir = std::env::temp_dir().join(format!("rev-doctor-{}", std::process::id()));
            if let Err(e) = std::fs::create_dir(&dir) { return fail(e); }
            let exe = dir.join(format!("probe{}", std::env::consts::EXE_SUFFIX));
            let result = compile_c("int main(void){return 0;}", "", &dir, &exe, false, false, false, false, &[])
                .and_then(|_| Command::new(&exe).status().map_err(|e| e.to_string()));
            let _ = std::fs::remove_dir_all(&dir);
            return match result {
                Ok(s) if s.success() => { println!("C compiler, linker and execution OK"); 0 }
                Ok(s) => fail(format!("probe exited with {s}")),
                Err(e) => fail(e),
            };
        }
        _ => {}
    }
    if !matches!(command.as_str(), "run" | "build" | "test" | "check" | "emit-c" | "inspect") {
        println!("{USAGE}");
        return if matches!(command.as_str(), "" | "help" | "--help" | "-h") { 0 } else { 2 };
    }
    let (mut file, mut out, mut debug, mut checked, mut native) = (None, None, false, false, false);
    let mut target = "host";
    let (mut json, mut stdin) = (false, false);
    let (mut windowed, mut live) = (false, false);
    let inspect = command == "inspect";
    let (mut steps, mut size, mut shot) = (String::new(), String::new(), None);
    let mut map = None;
    let mut libs = vec![];
    let mut passed = vec![];
    while let Some(a) = args.next() {
        match a.as_str() {
            _ if file.is_some() && (command == "run" || command == "test") => passed.push(a),
            "--tab" if inspect => steps.push_str("tab\n"),
            "--click" | "--right-click" | "--double-click" | "--drag" | "--scroll" | "--hover" | "--type" | "--key" | "--wait" | "--size" | "--shot" | "--pick" | "--state" if inspect => {
                let Some(v) = args.next() else { return fail(format!("`{a}` needs a value")) };
                match a.as_str() {
                    "--size" => size = v,
                    "--shot" => shot = Some(v),
                    // Read by the program, which starts with the same environment.
                    "--pick" => std::env::set_var("REV_INSPECT_PICK", v),
                    "--state" => { std::env::set_var("REV_INSPECT_STATE", v); live = true; }
                    _ => steps += &format!("{} {}\n", &a[2..], v.replace('\n', " ")),
                }
            }
            "--live" if command == "run" => live = true,
            "--json" if command == "check" => json = true,
            "--stdin" if command == "check" => stdin = true,
            "--freestanding" | "--uefi" => {
                if target != "host" || !matches!(command.as_str(), "build" | "emit-c") {
                    return fail("choose one OS target with build or emit-c");
                }
                target = if a == "--uefi" { "uefi" } else { "freestanding" };
            }
            "--windowed" if cfg!(windows) && command == "build" => windowed = true,
            "--windowed" => return fail("--windowed requires rev build on Windows"),
            "--debug" => debug = true,
            // For editors: writes what a debugger must know about the program.
            "--map" if command == "build" => match args.next() {
                Some(m) => { debug = true; map = Some(m); }
                None => return fail("`--map` needs a file name"),
            },
            "--checked" => checked = true,
            "--native" => native = true,
            "-l" => match args.next() {
                Some(l) => libs.push(l),
                None => return fail("`-l` needs a library name"),
            },
            "-o" => match args.next() {
                Some(o) => out = Some(PathBuf::from(o)),
                None => return fail("`-o` needs a file name"),
            },
            _ if a.starts_with('-') => return fail(format!("unknown option `{a}`")),
            _ if file.is_some() => return fail("give one source file"),
            _ => file = Some(a),
        }
    }
    let Some(file) = file else { return fail("give a source file, as in `rev run hello.rev`") };
    if live && !inspect {
        if !cfg!(windows) { return fail("`--live` works on Windows only for now"); }
        if debug || checked || native { return fail("`--live` cannot be combined with --debug, --checked or --native"); }
        return live::run(&file, &passed, &libs);
    }
    let text = match if stdin { std::io::read_to_string(std::io::stdin()) } else { std::fs::read_to_string(&file) } {
        Ok(t) => t,
        Err(e) if json => {
            let src = Source::new(file, String::new());
            println!("{}", src.json(&[Diag::new("E0002", Span {lo:0,hi:0}, e.to_string())]));
            return 2;
        }
        Err(e) => return fail(format!("cannot read {file}: {e}")),
    };
    let mut src = Source::new(file.replace('\\', "/"), text);
    let mut bundles = vec![];
    let prog = match analyse(&mut src, command == "test", &mut bundles) {
        Ok(p) => p,
        Err(mut diags) => {
            if json {
                diags.sort_by_key(|d| d.span.lo);
                println!("{}", src.json(&diags));
            } else {
                report(&src, diags);
            }
            return 1;
        }
    };
    if command == "check" {
        if json { println!("{}", src.json(&[])); }
        return 0;
    }
    if target != "host" {
        if checked || native || windowed || !libs.is_empty() {
            return fail("OS builds do not accept hosted flags, native tuning or libraries");
        }
        if prog.funcs[prog.main].ret != hir::Ty::Nothing {
            return fail("OS targets require fn main() with no result");
        }
        for f in &prog.funcs {
            for ty in f.locals.iter().map(|l| &l.ty).chain(std::iter::once(&f.ret)) {
                if !matches!(ty, hir::Ty::Int(_) | hir::Ty::Bool | hir::Ty::Nothing | hir::Ty::Array(..) | hir::Ty::Struct(_)) {
                    return fail(format!("OS target requires integer, boolean or fixed storage in {}", f.name));
                }
            }
        }
    }
    if inspect && !steps.lines().last().is_some_and(|l| l.starts_with("wait")) {
        steps += "wait 1000\n";
    }
    let proof = prove::prove(&prog);
    if cfg!(any(windows, target_os = "linux")) && target == "host" && matches!(command.as_str(), "run" | "test" | "inspect") && !(debug || checked || native) {
        let app = quick(&prog, &src, &proof, &mut bundles, &libs, inspect, live).map(|a| a.0);
        if std::env::var("REV_PARTS").is_ok_and(|v| v == "only") { return app.is_none() as i32; }
        if let Some(app) = app {
            return start(&app, &passed, inspect.then_some((steps, size)), shot);
        }
    }
    let mut c = if debug && target == "host" && !live {
        // An editor gets short names, which no debugger can misread, and knows the real ones.
        let files: Vec<String> = src.file_names().enumerate().map(|(i, n)| if map.is_some() { format!("rev-{i}.rev") } else {
            std::path::absolute(n).map_or(n.into(), |p| p.to_string_lossy().replace('\\', "/"))
        }).collect();
        let (c, about) = codegen::debuggable(&prog, &src, &proof, &files);
        if let Some(to) = &map {
            if let Err(e) = std::fs::write(to, about) { return fail(format!("cannot write {to}: {e}")); }
        }
        c
    } else {
        codegen::generate(&prog, &src, &proof, target, live)
    };
    if !cfg!(windows) && command != "emit-c" && c.contains("#define REV_SOUND\n") { return fail("playing sound works on Windows only for now"); }
    let mut files = String::new();
    let temp = std::env::temp_dir().join(format!("rev-{}", std::process::id()));
    if c.contains("#define REV_VIEW\n") {
        if command != "emit-c" {
            if let Err(e) = unpack_fonts(&mut bundles, &temp) { return fail(e); }
        }
        files = bundle_c(&bundles);
        c = c.replace("/* REV_BUNDLES */", &files);
    }
    if inspect {
        if !c.contains("#define REV_VIEW\n") {
            return fail("there is no `app` in this program to inspect");
        }
        c.insert_str(0, "#define REV_INSPECT\n");
    }
    if command == "emit-c" {
        print!("{c}");
        return 0;
    }
    if let Err(e) = std::fs::create_dir_all(&temp) {
        return fail(format!("cannot create {}: {e}", temp.display()));
    }
    let exe = if command == "run" || command == "test" || inspect {
        temp.join(format!("program{}", std::env::consts::EXE_SUFFIX))
    } else {
        out.unwrap_or_else(|| Path::new(&file).with_extension(match target { "uefi" => "efi", "freestanding" => "o", _ => std::env::consts::EXE_EXTENSION }))
    };
    let built = if target == "host" {
        compile_c(&c, &files, &temp, &exe, debug, checked, native, windowed, &libs)
    } else {
        compile_system(&c, &temp, &exe, target, debug)
    };
    let code = match built {
        Err(e) => fail(e),
        Ok(()) if command == "build" => 0,
        Ok(()) => start(&exe, &passed, inspect.then_some((steps, size)), shot),
    };
    let _ = std::fs::remove_dir_all(&temp);
    code
}

fn report(src: &Source, mut diags: Vec<Diag>) {
    diags.sort_by_key(|d| d.span.lo);
    for d in &diags {
        eprintln!("{}", src.render(d));
    }
    eprintln!("{} error{}", diags.len(), if diags.len() == 1 { "" } else { "s" });
}

/// Builds from parts, compiling only what changed. Gives the program and whether it
/// has an `app`, or `None` if it has to be built the ordinary way.
fn quick(prog: &hir::Program, src: &Source, proof: &prove::ProgramProof, bundles: &mut [(String, PathBuf)], libs: &[String], inspect: bool, live: bool) -> Option<(PathBuf, bool)> {
    let temp = std::env::temp_dir().join(format!("rev-{}", std::process::id()));
    let code = codegen::pieces(prog, src, proof, "host", true, live, false).ok().filter(|c| !inspect || !c.view.is_empty())?;
    let mut link: Vec<String> = system_libs(&code.defs).iter().map(|l| l.to_string()).collect();
    link.extend(libs.iter().map(|l| format!("-l{l}")));
    let cc = std::env::var("REV_CC").ok();
    let ready = if cc.is_none() { own_gcc().and_then(|_| Some(std::env::current_exe().ok()?.parent()?.join("engine"))) } else { None };
    let cc = cc.or_else(own_gcc).unwrap_or_else(|| "gcc".into());
    let given = bundles.to_vec();
    let app = parts::build(&cc, ready.as_deref(), &code, inspect, &link, !libs.is_empty(), &cache_dir()?, || parts::files_key(&given), || {
        unpack_fonts(bundles, &temp).ok()?;
        Some(bundle_c(bundles))
    });
    let _ = std::fs::remove_dir_all(&temp);
    Some((app?, !code.view.is_empty()))
}

/// Later stages run only if earlier ones found nothing wrong.
fn analyse(src: &mut Source, test_mode: bool, bundles: &mut Vec<(String, PathBuf)>) -> Result<hir::Program, Vec<Diag>> {
    let mut seen = std::collections::HashSet::new();
    let name = src.name.clone();
    let mut all = vec![names::Package::default()];
    parse_file(Path::new(&name), src, 0, &mut seen, bundles, &mut all, 0)?;
    let mut tree = names::merge(all)?;
    if test_mode {
        let tests = std::mem::take(&mut tree.tests);
        tree.funcs.retain(|f| f.name.name != "main");
        let mut main_body = vec![];
        for (i, t) in tests.into_iter().enumerate() {
            let fn_name = format!("__rev_test_{i}");
            let span = t.span;
            tree.funcs.push(ast::Func {
                is_extern: false,
                name: ast::Ident { name: fn_name.clone(), span },
                type_params: vec![],
                params: vec![],
                ret: None,
                body: t.body,
                end: t.end,
            });
            main_body.push(ast::Stmt {
                kind: ast::StmtKind::Expr(ast::Expr {
                    kind: ast::ExprKind::Call {
                        name: ast::Ident { name: fn_name, span },
                        type_args: vec![],
                        args: vec![],
                        method: false,
                    },
                    span,
                }),
                span,
            });
            main_body.push(ast::Stmt {
                kind: ast::StmtKind::Expr(ast::Expr {
                    kind: ast::ExprKind::Call {
                        name: ast::Ident { name: "print".into(), span },
                        type_args: vec![],
                        args: vec![ast::Arg {
                            name: None,
                            is_mut: false,
                            expr: ast::Expr {
                                kind: ast::ExprKind::Str(vec![ast::StrPiece::Lit(format!("ok {}", t.name))]),
                                span,
                            },
                        }],
                        method: false,
                    },
                    span,
                }),
                span,
            });
        }
        let sp = Span { lo: 0, hi: 0 };
        tree.funcs.push(ast::Func {
            is_extern: false,
            name: ast::Ident { name: "main".into(), span: sp },
            type_params: vec![],
            params: vec![],
            ret: None,
            body: main_body,
            end: sp,
        });
    }
    let prog = check::check(&tree)?;
    let owner_errors = own::check(&prog);
    if owner_errors.is_empty() { Ok(prog) } else { Err(owner_errors) }
}

fn parse_file(
    path: &Path,
    src: &mut Source,
    start: usize,
    seen: &mut std::collections::HashSet<(usize, PathBuf)>,
    bundles: &mut Vec<(String, PathBuf)>,
    all: &mut Vec<names::Package>,
    me: usize,
) -> Result<(), Vec<Diag>> {
    if let Ok(canon) = std::fs::canonicalize(path) {
        if !seen.insert((me, canon)) {
            return Ok(());
        }
    }
    let (mut toks, mut lex_errors) = lexer::lex(&src.text[start..]);
    let shift = |s: &mut Span| { s.lo += start; s.hi += start };
    if !lex_errors.is_empty() {
        for d in &mut lex_errors {
            shift(&mut d.span);
            d.notes.iter_mut().for_each(|n| shift(&mut n.0));
        }
        return Err(lex_errors);
    }
    lexer::shift(&mut toks, start);
    let (mut tree, parse_errors) = parser::parse(toks);
    if !parse_errors.is_empty() {
        return Err(parse_errors);
    }
    let base = path.parent().unwrap_or_else(|| Path::new("."));
    for (name, span) in std::mem::take(&mut tree.bundles) {
        add_bundle(&name.replace('\\', "/"), &base.join(&name), bundles)
            .map_err(|e| vec![Diag::new("E0002", span, format!("cannot bundle `{name}`: {e}"))])?;
    }
    let imports = std::mem::take(&mut tree.imports);
    let own = &mut all[me].tree;
    own.structs.extend(tree.structs);
    own.enums.extend(tree.enums);
    own.funcs.extend(tree.funcs);
    own.tests.extend(tree.tests);
    for (rel, span) in imports {
        let (mut target, mut to) = (base.join(&rel), me);
        if target.extension().is_none() {
            target.set_extension("rev");
            if !target.is_file() {
                if let Some(p) = packages::find(base, &rel) {
                    let home = p.parent().and_then(|d| std::fs::canonicalize(d).ok()).unwrap_or_default();
                    to = all.iter().position(|a| a.home == home && !a.name.is_empty()).unwrap_or_else(|| {
                        // Only code names a package, so there a `-` is written as `_`.
                        let mut name = rel.replace('-', "_");
                        while all.iter().any(|a| a.name == name) { name.push('_'); }
                        all.push(names::Package { name, home, ..Default::default() });
                        all.len() - 1
                    });
                    target = p;
                }
            }
        }
        let text = std::fs::read_to_string(&target).map_err(|e| {
            let d = Diag::new("E0002", span, format!("cannot import `{}`: {e}", target.display()));
            vec![d.help("a package comes with `rev add user/repo`, and `rev add` alone fetches those in rev.packages")]
        })?;
        let start = src.add(target.to_string_lossy().replace('\\', "/"), &text);
        if to != me && !all[me].uses.contains(&to) { all[me].uses.push(to); }
        parse_file(&target, src, start, seen, bundles, all, to)?;
    }
    Ok(())
}

/// Collects a file, or every file of a folder, under the name the program uses.
fn add_bundle(name: &str, path: &Path, out: &mut Vec<(String, PathBuf)>) -> std::io::Result<()> {
    if path.is_dir() {
        let mut inside = std::fs::read_dir(path)?.collect::<Result<Vec<_>, _>>()?;
        inside.sort_by_key(|e| e.file_name());
        for e in inside {
            add_bundle(&format!("{}/{}", name.trim_end_matches('/'), e.file_name().to_string_lossy()), &e.path(), out)?;
        }
    } else {
        std::fs::File::open(path)?;
        let path = std::path::absolute(path)?;
        match out.iter().find(|b| b.0 == name) {
            None => out.push((name.into(), path)),
            Some(b) if std::fs::canonicalize(&b.1)? == std::fs::canonicalize(&path)? || std::fs::read(&b.1)? == std::fs::read(&path)? => {}
            Some(b) => return Err(std::io::Error::other(format!("{} already has that name, from another package or file", b.1.display()))),
        }
    }
    Ok(())
}

/// The assembler copies the files in, so the C compiler never has to read them.
fn bundle_c(list: &[(String, PathBuf)]) -> String {
    let (mut data, mut table) = (String::new(), String::new());
    for (i, (name, path)) in list.iter().enumerate() {
        let path = path.to_string_lossy().replace('\\', "/").replace('"', "\\\"");
        data += &format!(
            "__asm__(\".section {}\\n.balign 16\\n.globl rvb{i}\\nrvb{i}:\\n.incbin \\\"{path}\\\"\\n.globl rve{i}\\nrve{i}:\\n.byte 0\\n.text\\n\");\nextern const unsigned char rvb{i}[], rve{i}[];\n", parts::READ_ONLY.replace('"', "\\\""));
        table += &format!("{{{}, rvb{i}, rve{i}}}, ", codegen::c_string(name));
    }
    format!("{data}static const rvw_file rvw_files[] = {{{table}{{0}}}};\n")
}

/// Runs the finished program and gives its exit code.
fn start(exe: &Path, args: &[String], inspect: Option<(String, String)>, shot: Option<String>) -> i32 {
    let inspect = inspect.map(|(steps, size)| [("REV_INSPECT_STEPS", steps), ("REV_INSPECT_SIZE", size)]);
    match Command::new(exe).args(args).envs(inspect.into_iter().flatten()).envs(shot.map(|s| ("REV_INSPECT_SHOT", s))).status() {
        Ok(s) => s.code().unwrap_or(101),
        Err(e) => fail(format!("cannot start the program: {e}")),
    }
}

/// What an editor needs to suggest names, from the compiler's own tables.
fn words() -> String {
    fn show(t: &hir::Ty) -> String {
        match t {
            hir::Ty::Str => "str".into(),
            hir::Ty::Bool => "bool".into(),
            hir::Ty::Float(_) => "float".into(),
            hir::Ty::List(t) => format!("[{}]", show(t)),
            hir::Ty::Option(t) => format!("Option[{}]", show(t)),
            hir::Ty::Result(t) if **t == hir::Ty::Nothing => "Result".into(),
            hir::Ty::Result(t) => format!("Result[{}]", show(t)),
            _ => "int".into(),
        }
    }
    let list = |v: Vec<String>| format!("[{}]", v.join(","));
    let quote = |s: &str| format!("\"{s}\"");
    // Those starting with view_ are what `app` turns into, not for programs.
    let functions = builtins::NATIVES.iter().filter(|n| !n.name.starts_with("view_")).map(|n| {
        let ret = if n.ret == hir::Ty::Nothing { "null".into() } else { quote(&show(&n.ret)) };
        format!(r#"{{"name":"{}","params":{},"returns":{ret}}}"#, n.name, list(n.params.iter().map(|p| quote(&show(p))).collect()))
    }).collect();
    let general = check::BUILTINS.iter().chain(check::MAP_OPS).map(|n| quote(n)).collect();
    format!(r#"{{"version":"{}","functions":{},"general":{},{}}}"#, env!("CARGO_PKG_VERSION"), list(functions), list(general), ui::words())
}

fn unpack_fonts(bundles: &mut [(String, PathBuf)], temp: &Path) -> Result<(), String> {
    // Programs read plain font files, so packed ones are unpacked here.
    for (i, (name, path)) in bundles.iter_mut().enumerate() {
        let low = name.to_ascii_lowercase();
        if low.ends_with(".woff2") || low.ends_with(".woff") {
            let data = std::fs::read(&*path).ok().and_then(|d| font::unpack(&d));
            let plain = temp.join(format!("font{i}.ttf"));
            let data = data.ok_or_else(|| format!("{name} is not a font Rev can read"))?;
            std::fs::create_dir_all(temp).and_then(|_| std::fs::write(&plain, data))
                .map_err(|e| format!("cannot write {}: {e}", plain.display()))?;
            *path = plain;
        }
    }
    Ok(())
}

/// The Windows libraries that a program's features need.
fn system_libs(code: &str) -> Vec<&'static str> {
    if !cfg!(windows) { return vec!["-lm", "-lpthread", "-ldl"]; }
    let table: [(&str, &[&str]); 8] = [
        ("NET", &["-lws2_32"]), ("DRAW", &["-lgdiplus"]), ("SURFACE", &["-lmsimg32"]), ("VIEW", &["-luser32", "-lgdi32", "-ladvapi32"]),
        ("IMAGES", &["-lwindowscodecs", "-lole32", "-lcomdlg32", "-luuid"]), ("UI", &["-luser32", "-lgdi32", "-lwinmm"]),
        ("SOUND", &["-lole32"]), ("PICK", &["-lole32", "-luser32"]),
    ];
    table.iter().filter(|(flag, _)| code.contains(&format!("#define REV_{flag}\n"))).flat_map(|t| t.1).copied().collect()
}

/// Where compiled parts are kept between builds.
fn cache_dir() -> Option<PathBuf> {
    std::env::var_os("REV_CACHE").map(PathBuf::from).or_else(|| {
        if cfg!(windows) { return Some(PathBuf::from(std::env::var_os("LOCALAPPDATA")?).join("rev/cache")); }
        let home = std::env::var_os("XDG_CACHE_HOME").filter(|v| !v.is_empty()).map(PathBuf::from);
        Some(home.or_else(|| Some(PathBuf::from(std::env::var_os("HOME")?).join(".cache")))?.join("rev"))
    })
}

/// The compiled drawing engine, from an earlier build if there is one.
/// `None` if this C compiler does not exist.
fn engine_object(cc: &str, code: &str, temp: &Path) -> Result<Option<PathBuf>, String> {
    use std::hash::{Hash, Hasher};
    const FLAGS: &[&str] = &["-c", "-O3", "-std=gnu11", "-w", "-ffp-contract=off", "-fno-math-errno", "-fno-asynchronous-unwind-tables",
        "-fno-ident", "-ffunction-sections", "-fdata-sections"];
    let version = match Command::new(cc).arg("--version").output() {
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
        Err(e) => return Err(format!("cannot run {cc}: {e}")),
        Ok(o) => o.stdout,
    };
    let hash = |salt: u8| {
        let mut h = std::hash::DefaultHasher::new();
        (salt, &version, FLAGS, code).hash(&mut h);
        h.finish()
    };
    let name = format!("{:016x}{:016x}.o", hash(0), hash(1));
    let ready = std::env::current_exe().ok().and_then(|p| Some(p.parent()?.join("engine")));
    let cache = cache_dir();
    for dir in [&ready, &cache].into_iter().flatten() {
        if dir.join(&name).is_file() {
            return Ok(Some(dir.join(name)));
        }
    }
    let (source, object) = (temp.join("engine.c"), temp.join("engine.o"));
    std::fs::write(&source, code).map_err(|e| format!("cannot write {}: {e}", source.display()))?;
    let o = Command::new(cc).args(FLAGS).arg(&source).arg("-o").arg(&object).output().map_err(|e| format!("cannot run {cc}: {e}"))?;
    if !o.status.success() {
        return Err(format!("the C compiler failed on Rev's own drawing code. This is a bug in Rev.\n{}", String::from_utf8_lossy(&o.stderr)));
    }
    // Keeping it only saves time, so nothing here may fail the build.
    if let Some(dir) = cache {
        let part = dir.join(format!("{name}.{}", std::process::id()));
        let _ = std::fs::create_dir_all(&dir);
        if std::fs::copy(&object, &part).is_err() || std::fs::rename(&part, dir.join(&name)).is_err() {
            let _ = std::fs::remove_file(&part);
        }
        let mut old: Vec<_> = std::fs::read_dir(&dir).into_iter().flatten().flatten()
            .filter(|e| e.path().extension().is_some_and(|x| x == "o"))
            .filter_map(|e| Some((e.metadata().ok()?.modified().ok()?, e.path()))).collect();
        old.sort();
        for (_, p) in old.iter().rev().skip(12) { let _ = std::fs::remove_file(p); }
    }
    Ok(Some(object))
}

/// The GCC that comes with the portable download, next to `rev` itself.
fn own_gcc() -> Option<String> {
    let gcc = std::env::current_exe().ok()?.parent()?.join("toolchain/bin/gcc.exe");
    gcc.is_file().then(|| gcc.to_string_lossy().into_owned())
}

fn compile_c(code: &str, files: &str, temp: &Path, exe: &Path, debug: bool, checked: bool, native: bool, windowed: bool, libs: &[String]) -> Result<(), String> {
    let web = code.contains("#define REV_WEBVIEW\n");
    let sdk = std::env::var_os("REV_WEBVIEW2_SDK").map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from("target/wv/build/native"));
    if web && !sdk.join("include/WebView2.h").is_file() {
        return Err("WebView2 SDK missing. Set REV_WEBVIEW2_SDK to its build/native directory.".into());
    }
    let c_file = temp.join("program.c");
    let parts = if checked || native { None } else { codegen::split(code, files) };
    let text = parts.as_ref().map_or(code, |p| &p.1);
    std::fs::write(&c_file, text).map_err(|e| format!("cannot write {}: {e}", c_file.display()))?;
    let own = own_gcc();
    let choices = match std::env::var("REV_CC") {
        Ok(cc) => vec![cc],
        Err(_) => own.iter().cloned().chain(["gcc".into(), "clang".into()]).collect(),
    };
    for cc in &choices {
        let engine = match &parts {
            None => None,
            Some(p) => match engine_object(cc, &p.0, temp)? {
                Some(o) => Some(o),
                None => continue,
            },
        };
        let mut cmd = Command::new(cc);
        cmd.arg(&c_file).args(&engine).arg("-o").arg(exe).args(["-std=gnu11", "-w", "-ffp-contract=off", "-fno-math-errno"]);
        cmd.args(if debug {
            &["-O0", "-g"][..]
        } else {
            &["-O3", "-s", "-fno-asynchronous-unwind-tables", "-fno-ident", "-ffunction-sections", "-fdata-sections"][..]
        });
        if !debug && !cfg!(target_os = "macos") {
            cmd.arg("-Wl,--gc-sections");
        }
        if native && !debug {
            cmd.arg("-march=native");
            // The portable GCC leaves this out, and a single file gains little from it.
            if own.as_ref() != Some(cc) { cmd.arg("-flto"); }
        }
        if checked {
            cmd.args(["-DREV_CHECKED", "-fsanitize=undefined", "-fsanitize-trap=undefined"]);
        }
        if cfg!(windows) {
            cmd.arg("-static");
            if windowed { cmd.arg("-mwindows"); }
            if web {
                cmd.arg("-I").arg(sdk.join("include")).arg(sdk.join("x64/WebView2Loader.dll"))
                    .args(["-lole32", "-lshell32", "-luuid"]);
            }
        } else {
            cmd.arg("-fstack-clash-protection");
        }
        cmd.args(system_libs(code));
        for lib in libs {
            cmd.arg(format!("-l{lib}"));
        }
        match cmd.output() {
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(e) => return Err(format!("cannot run {cc}: {e}")),
            Ok(o) if o.status.success() => {
                if web {
                    let dll = sdk.join("x64/WebView2Loader.dll");
                    let dest = exe.with_file_name("WebView2Loader.dll");
                    if dest.exists() {
                        if std::fs::read(&dest).ok() != std::fs::read(&dll).ok() {
                            return Err("different WebView2Loader.dll already exists in output directory".into());
                        }
                    } else {
                        std::fs::copy(dll, dest).map_err(|e| e.to_string())?;
                    }
                }
                return Ok(());
            }
            Ok(o) => {
                let text = String::from_utf8_lossy(&o.stderr);
                return Err(format!("the C compiler failed. If the output file is not in use, this is a bug in Rev, not in your program.\n{text}"));
            }
        }
    }
    Err(format!("no C compiler found (tried {}). Install GCC or Clang, or set REV_CC", choices.join(", ")))
}

fn compile_system(code: &str, temp: &Path, exe: &Path, target: &str, debug: bool) -> Result<(), String> {
    let source = temp.join("system.c");
    std::fs::write(&source, code).map_err(|e| e.to_string())?;
    let mut cc = Command::new(std::env::var("REV_CC").ok().or_else(own_gcc).unwrap_or_else(|| "gcc".into()));
    cc.arg(&source).arg("-o").arg(exe).args([
        "-std=gnu11", "-ffreestanding", "-fno-builtin", "-nostdlib", "-fno-stack-protector",
        "-fno-asynchronous-unwind-tables", "-mno-red-zone", "-Werror=implicit-function-declaration",
        "-Werror=incompatible-pointer-types", "-fno-ident",
    ]);
    if debug { cc.args(["-Og", "-g"]); } else { cc.arg("-O2"); }
    if target == "uefi" {
        cc.args(["-Wl,--subsystem,10", "-Wl,--entry,efi_main", "-Wl,--enable-reloc-section",
                 "-Wl,--image-base,0x100000", "-Wl,--disable-auto-import"]);
        if !debug { cc.arg("-s"); }
    } else {
        cc.args(["-c", "-mgeneral-regs-only"]);
    }
    let output = cc.output().map_err(|e| format!("cannot start OS toolchain: {e}"))?;
    if !output.status.success() {
        return Err(format!("{target} build failed. Hosted APIs are unavailable.\n{}", String::from_utf8_lossy(&output.stderr)));
    }
    Ok(())
}

//! The `rev` command.

mod ast;
mod builtins;
mod check;
mod codegen;
mod diag;
mod hir;
mod lexer;
mod own;
mod parser;
mod prove;

use diag::{Diag, Source, Span};
use std::path::{Path, PathBuf};
use std::process::{exit, Command};

const USAGE: &str = "\
REV compiler by Zwtzy

  rev new <directory>           create a starter with a runnable test
  rev doctor                    check host and C toolchain
  rev --version                 print compiler version

  rev run <file.rev> [args...]  build and run; args go to the program
  rev build <file.rev> [-o out] build a native program
  rev test <file.rev>           run all `test \"...\" { ... }` blocks
  rev check <file.rev>          report errors only
  rev emit-c <file.rev>         print the generated C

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
            if args.next().is_some() { return fail("give one directory name"); }
            if let Err(e) = std::fs::create_dir(&dir) {
                return fail(format!("cannot create {dir}: {e}"));
            }
            let file = Path::new(&dir).join("main.rev");
            let starter = "fn double(x: int) -> int {\n    return x * 2\n}\n\ntest \"double\" {\n    assert(double(21) == 42)\n}\n\nfn main() {\n    print(\"Hello from REV\", double(21))\n}\n";
            if let Err(e) = std::fs::write(&file, starter) {
                return fail(format!("cannot write {}: {e}", file.display()));
            }
            println!("rev run \"{}\"\nrev test \"{}\"", file.display(), file.display());
            return 0;
        }
        "doctor" => {
            println!("REV {} by Zwtzy | {} {}", env!("CARGO_PKG_VERSION"), std::env::consts::OS, std::env::consts::ARCH);
            let dir = std::env::temp_dir().join(format!("rev-doctor-{}", std::process::id()));
            if let Err(e) = std::fs::create_dir(&dir) { return fail(e); }
            let exe = dir.join(format!("probe{}", std::env::consts::EXE_SUFFIX));
            let result = compile_c("int main(void){return 0;}", &dir, &exe, false, false, false, false, &[])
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
    if !matches!(command.as_str(), "run" | "build" | "test" | "check" | "emit-c") {
        println!("{USAGE}");
        return if matches!(command.as_str(), "" | "help" | "--help" | "-h") { 0 } else { 2 };
    }
    let (mut file, mut out, mut debug, mut checked, mut native) = (None, None, false, false, false);
    let mut target = "host";
    let mut windowed = false;
    let mut libs = vec![];
    let mut passed = vec![];
    while let Some(a) = args.next() {
        match a.as_str() {
            _ if file.is_some() && (command == "run" || command == "test") => passed.push(a),
            "--freestanding" | "--uefi" => {
                if target != "host" || !matches!(command.as_str(), "build" | "emit-c") {
                    return fail("choose one OS target with build or emit-c");
                }
                target = if a == "--uefi" { "uefi" } else { "freestanding" };
            }
            "--windowed" if cfg!(windows) && command == "build" => windowed = true,
            "--windowed" => return fail("--windowed requires rev build on Windows"),
            "--debug" => debug = true,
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
    let text = match std::fs::read_to_string(&file) {
        Ok(t) => t,
        Err(e) => return fail(format!("cannot read {file}: {e}")),
    };
    let src = Source::new(file.replace('\\', "/"), text);
    let prog = match analyse(&src, command == "test") {
        Ok(p) => p,
        Err(mut diags) => {
            diags.sort_by_key(|d| d.span.lo);
            for d in &diags {
                eprintln!("{}", src.render(d));
            }
            let s = if diags.len() == 1 { "" } else { "s" };
            eprintln!("{} error{s}", diags.len());
            return 1;
        }
    };
    if command == "check" {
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
    let proof = prove::prove(&prog);
    let c = codegen::generate(&prog, &src, &proof, target);
    if command == "emit-c" {
        print!("{c}");
        return 0;
    }
    let temp = std::env::temp_dir().join(format!("rev-{}", std::process::id()));
    if let Err(e) = std::fs::create_dir_all(&temp) {
        return fail(format!("cannot create {}: {e}", temp.display()));
    }
    let exe = if command == "run" || command == "test" {
        temp.join(format!("program{}", std::env::consts::EXE_SUFFIX))
    } else {
        out.unwrap_or_else(|| Path::new(&file).with_extension(match target { "uefi" => "efi", "freestanding" => "o", _ => std::env::consts::EXE_EXTENSION }))
    };
    let built = if target == "host" {
        compile_c(&c, &temp, &exe, debug, checked, native, windowed, &libs)
    } else {
        compile_system(&c, &temp, &exe, target, debug)
    };
    let code = match built {
        Err(e) => fail(e),
        Ok(()) if command == "build" => 0,
        Ok(()) => match Command::new(&exe).args(&passed).status() {
            Ok(s) => s.code().unwrap_or(101),
            Err(e) => fail(format!("cannot start the program: {e}")),
        },
    };
    let _ = std::fs::remove_dir_all(&temp);
    code
}

/// Later stages run only if earlier ones found nothing wrong.
fn analyse(src: &Source, test_mode: bool) -> Result<hir::Program, Vec<Diag>> {
    let mut seen = std::collections::HashSet::new();
    let mut tree = parse_file(Path::new(&src.name), src, &mut seen)?;
    let _ = &mut tree.imports;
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
    src: &Source,
    seen: &mut std::collections::HashSet<PathBuf>,
) -> Result<ast::Program, Vec<Diag>> {
    if let Ok(canon) = std::fs::canonicalize(path) {
        if !seen.insert(canon) {
            return Ok(ast::Program::default());
        }
    }
    let (toks, lex_errors) = lexer::lex(&src.text);
    if !lex_errors.is_empty() {
        return Err(lex_errors);
    }
    let (mut tree, parse_errors) = parser::parse(toks);
    if !parse_errors.is_empty() {
        return Err(parse_errors);
    }
    let base = path.parent().unwrap_or_else(|| Path::new("."));
    let imports = std::mem::take(&mut tree.imports);
    for (rel, span) in imports {
        let mut target = base.join(&rel);
        if target.extension().is_none() {
            target.set_extension("rev");
        }
        let text = std::fs::read_to_string(&target).map_err(|e| {
            vec![Diag::new("E0002", span, format!("cannot import `{}`: {e}", target.display()))]
        })?;
        let child_src = Source::new(target.to_string_lossy().replace('\\', "/"), text);
        let child = parse_file(&target, &child_src, seen).map_err(|diags| {
            for d in &diags {
                eprintln!("{}", child_src.render(d));
            }
            diags
        })?;
        tree.structs.extend(child.structs);
        tree.enums.extend(child.enums);
        tree.funcs.extend(child.funcs);
        tree.tests.extend(child.tests);
    }
    Ok(tree)
}

fn compile_c(code: &str, temp: &Path, exe: &Path, debug: bool, checked: bool, native: bool, windowed: bool, libs: &[String]) -> Result<(), String> {
    let c_file = temp.join("program.c");
    std::fs::write(&c_file, code).map_err(|e| format!("cannot write {}: {e}", c_file.display()))?;
    let choices = match std::env::var("REV_CC") {
        Ok(cc) => vec![cc],
        Err(_) => vec!["gcc".into(), "clang".into()],
    };
    for cc in &choices {
        let mut cmd = Command::new(cc);
        cmd.arg(&c_file).arg("-o").arg(exe).args(["-std=gnu11", "-w", "-ffp-contract=off", "-fno-math-errno"]);
        cmd.args(if debug {
            &["-O0", "-g"][..]
        } else {
            &["-O3", "-s", "-fno-asynchronous-unwind-tables", "-fno-ident", "-ffunction-sections", "-fdata-sections"][..]
        });
        if !debug && !cfg!(target_os = "macos") {
            cmd.arg("-Wl,--gc-sections");
        }
        if native && !debug {
            cmd.args(["-march=native", "-flto"]);
        }
        if checked {
            cmd.args(["-DREV_CHECKED", "-fsanitize=undefined", "-fsanitize-trap=undefined"]);
        }
        if cfg!(windows) {
            cmd.arg("-static");
            if windowed { cmd.arg("-mwindows"); }
            if code.contains("#define REV_NET\n") {
                cmd.arg("-lws2_32");
            }
            if code.contains("#define REV_IMAGES\n") {
                cmd.args(["-lwindowscodecs", "-lole32", "-lcomdlg32", "-luuid"]);
            }
            if code.contains("#define REV_UI\n") {
                cmd.args(["-luser32", "-lgdi32", "-lwinmm"]);
            }
        } else {
            cmd.args(["-fstack-clash-protection", "-lm", "-lpthread"]);
        }
        for lib in libs {
            cmd.arg(format!("-l{lib}"));
        }
        match cmd.output() {
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => continue,
            Err(e) => return Err(format!("cannot run {cc}: {e}")),
            Ok(o) if o.status.success() => return Ok(()),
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
    let mut cc = Command::new(std::env::var("REV_CC").unwrap_or_else(|_| "gcc".into()));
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

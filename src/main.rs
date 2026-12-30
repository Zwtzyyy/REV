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
Rev compiler 0.1

  rev run <file.rev> [args...]  build and run; args go to the program
  rev build <file.rev> [-o out] build a native program
  rev test <file.rev>           run all `test \"...\" { ... }` blocks
  rev check <file.rev>          report errors only
  rev emit-c <file.rev>         print the generated C

Options for run and build (for run, put them before the file):
  --debug     faster build, slower program, debug symbols
  --checked   testing aid: trap undefined behaviour, report leaks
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
    if !matches!(command.as_str(), "run" | "build" | "test" | "check" | "emit-c") {
        println!("{USAGE}");
        return if matches!(command.as_str(), "" | "help" | "--help" | "-h") { 0 } else { 2 };
    }
    let (mut file, mut out, mut debug, mut checked, mut native) = (None, None, false, false, false);
    let mut libs = vec![];
    let mut passed = vec![];
    while let Some(a) = args.next() {
        match a.as_str() {
            _ if file.is_some() && (command == "run" || command == "test") => passed.push(a),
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
    let proof = prove::prove(&prog);
    let c = codegen::generate(&prog, &src, &proof);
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
        out.unwrap_or_else(|| Path::new(&file).with_extension(std::env::consts::EXE_EXTENSION))
    };
    let code = match compile_c(&c, &temp, &exe, debug, checked, native, &libs) {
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

fn compile_c(code: &str, temp: &Path, exe: &Path, debug: bool, checked: bool, native: bool, libs: &[String]) -> Result<(), String> {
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
            if code.contains("#define REV_NET\n") {
                cmd.arg("-lws2_32");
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

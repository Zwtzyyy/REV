"""Random testing. Usage: python tests/fuzz/fuzz.py [programs] [seed]

numbers: random arithmetic, compared with an exact model written here.
memory:  random programs that move, lend, clone and drop values. Those the
         compiler accepts must run without leaks, traps or crashes, and print
         what a model with plain Python lists prints.
"""
import copy, os, random, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
REV = ROOT / "target" / "release" / ("rev.exe" if os.name == "nt" else "rev")
TYPES = {f"{s}{b}": (b, s == "i") for s in "iu" for b in (8, 16, 32, 64)}


class Panic(Exception):
    pass


def bounds(t):
    b, signed = TYPES[t]
    return (-(1 << b - 1), (1 << b - 1) - 1) if signed else (0, (1 << b) - 1)


def wrap(v, t):
    b, signed = TYPES[t]
    v &= (1 << b) - 1
    return v - (1 << b) if signed and v >> (b - 1) else v


def fit(v, t):
    lo, hi = bounds(t)
    if not lo <= v <= hi:
        raise Panic
    return v


def apply(op, a, b, t):
    if op in "+-*":
        return fit({"+": a + b, "-": a - b, "*": a * b}[op], t)
    if op in ("+%", "-%", "*%"):
        return wrap({"+": a + b, "-": a - b, "*": a * b}[op[0]], t)
    if op in "/%":
        if b == 0:
            raise Panic
        q = abs(a) // abs(b) * (1 if (a < 0) == (b < 0) else -1)
        return fit(q, t) if op == "/" else a - q * b
    if op in ("<<", ">>"):
        if not 0 <= b < TYPES[t][0]:
            raise Panic
        return wrap(a << b, t) if op == "<<" else a >> b
    return {"&": a & b, "|": a | b, "^": a ^ b}[op]


def numbers(r):
    """Returns (source, expected lines, whether it ends in a panic)."""
    env = {}
    body = []

    def leaf(t):
        same = [v for v in env if env[v][0] == t]
        if same and r.random() < 0.7:
            v = r.choice(same)
            return v, lambda: env[v][1]
        lo, hi = bounds(t)
        n = r.choice([lo, hi, 0, 1, r.randint(max(lo, -9), 9), r.randint(lo, hi)])
        return f"{t}({n})", lambda: n

    def expr(t, d):
        k = r.random()
        if d == 0 or k < 0.2:
            return leaf(t)
        if k < 0.3:
            u = r.choice(list(TYPES))
            s, f = expr(u, d - 1)
            return f"{t}({s})", lambda: fit(f(), t)
        if k < 0.38:
            s, f = expr(t, d - 1)
            if TYPES[t][1] and r.random() < 0.5:
                return f"(-{s})", lambda: fit(-f(), t)
            return f"(~{s})", lambda: wrap(~f(), t)
        op = r.choice(["+", "-", "*", "/", "%", "+%", "-%", "*%", "&", "|", "^", "<<", ">>"])
        a, fa = expr(t, d - 1)
        if op in ("<<", ">>"):
            n = r.randint(-1, TYPES[t][0]) if r.random() < 0.1 else r.randint(0, TYPES[t][0] - 1)
            return f"({a} {op} {n})", lambda: apply(op, fa(), n, t)
        b, fb = expr(t, d - 1)

        def run():
            x = fa()
            return apply(op, x, fb(), t)

        return f"({a} {op} {b})", run

    want = []
    panics = False
    for i in range(40):
        t = r.choice(list(TYPES))
        s, f = expr(t, 3)
        try:
            v = f()
        except Panic:
            if i < 30:
                continue  # keep most programs running for a while
            panics = True
        body += [f"var v{i} = {s}", f"print(v{i})"]
        if panics:
            break
        env[f"v{i}"] = (t, v)
        want.append(str(v))
    return "\n".join(body), want, panics


HELPERS = """
struct Box { name: str, items: [str] }
fn take(own s: str) -> int { return s.len() }
fn give(s: str) -> str { return s + "g" }
fn same(own s: str) -> str { return s }
fn tail(mut l: [str], s: str) { l.push(s + "t") }
fn grow(mut s: str, l: [str]) { for x in l { s += x } }
fn wrap(own s: str) -> Option[str] { return some(s) }
fn check(bad: bool, own s: str) -> Result[str] {
    if bad { return error("no" + s) }
    return ok(s)
}
fn three(own a: str, b: str, own c: str) -> str { return a + b + c }
fn mix(own a: str, own b: str, bad: bool) -> Result[str] {
    let k = a + "k"
    var l = [k + "0"]
    l.push(three(k + "1", b + "", check(bad, b + "w")?))
    return ok(l.pop())
}
fn show(b: Box) -> str {
    var s = b.name + ":"
    for i in b.items { s += "{i}," }
    return s
}
"""


def memory(r):
    """Random statements; moves are tracked so that most programs compile."""
    out, want, names = [], [], [0]

    def new():
        names[0] += 1
        return f"x{names[0]}"

    def undo(env, old):
        """Forgets the effects of an expression that is not being used."""
        for v in env:
            env[v][1] = old[v][1]

    def text(env, d=2):
        """A `str` expression and its value. May move variables."""
        live = [v for v in env if env[v][0] == "s" and env[v][1] is not None]
        lists = [v for v in env if env[v][0] == "l" and env[v][1]]
        k = r.randrange(11) if d else 0
        if k == 1 and live:
            v = r.choice(live)
            val, env[v][1] = env[v][1], None
            return v, val
        if k == 2 and live:
            v = r.choice(live)
            return f"clone({v})", env[v][1]
        if k == 3 and lists:
            v = r.choice(lists)
            i = r.randrange(len(env[v][1]))
            return f"clone({v}[{i}])", env[v][1][i]
        if k == 4 and lists:
            v = r.choice(lists)
            return f"{v}.pop()", env[v][1].pop()
        if k in (5, 6):
            old = copy.deepcopy(env)
            a, x = text(env, d - 1)
            b, y = text(env, d - 1)
            # Borrowed operands must still be alive afterwards.
            if any(n in b and env[n][1] is None for n in [a] if n in env):
                undo(env, old)
                return '"z"', "z"
            return (f"({a} + {b})", x + y) if k == 5 else (f'"{{{a}}}-{{{b}}}"', f"{x}-{y}")
        if k == 7:
            a, x = text(env, d - 1)
            return f"give({a})", x + "g"
        if k == 8:
            a, x = text(env, d - 1)
            return f"same({a})", x
        if k == 9:
            a, x = text(env, d - 1)
            b, _ = text(env, d - 1)
            return f"wrap({a}).get_or({b})", x
        if k == 10:
            a, x = text(env, d - 1)
            b, y = text(env, d - 1)
            bad = r.random() < 0.5
            code = f'mix({a}, {b}, {str(bad).lower()}).get_or("e" + "f")'
            return code, "ef" if bad else f"{x}k1{y}{y}w"
        c = r.choice("abc") * r.randint(0, 3)
        return f'"{c}"', c

    def block(env, depth, n):
        code = []
        for _ in range(n):
            k = r.randrange(13)
            strs = [v for v in env if env[v][0] == "s"]
            live = [v for v in strs if env[v][1] is not None]
            lists = [v for v in env if env[v][0] == "l"]
            if k <= 1:
                s, val = text(env)
                v = new()
                code.append(f"var {v} = {s}")
                env[v] = ["s", val]
            elif k == 2:
                a, x = text(env)
                b, y = text(env)
                v = new()
                code.append(f"var {v} = [{a}, {b}]")
                env[v] = ["l", [x, y]]
            elif k == 3 and strs:
                s, val = text(env)
                v = r.choice(strs)
                code.append(f"{v} = {s}")
                env[v][1] = val
            elif k == 4 and live:
                old = copy.deepcopy(env)
                s, val = text(env)
                live = [v for v in live if env[v][1] is not None]
                if live:
                    v = r.choice(live)
                    code.append(f"{v} += {s}")
                    env[v][1] += val
                else:
                    undo(env, old)
            elif k == 5 and lists:
                s, val = text(env)
                v = r.choice(lists)
                code.append(f"{v}.push({s})")
                env[v][1].append(val)
            elif k == 6 and lists:
                old = copy.deepcopy(env)
                s, val = text(env)
                v = r.choice(lists)
                if env[v][1]:
                    i = r.randrange(len(env[v][1]))
                    code.append(f"{v}[{i}] = {s}")
                    env[v][1][i] = val
                else:
                    undo(env, old)
            elif k == 7 and lists and live:
                v, l = r.choice(live), r.choice(lists)
                if sum(map(len, env[l][1])) < 200:
                    code.append(f"tail(mut {l}, {v})\ngrow(mut {v}, {l})")
                    env[l][1].append(env[v][1] + "t")
                    env[v][1] += "".join(env[l][1])
            elif k == 8 and live:
                v = r.choice(live)
                code.append(f"print(take({v}))")
                want.append(str(len(env[v][1])))
                env[v][1] = None
            elif k == 9 and lists and live:
                v, l = r.choice(live), r.choice(lists)
                b = new()
                code.append(f"let {b} = Box(name: {v}, items: clone({l}))\nprint(show({b}))")
                want.append(env[v][1] + ":" + "".join(i + "," for i in env[l][1]))
                env[v][1] = None
            elif k == 10 and depth:
                # A block that may leave early; the untaken path is still checked.
                inner = copy.deepcopy(env)
                body = block(inner, depth - 1, r.randint(1, 6))
                hows = ["while true {\n%s\nbreak\n}", "if true {\n%s\n}"]
                if all(inner[n][1] is not None for n in env):
                    hows.append('for q in ["a" + "b"] {\n%s\n}')  # a move here would be rejected
                how = r.choice(hows)
                code.append(how.replace("q", new()) % body)
                for n in env:
                    env[n] = inner[n]
                    # A move inside makes the variable unusable until reassigned.
            elif k == 12 and depth:
                s, val = text(env)
                inner = copy.deepcopy(env)
                v, how = new(), r.choice(["", "own "])
                inner[v] = ["s", val]
                body = block(inner, depth - 1, r.randint(1, 4))
                code.append(f"match {how}wrap({s}) {{\nsome({v}) {{\nvar {v}_ = {v}\n{re.sub(rf'\b{v}\b', v + '_', body)}\n}}\nnone {{ }}\n}}")
                for n in env:
                    env[n] = inner[n]
            elif lists and k == 11:
                v = r.choice(lists)
                e = new()
                code.append(f"for {e} in {v} {{ print({e}) }}")
                want.extend(env[v][1])
            for v in env:
                if env[v][1] is not None and len(env[v][1]) > 3000:
                    code.append(f"{v} = []" if env[v][0] == "l" else f'{v} = ""')
                    env[v][1] = [] if env[v][0] == "l" else ""
        return "\n".join(code)

    main = block({}, 3, 40)
    return main, want, False


def program(cases):
    funcs = [f"fn case{i}() {{\n{c[0]}\n}}\n" for i, c in enumerate(cases)]
    calls = [f'print("case {i}")\ncase{i}()\n' for i in range(len(cases))]
    return HELPERS + "".join(funcs) + "fn main() {\n" + "".join(calls) + "}\n"


def rev(args, src):
    with tempfile.TemporaryDirectory() as d:
        f = Path(d) / "case.rev"
        f.write_text(src, encoding="utf-8")
        return subprocess.run([REV, *args, f], capture_output=True, text=True, encoding="utf-8")


def batch(kind, seeds):
    """Builds many cases into one program; at most the last one may panic."""
    make = {"numbers": numbers, "memory": memory}[kind]
    calm, wild, rejected = [], [], 0
    for seed in seeds:
        case = (*make(random.Random(seed)), seed)
        if kind == "memory":
            p = rev(["check"], program([case]))
            if p.returncode == 1 and "error[E03" in p.stderr:
                rejected += 1
                continue
        (wild if case[2] else calm).append(case)
    # The rest of the panicking cases run without their last value.
    calm += [("\n".join(src.split("\n")[:-2]), want, False, seed) for src, want, _, seed in wild[2:]]
    runs = [calm + wild[:1], wild[1:2]]
    ran, failed = 0, []
    for cases in filter(None, runs):
        p = rev(["run", "--checked"], program(cases))
        got = p.stdout.split("case ")[1:]
        ran += len(cases)
        for i, (_, want, _, seed) in enumerate(cases):
            if i >= len(got) or got[i] != "\n".join([str(i), *want, ""]):
                failed.append((kind, seed, p.returncode, p.stderr[:600]))
                break
        else:
            if p.returncode != (101 if cases[-1][2] else 0):
                failed.append((kind, seeds, p.returncode, p.stderr[:600]))
    return kind, ran, rejected, failed


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 300
    base = int(sys.argv[2]) if len(sys.argv) > 2 else random.randrange(1 << 30)
    print(f"{count} seeds of each kind, starting at {base}")
    jobs = [(k, range(base + i, base + min(i + 15, count))) for k in ("numbers", "memory") for i in range(0, count, 15)]
    total, failures = {}, []
    with ThreadPoolExecutor(max(1, os.cpu_count() // 2)) as ex:
        for kind, ran, rejected, failed in ex.map(lambda j: batch(*j), jobs):
            a, b = total.get(kind, (0, 0))
            total[kind] = (a + ran, b + rejected)
            failures += failed
    for kind, (ran, rejected) in total.items():
        print(f"{kind}: {ran} run, {rejected} rejected by the ownership checker")
    for kind, seed, code, err in failures:
        print(f"FAILED {kind} seed {seed}, exit {code}\n{err}")
    print("failures:", len(failures))
    sys.exit(bool(failures))


if __name__ == "__main__":
    main()

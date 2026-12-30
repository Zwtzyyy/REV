# Rev (working name)

A strict, memory-safe language that compiles to native code. No garbage
collector, no lifetime annotations, no semicolons.

```
fn hurt(mut p: Player, amount: int) {
    p.hp -= amount
}

fn main() {
    var ada = Player(name: "Ada", hp: 10)
    hurt(mut ada, 3)
    print("{ada.name} has {ada.hp} hp")
}
```

## Use it

Needs Rust to build the compiler, and GCC or Clang to compile Rev programs.

```
cargo build --release
target/release/rev run examples/tour.rev
target/release/rev build examples/tour.rev -o tour.exe
```

`examples/todo.rev` is a complete small app: `target/release/rev run examples/todo.rev`.

## Work on it

```
cargo test --release              # all language tests
python tests/fuzz/fuzz.py 300     # random programs against a model
python bench/bench.py             # speed, memory and size against C++
python bench/maze/race.py         # maze race: Rev, C++ and Python, with a replay
```

- [Language specification](docs/SPEC.md)
- [Compiler architecture and roadmap](docs/ARCHITECTURE.md)

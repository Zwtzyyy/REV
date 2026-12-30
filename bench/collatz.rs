fn main() {
    let (mut best, mut start) = (0i64, 0i64);
    for i in 1..3_000_000i64 {
        let (mut n, mut steps) = (i, 0i64);
        while n != 1 {
            n = if n % 2 == 0 { n / 2 } else { 3 * n + 1 };
            steps += 1;
        }
        if steps > best { best = steps; start = i; }
    }
    println!("{start} {best}");
}

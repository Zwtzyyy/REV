fn main() {
    let mut text = b"path/to/item/".to_vec();
    for _ in 0..18 {
        text.extend_from_within(..);
    }
    let mut sum = 0usize;
    for i in 0..24 {
        let mut changed = text.clone();
        for c in &mut changed {
            if *c == b'/' { *c = b'.'; }
        }
        sum += changed[i] as usize + changed.len();
    }
    println!("{sum}");
}

fn pasos(mut n: i64) -> i64 {
    let mut k = 0;
    while n != 1 { n = if n % 2 == 0 { n / 2 } else { 3 * n + 1 }; k += 1; }
    k
}
fn main() {
    let mejor = (1..1_000_000i64).map(|i| pasos(i) * 1_000_000 + i).max().unwrap();
    println!("{} {}", mejor % 1_000_000, mejor / 1_000_000);
}

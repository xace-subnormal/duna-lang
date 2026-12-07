fn es_primo(n: i64) -> bool {
    if n < 2 { return false; }
    if n % 2 == 0 { return n == 2; }
    let mut d = 3;
    while d * d <= n {
        if n % d == 0 { return false; }
        d += 2;
    }
    true
}
fn main() { println!("{}", (0..3_000_000i64).filter(|&n| es_primo(n)).count()); }

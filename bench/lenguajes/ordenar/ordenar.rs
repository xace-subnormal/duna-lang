// Ordenar 10 millones de enteros y 1 millón de strings, con sort (estable).
fn azar(i: i64) -> i64 {
    let mut z = (i as u64).wrapping_mul(0x9E3779B97F4A7C15).wrapping_add(0x632BE59BD9B4E5B);
    z = (z ^ (z >> 30)).wrapping_mul(0xBF58476D1CE4E5B9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94D049BB133111EB);
    (z ^ (z >> 31)) as i64
}

fn main() {
    let n: i64 = 10_000_000;
    let mut xs: Vec<i64> = (0..n).map(azar).collect();
    xs.sort();
    let k = n as usize;
    println!("{} {} {}", xs[0], xs[k / 2], xs[k - 1]);
    let m: usize = 1_000_000;
    let mut ss: Vec<String> = (0..m as i64).map(|i| format!("k{}", (azar(i + n) & 0xFFFFFFFF) % 1000000000)).collect();
    ss.sort();
    println!("{} {} {}", ss[0], ss[m / 2], ss[m - 1]);
}

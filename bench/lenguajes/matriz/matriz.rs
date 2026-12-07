const N: usize = 300;
fn main() {
    let a: Vec<f64> = (0..N * N).map(|p| ((p / N) * (p % N) % 7 + 1) as f64 / 7.0).collect();
    let b: Vec<f64> = (0..N * N).map(|p| ((p / N + 2 * (p % N)) % 5) as f64 / 5.0).collect();
    let mut c = vec![0.0f64; N * N];
    for i in 0..N {
        for j in 0..N {
            let mut s = 0.0;
            for k in 0..N { s += a[i * N + k] * b[k * N + j]; }
            c[i * N + j] = s;
        }
    }
    let t = c.iter().fold(0.0, |t, v| t + v);
    println!("{}", (t * 1000.0) as i64);
}

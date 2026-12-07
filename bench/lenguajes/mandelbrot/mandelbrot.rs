const ANCHO: i64 = 800;
const ALTO: i64 = 600;
const VUELTAS: i64 = 256;
fn main() {
    let mut total: i64 = 0;
    for y in 0..ALTO {
        for x in 0..ANCHO {
            let cr = -2.0 + 3.0 * x as f64 / ANCHO as f64;
            let ci = -1.0 + 2.0 * y as f64 / ALTO as f64;
            let (mut zr, mut zi, mut k) = (0.0f64, 0.0f64, 0);
            while k < VUELTAS && zr * zr + zi * zi <= 4.0 {
                let t = zr * zr - zi * zi + cr;
                zi = 2.0 * zr * zi + ci;
                zr = t;
                k += 1;
            }
            total += k;
        }
    }
    println!("{}", total);
}

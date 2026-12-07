#[derive(Clone, Copy)]
struct Cuerpo { x: f64, y: f64, z: f64, vx: f64, vy: f64, vz: f64, m: f64 }
const DT: f64 = 0.001;
fn c(x: f64, y: f64, z: f64, vx: f64, vy: f64, vz: f64, m: f64) -> Cuerpo { Cuerpo { x, y, z, vx, vy, vz, m } }
fn main() {
    let mut cs = [c(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 10.0), c(1.0, 0.0, 0.0, 0.0, 3.0, 0.0, 0.1),
                  c(0.0, 2.0, 0.0, -2.2, 0.0, 0.1, 0.2), c(-3.0, 0.0, 0.5, 0.0, -1.8, 0.0, 0.05)];
    for _ in 0..500_000 {
        let viejo = cs;
        for i in 0..viejo.len() {
            let mut b = viejo[i];
            let (mut ax, mut ay, mut az) = (0.0, 0.0, 0.0);
            for (j, o) in viejo.iter().enumerate() {
                if j == i { continue; }
                let (dx, dy, dz) = (o.x - b.x, o.y - b.y, o.z - b.z);
                let d2 = dx * dx + dy * dy + dz * dz + 0.01;
                let f = o.m / (d2 * d2.sqrt());
                ax += dx * f; ay += dy * f; az += dz * f;
            }
            b.vx += ax * DT; b.vy += ay * DT; b.vz += az * DT;
            b.x += b.vx * DT; b.y += b.vy * DT; b.z += b.vz * DT;
            cs[i] = b;
        }
    }
    let s = cs.iter().fold(0.0, |s, b| s + (b.x + b.y + b.z));
    println!("{}", (s * 1_000_000.0) as i64);
}

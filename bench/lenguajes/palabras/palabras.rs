use std::collections::HashMap;
fn main() {
    let mut cuenta: HashMap<String, i64> = HashMap::new();
    let mut x: i64 = 42;
    for _ in 0..2_000_000 {
        x = x * 48271 % 2147483647;
        *cuenta.entry(format!("w{}", x % 50000)).or_insert(0) += 1;
    }
    let mayor = cuenta.values().max().unwrap();
    println!("{} {} {}", cuenta.len(), mayor, cuenta.get("w777").unwrap_or(&0));
}

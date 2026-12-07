fn main() {
    let s = (0..3_000_000).map(|i: i64| i.to_string()).collect::<Vec<_>>().join(",");
    println!("{} {}", s.len(), s.bytes().filter(|&c| c == b'7').count());
}

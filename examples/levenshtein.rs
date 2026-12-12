// examples/levenshtein.rs — version « hard » (Wagner–Fischer coûts décalés
// D(i,j)-j + préfixe-min, ref pastebin 8mRh8GDp) pour comparer à NINA-78.
// Build : rustc -O examples/levenshtein.rs -o tmp/levenshtein_rs
use std::time::Instant;

fn distance(x: &str, y: &str) -> i64 {
    let (x, y) = if x.len() > y.len() { (y, x) } else { (x, y) };
    let xb = x.as_bytes();
    let yb = y.as_bytes();
    let m = xb.len() as i64;
    if m == 0 {
        return yb.len() as i64;
    }
    let m = m as usize;
    let mut prev: Vec<i64> = vec![0; m];
    let mut curr: Vec<i64> = vec![0; m];
    for (j, &ch) in yb.iter().enumerate() {
        let j = j as i64;
        let mut before = j;
        let mut left = j + 1;
        for k in 0..m {
            let above = prev[k];
            let mut diagonal = before;
            if xb[k] == ch {
                diagonal = before - 1;
            }
            let mut v = above + 1;
            if diagonal < v {
                v = diagonal;
            }
            if left < v {
                v = left;
            }
            curr[k] = v;
            if v < left {
                left = v;
            }
            before = above;
        }
        std::mem::swap(&mut prev, &mut curr);
    }
    m as i64 + prev[m - 1]
}

fn main() {
    let strings = [
        "kitten", "sitting", "flaw", "lawn", "gumbo", "book", "back", "saturday", "sunday",
        "kitchen",
    ];
    let repeat = 200usize;
    let t0 = Instant::now();
    let mut total: i64 = 0;
    for _ in 0..repeat {
        for i in 0..strings.len() {
            for j in (i + 1)..strings.len() {
                total += distance(strings[i], strings[j]);
            }
        }
    }
    let ms = t0.elapsed().as_millis();
    println!("rust while : {} ms, total={}", ms, total);
}

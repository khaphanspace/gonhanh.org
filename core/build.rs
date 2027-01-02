//! Bakes the word lists into sorted static arrays, so a lookup needs no table
//! built at run time — what a fresh instance per key (a sandboxed run) would
//! otherwise rebuild on every key.
use std::{env, fs, path::Path};

fn words(text: &str, skip_count_line: bool) -> Vec<&str> {
    let mut list: Vec<&str> = text
        .lines()
        .skip(usize::from(skip_count_line))
        .filter(|line| !line.is_empty())
        .collect();
    list.sort_unstable();
    list.dedup();
    list
}

fn array(name: &str, list: &[&str]) -> String {
    let mut out = format!("pub static {name}: [&str; {}] = [\n", list.len());
    for word in list {
        out.push_str(&format!("    {word:?},\n"));
    }
    out.push_str("];\n");
    out
}

fn main() {
    let read = |path: &str| {
        println!("cargo:rerun-if-changed={path}");
        fs::read_to_string(path).expect(path)
    };
    let vi = read("src/data/dictionaries/vi.dic");
    let keep = read("src/data/dictionaries/keep.dic");
    let en = read("src/data/english_dict_merged.txt");
    let code = [
        array("VI", &words(&vi, true)),
        array("KEEP", &words(&keep, true)),
        array("EN", &words(&en, false)),
    ]
    .concat();
    fs::write(
        Path::new(&env::var("OUT_DIR").unwrap()).join("dicts.rs"),
        code,
    )
    .unwrap();
}

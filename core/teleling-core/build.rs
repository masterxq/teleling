// SPDX-License-Identifier: AGPL-3.0-or-later
//! Takes over api_id and api_hash of the program: from TELELING_API_ID and TELELING_API_HASH of the environment, else
//! from the file named by TELELING_API_FILE (lines NAME=value, written by core/CMakeLists.txt). They go into a
//! generated source file and never into output or command lines, which would end up in build logs.

use std::io::Write;
use std::path::Path;

fn main() {
    println!("cargo:rerun-if-changed=build.rs");
    println!("cargo:rerun-if-env-changed=TELELING_API_FILE");
    let file = match std::env::var("TELELING_API_FILE") {
        Ok(path) if !path.is_empty() => {
            println!("cargo:rerun-if-changed={path}");
            std::fs::read_to_string(&path).unwrap_or_else(|e| panic!("cannot read {path}: {}", e.kind()))
        }
        _ => String::new(),
    };
    let mut source = String::new();
    for (name, constant) in [("TELELING_API_ID", "API_ID"), ("TELELING_API_HASH", "API_HASH")] {
        println!("cargo:rerun-if-env-changed={name}");
        let filed = || file.lines().find_map(|l| l.strip_prefix(name)?.strip_prefix('=')).map(str::to_owned);
        let value = std::env::var(name).ok().filter(|v| !v.is_empty()).or_else(filed).unwrap_or_default();
        source += &format!("pub const {constant}: &str = {value:?};\n");
    }
    let out = std::env::var("OUT_DIR").expect("set by cargo");
    write_private(&Path::new(&out).join("api.rs"), &source).expect("cannot write to OUT_DIR");
}

fn write_private(path: &Path, content: &str) -> std::io::Result<()> {
    let mut options = std::fs::OpenOptions::new();
    options.write(true).create(true).truncate(true);
    #[cfg(unix)]
    std::os::unix::fs::OpenOptionsExt::mode(&mut options, 0o600);
    options.open(path)?.write_all(content.as_bytes())
}

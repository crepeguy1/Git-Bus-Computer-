// Build the shared C processor as a native library for the Rust bus runner.
fn main() {
    println!("cargo:rerun-if-changed=../cpu/cpu.c");
    println!("cargo:rerun-if-changed=../cpu/cpu.h");

    cc::Build::new()
        .file("../cpu/cpu.c")
        .include("../cpu")
        .compile("gitcpu");
}

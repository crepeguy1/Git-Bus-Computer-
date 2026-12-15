fn main() {
    println!("cargo:rerun-if-changed=../cpu/cpu.c");
    println!("cargo:rerun-if-changed=../cpu/cpu.h");

    cc::Build::new()
        .file("../cpu/cpu.c")
        .include("../cpu")
        .compile("gitcpu");
}

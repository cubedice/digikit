use super::*;
#[test]
fn codegen_readiness_uses_host_shared_library() {
    let temp = TempDir::new("codegen-native-").unwrap();
    let mut env = Env::new(temp.path());
    env.codegen = temp.path().join("isolated-codegen");
    let backend = env
        .cg_dir()
        .join("rustc_codegen_gcc/target/debug")
        .join(format!(
            "{}rustc_codegen_gcc{}",
            std::env::consts::DLL_PREFIX,
            std::env::consts::DLL_SUFFIX
        ));
    std::fs::create_dir_all(backend.parent().unwrap()).unwrap();
    std::fs::write(&backend, b"backend").unwrap();
    assert!(!env.codegen_gcc_ready());
    for p in [
        env.cg_dir().join("jitlib/libgccjit.so"),
        env.m68k_prefix().join("bin/m68k-elf-as"),
    ] {
        std::fs::create_dir_all(p.parent().unwrap()).unwrap();
        std::fs::write(p, b"present").unwrap();
    }
    assert_eq!(env.codegen_backend(), backend);
    assert!(env.codegen_gcc_ready());
    std::fs::remove_file(backend).unwrap();
    assert!(!env.codegen_gcc_ready());
}

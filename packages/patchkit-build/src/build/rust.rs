//! Rust crates for the ColdFire: crate -> one relocatable ELF -> an object prototype.
//!
//! The crate is `#![no_std]`, `panic = "abort"`, `crate-type = ["staticlib"]` and has its own `[workspace]`. It is built with the GCC
//! back end for -mcpu=54418 (rustc_codegen_gcc, `pk_toolchains codegen-gcc`) and `-Zbuild-std=core,compiler_builtins` with the `mem`
//! feature: `core`, the integer helpers (`__muldi3`, `__udivdi3`, ...) and `memcpy`/`memset`/`memcmp` come from Rust sources compiled
//! for the ColdFire, not from the m68k-elf libgcc (68020 code). The staticlib is combined with `ld -r --gc-sections`, keeping the
//! crate's own global symbols, so only what they reach stays (docs/findings/26-rust-on-coldfire.md).
//!
//! The object may also list ColdFire C and assembler sources after the manifest ([`CSources`]): each is compiled as `cf.rs` compiles an
//! adapter source (with [`SERVICE_DEFINE`] for C) and goes into the same `ld -r --gc-sections`, so the crate's exports stay the only roots.

use super::cf;
use super::elf::{self, Proto};
use super::test_source::TestSources;
use super::toolchain::{self as tc, Env, TempDir};
use crate::error::*;
use serde::Deserialize;
use sha2::{Digest, Sha256};
use std::collections::BTreeMap;
use std::path::{Component, Path, PathBuf};

/// Target helpers are source-hashed so fixes invalidate cached ColdFire objects.
const CF_HELPERS: &str = include_str!("cf_rust_helpers.s");

/// Emitted into the object, so identical on every machine: no source paths in panic locations.
/// Names the line-table target dir beside the shipped one (`<target>-lines<N>`); raise it when what a line-table unit is built with changes (the
/// wrapper's metadata did, in 2: units from before keep symbol hashes that no shipped object has).
const LINES_GENERATION: u32 = 2;

const RUSTFLAGS_EXTRA: &str = "-Zlocation-detail=none -Zfmt-debug=none";
const CARGO_ARGS: [&str; 3] = [
    "-Zbuild-std=core,compiler_builtins",
    "-Zbuild-std-features=compiler-builtins-mem",
    "-Zjson-target-spec",
];
const EF_M68K_CF_ISA_MASK: u32 = 0x0F;
const EF_M68K_CF_ISA_C: u32 = 6;
const EF_M68K_CF_MAC_MASK: u32 = 0x30;
const EF_M68K_CF_EMAC: u32 = 0x20;

/// The define of the C sources of a Rust object (`-DDK_SERVICE=1`): a source shared with an image adapter tells the service build from the image build.
pub const SERVICE_DEFINE: &str = "DK_SERVICE=1";

/// The ColdFire C (`.c`) and assembler (`.s`) sources of a Rust object, the `sources` after its `Cargo.toml`, and the include directories they are
/// compiled with (the object's `include_dirs`, or the module's `build/gen` and `src`, then the global directories of pins.toml).
#[derive(Clone, Debug, Default)]
pub struct CSources {
    pub files: Vec<PathBuf>,
    pub include_dirs: Vec<PathBuf>,
}

impl CSources {
    /// The environment the sources are compiled in: `env` with [`SERVICE_DEFINE`] after its own defines (C only; the assembler takes no `-D`).
    fn env(env: &Env) -> Env {
        env.plus_define(SERVICE_DEFINE)
    }
}

#[derive(Deserialize)]
struct Cargo {
    package: Package,
    lib: Option<Lib>,
    profile: Option<Profile>,
    dependencies: Option<BTreeMap<String, toml::Spanned<toml::Value>>>,
    #[serde(rename = "dev-dependencies")]
    dev_dependencies: Option<BTreeMap<String, toml::Spanned<toml::Value>>>,
}

#[derive(Deserialize)]
struct Package {
    name: String,
    metadata: Option<PackageMetadata>,
}

#[derive(Deserialize)]
struct PackageMetadata {
    patchkit: Option<PatchkitMetadata>,
}

#[derive(Deserialize)]
struct PatchkitMetadata {
    #[serde(rename = "staged-dir")]
    staged_dir: Option<String>,
}

#[derive(Deserialize)]
struct Lib {
    #[serde(rename = "crate-type", default)]
    crate_type: Vec<String>,
}

#[derive(Deserialize)]
struct Profile {
    release: Option<Release>,
}

#[derive(Deserialize)]
struct Release {
    panic: Option<String>,
}

fn parse_cargo(text: &str, what: &Path) -> Result<Cargo> {
    toml::from_str(text).map_err(|e| err!("{}: {e}", what.display()))
}

/// The `path` of every path dependency of a manifest, in the order the file lists them. `dev`: the `[dev-dependencies]` too. A build needs
/// their manifests (cargo reads them) but never their code, so the source hash leaves them out (`crate_files`).
fn path_deps(text: &str, what: &Path, dev: bool) -> Result<Vec<String>> {
    let c = parse_cargo(text, what)?;
    let mut deps: Vec<(usize, String)> = vec![];
    let dev_deps = if dev {
        c.dev_dependencies.unwrap_or_default()
    } else {
        BTreeMap::new()
    };
    for (_, d) in c
        .dependencies
        .unwrap_or_default()
        .into_iter()
        .chain(dev_deps)
    {
        if let Some(p) = d.get_ref().get("path").and_then(|p| p.as_str()) {
            deps.push((d.span().start, p.to_string()));
        }
    }
    deps.sort();
    Ok(deps.into_iter().map(|d| d.1).collect())
}

/// Every file under `dir` except unit-test directories and files: the `.rs` sources and the assembly,
/// data and headers they pull in with `include_str!`, `global_asm!` and `include_bytes!`.
fn source_files(dir: &Path, out: &mut Vec<PathBuf>) {
    let Ok(rd) = std::fs::read_dir(dir) else {
        return;
    };
    for e in rd.flatten() {
        let p = e.path();
        let Ok(ft) = e.file_type() else { continue };
        let name = e.file_name().to_string_lossy().into_owned();
        if ft.is_dir() {
            if !TestSources::get().is_test_dir(&name) {
                source_files(&p, out);
            }
        } else if !name.starts_with('.') && !TestSources::get().is_test_file(&name) {
            out.push(p);
        }
    }
}

/// `os.path.relpath`: both paths absolute and normalised.
pub fn relpath(p: &Path, start: &Path) -> String {
    let a: Vec<Component> = p.components().collect();
    let b: Vec<Component> = start.components().collect();
    let n = a.iter().zip(&b).take_while(|(x, y)| x == y).count();
    let mut parts: Vec<String> = vec![];
    for _ in n..b.len() {
        parts.push("..".into());
    }
    for c in &a[n..] {
        parts.push(c.as_os_str().to_string_lossy().into_owned());
    }
    if parts.is_empty() {
        ".".into()
    } else {
        parts.join("/")
    }
}

/// The crate's manifest and sources, and those of its path dependencies (for example `dkrt-sdk`).
pub fn crate_files(manifest: &Path) -> Result<Vec<PathBuf>> {
    let d = manifest.parent().unwrap_or(Path::new("."));
    let mut out = vec![manifest.to_path_buf()];
    let mut rs = vec![];
    source_files(&d.join("src"), &mut rs);
    rs.sort();
    out.extend(rs);
    for extra in ["build.rs", "rust-toolchain.toml"] {
        if d.join(extra).exists() {
            out.push(d.join(extra));
        }
    }
    for dep in path_deps(&tc::read_text(manifest)?, manifest, false)? {
        let sub = tc::canon(&d.join(&dep).join("Cargo.toml"));
        for p in crate_files(&sub)? {
            if !out.contains(&p) {
                out.push(p);
            }
        }
    }
    Ok(out)
}

/// The crate's sources (relative names and bytes) and the toolchain pins: what a build depends on.
pub fn source_sha256(manifest: &Path, cargo_flags: &[String]) -> Result<String> {
    source_sha256_at(manifest, cargo_flags, super::rustc_wrapper::GENERATION)
}

/// [`source_sha256`] for a given build-recipe generation (the wrapper's): the store is append-only and keyed by this hash, so a change of
/// the recipe that changes the bytes must change the key.
fn source_sha256_at(manifest: &Path, cargo_flags: &[String], generation: u32) -> Result<String> {
    let manifest = tc::canon(manifest);
    let base = manifest.parent().unwrap_or(Path::new("."));
    let mut h = Sha256::new();
    for p in crate_files(&manifest)? {
        h.update(relpath(&p, base).as_bytes());
        h.update([0u8]);
        h.update(tc::read(&p)?);
    }
    let pins = tc::pins();
    h.update(
        [
            pins.rust_nightly.as_str(),
            pins.cg_rev.as_str(),
            pins.gcc_jit_rev.as_str(),
            RUSTFLAGS_EXTRA,
        ]
        .join("\0")
        .as_bytes(),
    );
    h.update(tc::RUST_TARGET_JSON);
    h.update(CF_HELPERS.as_bytes());
    h.update(generation.to_le_bytes());
    // The features of the build are part of what it makes (none: the hash of a build without flags is the same as before).
    for f in cargo_flags {
        h.update(f.as_bytes());
        h.update([0u8]);
    }
    Ok(hex(&h.finalize()))
}

/// The `source_sha256` of a Rust object. Without C or assembler sources it is [`source_sha256`] of the crate, unchanged. With them it is the hash of
/// that, then the `cf::source_digest` of the sources: their bytes, the headers and `.include` files they read (path and bytes, as listed with the
/// object's include directories and defines), the C toolchain record (the gcc, as and ld versions and the CFLAGS) and the defines ([`SERVICE_DEFINE`]
/// and the build's own).
pub fn object_sha256(
    env: &Env,
    manifest: &Path,
    cargo_flags: &[String],
    c: &CSources,
) -> Result<String> {
    let crate_sha = source_sha256(manifest, cargo_flags)?;
    if c.files.is_empty() {
        return Ok(crate_sha);
    }
    let digest = cf::source_digest(&CSources::env(env), &c.files, &c.include_dirs, false)?;
    let mut h = Sha256::new();
    h.update(crate_sha.as_bytes());
    h.update(b"\0cf-sources\0");
    h.update(digest.as_bytes());
    Ok(hex(&h.finalize()))
}

fn toolchain_info(env: &Env) -> BTreeMap<String, String> {
    let pins = tc::pins();
    let rustc = std::process::Command::new("rustup")
        .arg("run")
        .arg(&pins.rust_nightly)
        .args(["rustc", "--version"])
        .env_clear()
        .envs(env.codegen_gcc_env(""))
        .output()
        .map(|o| String::from_utf8_lossy(&o.stdout).trim().to_string())
        .unwrap_or_default();
    BTreeMap::from([
        ("rustc".into(), rustc),
        ("rustc_codegen_gcc".into(), pins.cg_rev.clone()),
        ("libgccjit_gcc".into(), pins.gcc_jit_rev.clone()),
        (
            "rustflags".into(),
            format!("-Cllvm-args=-mcpu=54418 -Cpanic=abort {RUSTFLAGS_EXTRA}"),
        ),
        ("target".into(), tc::RUST_TARGET_NAME.into()),
    ])
}

fn copy_tree(src: &Path, dst: &Path) -> Result<()> {
    std::fs::create_dir_all(dst).map_err(|e| err!("{}: {e}", dst.display()))?;
    let rd = std::fs::read_dir(src).map_err(|e| err!("{}: {e}", src.display()))?;
    for e in rd.flatten() {
        let name = e.file_name();
        if name == "target" || name == ".git" {
            continue;
        }
        let from = e.path();
        let to = dst.join(&name);
        let md = std::fs::metadata(&from).map_err(|e| err!("{}: {e}", from.display()))?;
        if md.is_dir() {
            copy_tree(&from, &to)?;
        } else {
            std::fs::copy(&from, &to).map_err(|e| err!("{}: {e}", from.display()))?;
            // The target dir is shared by every tree and Cargo compares modification times: stamp the copy now.
            std::fs::File::options()
                .write(true)
                .open(&to)
                .and_then(|f| f.set_modified(std::time::SystemTime::now()))
                .map_err(|e| err!("{}: {e}", to.display()))?;
        }
    }
    Ok(())
}

/// `re.sub(r'(path\s*=\s*)"<p>"', r'\1"<rel>"', text)`.
fn replace_path(text: &str, p: &str, rel: &str) -> String {
    let quoted = format!("\"{p}\"");
    let mut out = String::new();
    let mut i = 0;
    while i < text.len() {
        let rest = &text[i..];
        if let Some(after) = rest.strip_prefix("path") {
            let t1 = after.trim_start();
            if let Some(t2) = t1.strip_prefix('=') {
                let t3 = t2.trim_start();
                if t3.starts_with(&quoted) {
                    let consumed = rest.len() - t3.len() + quoted.len();
                    out.push_str(&rest[..consumed - quoted.len()]);
                    out.push_str(&format!("\"{rel}\""));
                    i += consumed;
                    continue;
                }
            }
        }
        let c = rest.chars().next().unwrap();
        out.push(c);
        i += c.len_utf8();
    }
    out
}

/// `text` without the bare `[workspace]` line of a manifest: a path dependency that is a workspace root of its own (a service file crate, which is also built alone)
/// would be a second root in the staged tree.
fn without_workspace_root(text: &str) -> String {
    let mut out = String::new();
    for line in text.split_inclusive('\n') {
        if line.trim() != "[workspace]" {
            out.push_str(line);
        }
    }
    out
}

/// Cargo includes the relative dependency path in its crate disambiguator. Keep the staged name stable when a source directory moves.
fn staged_dir_name(manifest: &Path) -> Result<String> {
    let package = parse_cargo(&tc::read_text(manifest)?, manifest)?.package;
    if let Some(name) = package
        .metadata
        .and_then(|metadata| metadata.patchkit)
        .and_then(|patchkit| patchkit.staged_dir)
    {
        if name.is_empty()
            || !name
                .bytes()
                .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_'))
        {
            return Err(err!(
                "{}: package.metadata.patchkit.staged-dir must contain only ASCII letters, digits, '-' or '_' and cannot be empty",
                manifest.display()
            ));
        }
        return Ok(name);
    }
    Ok(manifest
        .parent()
        .and_then(|p| p.file_name())
        .unwrap()
        .to_string_lossy()
        .into_owned())
}

/// Copy a crate to `dest` and its path dependencies to `deps_dir/<n>-<name>`, rewriting the `path = ".."` of the copies. A dependency stages without its own
/// `[workspace]` line.
fn stage(
    manifest: &Path,
    dest: &Path,
    deps_dir: &Path,
    seen: &mut Vec<(PathBuf, PathBuf)>,
) -> Result<PathBuf> {
    copy_tree(manifest.parent().unwrap(), dest)?;
    let mut text = tc::read_text(&dest.join("Cargo.toml"))?;
    for dep in path_deps(&text.clone(), manifest, true)? {
        let sub = tc::canon(&manifest.parent().unwrap().join(&dep).join("Cargo.toml"));
        let sd = match seen.iter().find(|(k, _)| *k == sub) {
            Some((_, sd)) => sd.clone(),
            None => {
                let name = staged_dir_name(&sub)?;
                let sd = deps_dir.join(format!("{}-{name}", seen.len()));
                seen.push((sub.clone(), sd.clone()));
                stage(&sub, &sd, deps_dir, seen)?;
                let dep_manifest = sd.join("Cargo.toml");
                let t = without_workspace_root(&tc::read_text(&dep_manifest)?);
                std::fs::write(&dep_manifest, t).map_err(|e| err!("{e}"))?;
                sd
            }
        };
        text = replace_path(&text, &dep, &relpath(&sd, dest));
    }
    std::fs::write(dest.join("Cargo.toml"), text).map_err(|e| err!("{e}"))?;
    Ok(dest.join("Cargo.toml"))
}

/// The cargo target dir, shared by every module, worktree and lane that uses the same toolchain pin and wrapper generation (cargo
/// does not fingerprint the wrapper: units built with another `-C metadata` must not be reused).
pub fn target_dir(env: &Env) -> PathBuf {
    let p = tc::pins();
    tc::canon(&env.root.join("out/cache/rust")).join(format!(
        "{}-cg{}-jit{}-w{}",
        p.rust_nightly,
        &p.cg_rev[..12],
        &p.gcc_jit_rev[..12],
        super::rustc_wrapper::GENERATION
    ))
}

/// The first build with line tables starts from a copy of the shipped target dir (a clone on APFS: instant, no space): the host build scripts
/// of the standard library are in it, and compiling them in a fresh dir needs the host linker that the m68k tools in `PATH` hide.
fn clone_target_dir(from: &Path, to: &Path) -> Result<()> {
    if to.exists() || !from.exists() {
        return Ok(());
    }
    let part = to.with_extension("part");
    let _ = std::fs::remove_dir_all(&part);
    let flag = if cfg!(target_os = "macos") {
        "-cR"
    } else {
        "-R"
    };
    let done = std::process::Command::new("cp")
        .arg(flag)
        .arg(from)
        .arg(&part)
        .status()
        .map_err(|e| err!("cp: {e}"))?;
    if !done.success() {
        return Err(err!(
            "could not copy {} to {}",
            from.display(),
            part.display()
        ));
    }
    std::fs::rename(&part, to).map_err(|e| err!("{}: {e}", to.display()))
}

/// Build the crate and copy its static library into `out_dir`. A lock on the shared target dir covers the cargo run and the copy, so a
/// build of the same crate from another worktree cannot replace the library in between.
fn build_staticlib(
    env: &Env,
    manifest: &Path,
    cargo_flags: &[String],
    out_dir: &Path,
    lines: Option<&mut Vec<(PathBuf, PathBuf)>>,
) -> Result<PathBuf> {
    if !env.codegen_gcc_ready() {
        return Err(err!(
            "Rust-for-ColdFire toolchain not installed (uv run python -m tools.patchkit.pk_toolchains codegen-gcc)"
        ));
    }
    let text = tc::read_text(manifest)?;
    let meta = parse_cargo(&text, manifest)?;
    let name = meta.package.name.replace('-', "_");
    if !meta
        .lib
        .as_ref()
        .is_some_and(|l| l.crate_type.iter().any(|t| t == "staticlib"))
    {
        return Err(err!(
            "{}: [lib] crate-type must be [\"staticlib\"]",
            manifest.display()
        ));
    }
    if meta
        .profile
        .and_then(|p| p.release)
        .and_then(|r| r.panic)
        .as_deref()
        != Some("abort")
    {
        return Err(err!(
            "{}: [profile.release] panic must be \"abort\"",
            manifest.display()
        ));
    }
    let pin = &tc::pins().rust_nightly;
    let rustc = std::process::Command::new("rustup")
        .args(["which", "--toolchain", pin.as_str(), "rustc"])
        .output()
        .map_err(|e| err!("rustup which rustc: {e}"))?;
    if !rustc.status.success() {
        return Err(err!(
            "cannot locate rustc for {pin}: {}",
            String::from_utf8_lossy(&rustc.stderr).trim()
        ));
    }
    let rustc = PathBuf::from(String::from_utf8_lossy(&rustc.stdout).trim());
    if !rustc.is_absolute() {
        return Err(err!(
            "rustup which returned no absolute rustc path for {pin}"
        ));
    }
    // a build with line tables has its own target dir: the objects of the shipped build stay as they are
    let tdir = if lines.is_some() {
        let mut d = target_dir(env).into_os_string();
        d.push(format!("-lines{LINES_GENERATION}"));
        let d = PathBuf::from(d);
        clone_target_dir(&target_dir(env), &d)?;
        d
    } else {
        target_dir(env)
    };
    std::fs::create_dir_all(&tdir).map_err(|e| err!("{}: {e}", tdir.display()))?;
    // line tables: a rustflag, not a profile setting, so the host build scripts keep the build they have
    let cg_env = if lines.is_some() {
        env.codegen_gcc_env(&format!("{RUSTFLAGS_EXTRA} -Cdebuginfo=line-tables-only"))
    } else {
        env.codegen_gcc_env(RUSTFLAGS_EXTRA)
    };
    let target = env
        .root
        .join("tools/patchkit/toolchain")
        .join(tc::RUST_TARGET_NAME);
    let lock = std::fs::File::create(tdir.join(".pk-rust.lock")).map_err(|e| err!("{e}"))?;
    lock.lock()
        .map_err(|e| err!("lock {}: {e}", tdir.display()))?;
    let src = TempDir::new("pk-rust-src-")?;
    let crate_dir = src.path().join("crate");
    let mut seen = vec![];
    let staged = stage(manifest, &crate_dir, &crate_dir.join(".deps"), &mut seen)?;
    let mut cmd = std::process::Command::new("rustup");
    cmd.arg("run")
        .arg(&tc::pins().rust_nightly)
        .args(["cargo", "rustc", "--release"])
        .args(CARGO_ARGS)
        .args(cargo_flags)
        .arg("--target")
        .arg(&target)
        .arg("--target-dir")
        .arg(&tdir)
        .arg("--manifest-path")
        .arg(&staged)
        .current_dir(staged.parent().unwrap())
        .env_clear()
        .envs(cg_env)
        // Cargo otherwise finds the gate's real stable rustc on PATH, bypassing rustup's pin.
        .env("RUSTC", rustc)
        // The same `-C metadata`, so the same object bytes, on every host (rustc_wrapper.rs).
        .env("RUSTC_WRAPPER", super::rustc_wrapper::wrapper_exe()?)
        .env(super::rustc_wrapper::ENV_FLAG, "1");
    if let Some(staged_roots) = lines {
        // where each staged crate came from: the file names of the line table are those of the copies
        staged_roots.push((crate_dir.clone(), manifest.parent().unwrap().to_path_buf()));
        staged_roots.extend(
            seen.iter()
                .map(|(orig, copy)| (copy.clone(), orig.parent().unwrap().to_path_buf())),
        );
    }
    let o = cmd.output().map_err(|e| err!("rustup: {e}"))?;
    if !o.status.success() {
        let tail = |b: &[u8]| {
            let s = String::from_utf8_lossy(b).into_owned();
            let n = s.chars().count();
            s.chars().skip(n.saturating_sub(3000)).collect::<String>()
        };
        return Err(err!(
            "cargo failed:\n{}{}",
            tail(&o.stdout),
            tail(&o.stderr)
        ));
    }
    let stem = target.file_stem().unwrap().to_string_lossy().into_owned();
    let lib = tdir.join(stem).join("release").join(format!("lib{name}.a"));
    if !lib.exists() {
        return Err(err!("{} was not produced", lib.display()));
    }
    let dst = out_dir.join(lib.file_name().unwrap());
    std::fs::copy(&lib, &dst).map_err(|e| err!("{}: {e}", lib.display()))?;
    drop(lock);
    Ok(dst)
}

/// Names of the compiler's own helpers: `mem(cpy|move|set|cmp)`, `bcmp`, the integer and floating-point routines of libgcc, and the
/// 64/128-bit ones. `packages/patchkit/tests/build.rs` checks the rule against the symbols of the ColdFire libgcc archive.
pub fn is_helper(n: &str) -> bool {
    let word = |s: &str| s.chars().all(|c| c.is_alphanumeric() || c == '_');
    if let Some(r) = n.strip_prefix("mem")
        && matches!(r, "cpy" | "move" | "set" | "cmp")
    {
        return true;
    }
    if n == "bcmp" {
        return true;
    }
    let Some(r) = n.strip_prefix("__") else {
        return false;
    };
    const A: [&str; 17] = [
        "mul", "div", "udiv", "mod", "umod", "ashl", "lshr", "ashr", "clz", "ctz", "absv", "clrsb",
        "cmp", "ffs", "parity", "powi", "unord",
    ];
    if A.iter().any(|p| r.strip_prefix(p).is_some_and(word))
        || ["popcount", "bswap"]
            .iter()
            .any(|p| r.strip_prefix(p).is_some_and(word))
    {
        return true;
    }
    const B: [&str; 10] = [
        "add", "sub", "mul", "div", "neg", "eq", "ne", "lt", "le", "gt",
    ];
    const B2: [&str; 5] = ["ge", "float", "fix", "trunc", "ext"];
    for p in B.iter().chain(B2.iter()) {
        if let Some(rest) = r.strip_prefix(p)
            && word(rest)
        {
            // \w*[sd][fi]\d?
            let b = rest.as_bytes();
            let n = b.len();
            let is_sd_fi = |i: usize| {
                i + 1 < n && matches!(b[i], b's' | b'd') && matches!(b[i + 1], b'f' | b'i')
            };
            if (n >= 2 && is_sd_fi(n - 2))
                || (n >= 3 && b[n - 1].is_ascii_digit() && is_sd_fi(n - 3))
            {
                return true;
            }
        }
    }
    // __\w*(ti|di)\d
    let b = r.as_bytes();
    let n = b.len();
    word(r)
        && n >= 3
        && b[n - 1].is_ascii_digit()
        && (b[n - 3..n - 1] == *b"ti" || b[n - 3..n - 1] == *b"di")
}

/// The local symbols the C and assembler objects define (`nm` types t, d, b, r: statics and named file-local labels), sorted,
/// without the assembler's `.L` labels.
fn c_locals(env: &Env, objs: &[PathBuf]) -> Result<Vec<String>> {
    let mut out = vec![];
    for obj in objs {
        let r = tc::run(&env.m68k("nm")?, &[obj.display().to_string()], None)?;
        for line in r.stdout.lines() {
            let parts: Vec<&str> = line.split_whitespace().collect();
            if parts.len() == 3 && "tdbr".contains(parts[1]) && !parts[2].starts_with('.') {
                out.push(parts[2].to_string());
            }
        }
    }
    out.sort();
    out.dedup();
    Ok(out)
}

/// (defined global symbols, undefined symbols) of an object, by `nm`.
fn globals(env: &Env, obj: &Path) -> Result<(Vec<String>, Vec<String>)> {
    let args = vec!["--no-demangle".to_string(), obj.display().to_string()];
    let r = tc::run(&env.m68k("nm")?, &args, None)?;
    let (mut defined, mut undefined) = (vec![], vec![]);
    for line in r.stdout.lines() {
        let parts: Vec<&str> = line.split_whitespace().collect();
        if parts.len() == 2 && parts[0] == "U" {
            undefined.push(parts[1].to_string());
        } else if parts.len() == 3 && "TDBRWVSA".contains(parts[1]) {
            defined.push(parts[2].to_string());
        }
    }
    Ok((defined, undefined))
}

fn check_flags(blob: &[u8], what: &str) -> Result<()> {
    let f = elf::e_flags(blob);
    if (f & EF_M68K_CF_ISA_MASK) != EF_M68K_CF_ISA_C || (f & EF_M68K_CF_MAC_MASK) != EF_M68K_CF_EMAC
    {
        return Err(err!(
            "{what}: ELF flags {f:#x} are not ColdFire ISA_C + EMAC (a 68020 or generic m68k object got in)"
        ));
    }
    Ok(())
}

/// The relocations of one C or assembler source of the object that are not `R_68K_32`, as (section, type): for naming the source of a refused one.
struct Part {
    source: String,
    relocs: Vec<(String, &'static str)>,
}

fn target_name(to: &elf::RelocTo) -> String {
    match to {
        elf::RelocTo::Symbol(n) | elf::RelocTo::Section(n) => n.clone(),
    }
}

/// Compile the C and assembler sources of the object into `dir` (as `cf.rs` compiles an adapter source), check their ELF flags and note their
/// relocations that are not `R_68K_32`. Returns the objects, in the order of the sources.
fn compile_c_sources(env: &Env, c: &CSources, dir: &Path) -> Result<(Vec<PathBuf>, Vec<Part>)> {
    let cenv = CSources::env(env);
    let (mut objs, mut parts) = (vec![], vec![]);
    for (i, src) in c.files.iter().enumerate() {
        let stem = src
            .file_stem()
            .map(|s| s.to_string_lossy().into_owned())
            .unwrap_or_default();
        let o = dir.join(format!("c{i}_{stem}.o"));
        cf::compile_source(&cenv, src, &o, &c.include_dirs)?;
        let label = cf::rel(env, &tc::canon(src));
        let blob = tc::read(&o)?;
        if elf::has_code(&blob)? {
            check_flags(&blob, &label)?;
        }
        let relocs = elf::proto_from_elf(&blob)?
            .relocs
            .iter()
            .filter(|r| r.rtype != "32")
            .map(|r| (r.section.clone(), r.rtype))
            .collect();
        parts.push(Part {
            source: label,
            relocs,
        });
        objs.push(o);
    }
    Ok((objs, parts))
}

/// The line-table build of [`build_object`]: the merged object, as it was before `strip`, is copied to `.0`; the staged source roots are
/// appended to `.1`.
type Lines<'a> = (&'a Path, &'a mut Vec<(PathBuf, PathBuf)>);

/// Crate (and the object's C and assembler sources) -> one relocatable ELF at `out`. Returns the exported symbols of the crate and what each C or
/// assembler source brought. With `lines`, the crate is built with line tables (see [`Lines`]).
fn build_object(
    env: &Env,
    manifest: &Path,
    cargo_flags: &[String],
    c: &CSources,
    out: &Path,
    lines: Option<Lines>,
) -> Result<(Vec<String>, Vec<Part>)> {
    let crate_name = parse_cargo(&tc::read_text(manifest)?, manifest)?
        .package
        .name
        .replace('-', "_");
    let work = TempDir::new("pk-rust-")?;
    let (keep, roots) = match lines {
        Some((keep, roots)) => (Some(keep), Some(roots)),
        None => (None, None),
    };
    let lib = build_staticlib(env, manifest, cargo_flags, work.path(), roots)?;
    tc::run(
        &env.m68k("ar")?,
        &["x".to_string(), tc::canon(&lib).display().to_string()],
        Some(work.path()),
    )?;
    let mut members: Vec<PathBuf> = std::fs::read_dir(work.path())
        .map_err(|e| err!("{e}"))?
        .flatten()
        .map(|e| e.path())
        .filter(|p| p.extension().is_some_and(|x| x == "o"))
        .collect();
    members.sort();
    let mut exports: Vec<String> = vec![];
    for m in &members {
        let blob = tc::read(m)?;
        if elf::is_empty(&blob)? {
            continue; // a crate with only types (dkrt-sdk) compiles to an object with no sections; its flags are 0
        }
        if !elf::has_code(&blob)? {
            continue; // data only (the statics of a service crate whose functions are generic): no code, so no ISA flags to check
        }
        let mname = m.file_name().unwrap().to_string_lossy().into_owned();
        check_flags(&blob, &format!("archive member {mname}"))?;
        if mname.starts_with(&format!("{crate_name}-"))
            || mname.starts_with(&format!("{crate_name}."))
        {
            exports.extend(globals(env, m)?.0);
        }
    }
    if exports.is_empty() {
        return Err(err!(
            "{}: the crate exports no global symbol (#[no_mangle] pub ...)",
            manifest.display()
        ));
    }
    // Rust-mangled names (_R...) are internal (the panic handler, helpers with crate hashes): not roots
    exports.retain(|e| !e.starts_with("_R"));
    exports.sort();
    exports.dedup();
    let mut args = vec![
        "-r".to_string(),
        "--gc-sections".into(),
        "-o".into(),
        out.display().to_string(),
    ];
    for e in &exports {
        args.push("-u".into());
        args.push(e.clone());
    }
    // The C and assembler objects are no roots: what the crate's exports reach of them stays (an entry the crate names, a function a Rust static
    // takes the address of), the rest is dropped. They come before the library, so the compiler helpers they call come from compiler_builtins.
    let (c_objs, parts) = compile_c_sources(env, c, work.path())?;
    args.extend(c_objs.iter().map(|o| o.display().to_string()));
    // Strong ISA_C implementations override compiler_builtins' weak helpers.
    // They are not export roots: --gc-sections retains only referenced helpers,
    // and the usual localization pass below keeps them private to this object.
    let helper_src = work.path().join("cf-rust-helpers.s");
    let helper_obj = work.path().join("cf-rust-helpers.o");
    std::fs::write(&helper_src, CF_HELPERS).map_err(|e| err!("{e}"))?;
    tc::run(
        &env.m68k("as")?,
        &[
            "-mcpu=54418".into(),
            "-o".into(),
            helper_obj.display().to_string(),
            helper_src.display().to_string(),
        ],
        None,
    )?;
    args.push(helper_obj.display().to_string());
    args.push(tc::canon(&lib).display().to_string());
    tc::run(&env.m68k("ld")?, &args, None)?;
    if let Some(keep) = keep {
        std::fs::copy(out, keep).map_err(|e| err!("{}: {e}", keep.display()))?;
    }
    let objcopy = env.m68k("objcopy")?;
    let o = out.display().to_string();
    // Internal names carry crate hashes: make them local, so the object does not depend on where the crate was built.
    tc::run(&objcopy, &tc::strs(&["-w", "-L", "_R*", &o]), None)?;
    // The compiler's own helpers are private copies: two Rust objects in one image would export the same name.
    let mut helpers: Vec<String> = globals(env, out)?
        .0
        .into_iter()
        .filter(|g| is_helper(g))
        .collect();
    helpers.sort();
    if !helpers.is_empty() {
        let mut args = vec![];
        for h in helpers {
            args.push("-L".to_string());
            args.push(h);
        }
        args.push(o.clone());
        tc::run(&objcopy, &args, None)?;
    }
    // The statics of the C and assembler sources keep their names (the address map of the bound file names them, for a crash
    // report or a test that reads the state); the crate's own locals go, as before.
    let mut strip = vec!["--strip-unneeded".to_string()];
    for k in c_locals(env, &c_objs)? {
        strip.push(format!("--keep-symbol={k}"));
    }
    strip.push(o.clone());
    tc::run(&env.m68k("strip")?, &strip, None)?;
    check_flags(&tc::read(out)?, &o)?;
    let mut missing: Vec<String> = globals(env, out)?
        .1
        .into_iter()
        .filter(|u| is_helper(u))
        .collect();
    missing.sort();
    if !missing.is_empty() {
        return Err(err!(
            "{}: compiler helper(s) left undefined: {} (they must come from compiler_builtins; the repo's libgcc is 68020 code and is not linked)",
            manifest.display(),
            missing.join(", ")
        ));
    }
    Ok((exports, parts))
}

/// The C or assembler sources that hold a relocation like `r` that is not `R_68K_32`: those with one of its type in a section of its name, else those
/// with one of its type. Empty: it came from the crate.
fn sources_of(r: &elf::PReloc, parts: &[Part]) -> Vec<String> {
    let with = |same_section: bool| -> Vec<String> {
        parts
            .iter()
            .filter(|p| {
                p.relocs
                    .iter()
                    .any(|(s, t)| *t == r.rtype && (!same_section || *s == r.section))
            })
            .map(|p| p.source.clone())
            .collect()
    };
    let exact = with(true);
    if exact.is_empty() { with(false) } else { exact }
}

/// The prototype, source hash and toolchain record of a crate.
pub fn object_proto(
    env: &Env,
    manifest: &Path,
    cargo_flags: &[String],
) -> Result<(Proto, String, BTreeMap<String, String>)> {
    object_proto_with(env, manifest, cargo_flags, &CSources::default())
}

/// The prototype, source hash and toolchain record of a crate and the C and assembler sources `c` of its object (none: the crate alone).
pub fn object_proto_with(
    env: &Env,
    manifest: &Path,
    cargo_flags: &[String],
    c: &CSources,
) -> Result<(Proto, String, BTreeMap<String, String>)> {
    let manifest = tc::canon(manifest);
    let tmp = TempDir::new("pk-rust-o-")?;
    let o = tmp.path().join("crate.o");
    let (exports, parts) = build_object(env, &manifest, cargo_flags, c, &o, None)?;
    let proto = elf::proto_from_elf(&tc::read(&o)?)?;
    for r in &proto.relocs {
        if r.rtype != "32" {
            let what = format!(
                "relocation type R_68K_{} in {} (to {})",
                r.rtype,
                r.section,
                target_name(&r.to)
            );
            let from = sources_of(r, &parts);
            if from.is_empty() {
                return Err(err!(
                    "{what} is not supported in Rust modules (only R_68K_32; a PC-relative reference came from a codegen change)"
                ));
            }
            return Err(err!(
                "{what} from {} is not supported in a Rust object (only R_68K_32: reach a symbol outside the section with `jsr`/`jmp` or a 32-bit address, not with `bsr`, `bra` or `(pc)`)",
                from.join(", ")
            ));
        }
    }
    let mut toolchain = toolchain_info(env);
    toolchain.insert("exports".into(), exports.join(" "));
    if !c.files.is_empty() {
        // the record of a C object (gcc, as and ld versions and the CFLAGS), with the defines the C sources were compiled with
        let cenv = CSources::env(env);
        toolchain.extend(cenv.toolchain_version()?);
        let defines: Vec<String> = cenv.defines.iter().map(|d| format!("-D{d}")).collect();
        let cflags = toolchain.get("cflags").cloned().unwrap_or_default();
        toolchain.insert("cflags".into(), format!("{cflags} {}", defines.join(" ")));
    }
    Ok((
        proto,
        object_sha256(env, &manifest, cargo_flags, c)?,
        toolchain,
    ))
}

/// The prototype, line table and staged-to-source directory pairs of [`object_lines`].
pub type LinesBuild = (Proto, super::lines::LineTable, Vec<(PathBuf, PathBuf)>);

/// The object of a Rust crate (with its C and assembler sources `c`) built with line tables: its prototype (the shipped one: the debug sections are stripped as always, so the
/// caller can compare it with the object on disk), the line table of the merged object and the staged-to-source directory pairs that
/// the file names of the table need.
pub fn object_lines(
    env: &Env,
    manifest: &Path,
    cargo_flags: &[String],
    c: &CSources,
) -> Result<LinesBuild> {
    let manifest = tc::canon(manifest);
    let tmp = TempDir::new("pk-rust-l-")?;
    let (o, kept) = (tmp.path().join("crate.o"), tmp.path().join("crate-lines.o"));
    let mut roots = vec![];
    build_object(
        env,
        &manifest,
        cargo_flags,
        c,
        &o,
        Some((&kept, &mut roots)),
    )?;
    let proto = elf::proto_from_elf(&tc::read(&o)?)?;
    let table = super::lines::line_table(&tc::read(&kept)?)?;
    Ok((proto, table, roots))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_build_recipe_generation_is_part_of_the_source_hash() {
        let work = TempDir::new("pk-gen-").unwrap();
        std::fs::create_dir_all(work.path().join("src")).unwrap();
        std::fs::write(work.path().join("Cargo.toml"), "[package]\nname = \"c\"\n").unwrap();
        std::fs::write(work.path().join("src/lib.rs"), "// 1\n").unwrap();
        let m = work.path().join("Cargo.toml");
        let a = source_sha256_at(&m, &[], 1).unwrap();
        assert_eq!(a, source_sha256_at(&m, &[], 1).unwrap());
        assert_ne!(a, source_sha256_at(&m, &[], 2).unwrap());
        assert_eq!(a, source_sha256(&m, &[]).unwrap());
    }

    #[test]
    fn the_source_hash_ignores_unit_test_files_only() {
        let work = TempDir::new("pk-hash-").unwrap();
        let src = work.path().join("src");
        std::fs::create_dir_all(src.join("a/tests")).unwrap();
        std::fs::write(work.path().join("Cargo.toml"), "[package]\nname = \"c\"\n").unwrap();
        for f in [
            "lib.rs",
            "a/mod.rs",
            "a/tests.rs",
            "a/tests/x.rs",
            "b_tests.rs",
            "tests_b.rs",
            "fake_p.rs",
            "hooks-x.s",
        ] {
            std::fs::write(src.join(f), "// 1\n").unwrap();
        }
        let manifest = work.path().join("Cargo.toml");
        let before = source_sha256(&manifest, &[]).unwrap();
        for f in [
            "a/tests.rs",
            "a/tests/x.rs",
            "b_tests.rs",
            "tests_b.rs",
            "fake_p.rs",
        ] {
            std::fs::write(src.join(f), "// 2\n").unwrap();
        }
        assert_eq!(source_sha256(&manifest, &[]).unwrap(), before);
        for f in ["lib.rs", "a/mod.rs", "hooks-x.s"] {
            std::fs::write(src.join(f), "// 2\n").unwrap();
            assert_ne!(source_sha256(&manifest, &[]).unwrap(), before, "{f}");
            std::fs::write(src.join(f), "// 1\n").unwrap();
        }
    }

    #[test]
    fn staging_keeps_a_dependency_name_after_its_source_directory_moves() {
        let work = TempDir::new("pk-stage-").unwrap();
        let src = work.path().join("source");
        let dep = work.path().join("moved");
        std::fs::create_dir(&src).unwrap();
        std::fs::create_dir(&dep).unwrap();
        let manifest = src.join("Cargo.toml");
        let dep_manifest = dep.join("Cargo.toml");
        std::fs::write(
            &manifest,
            "[package]\nname = \"root\"\n[dependencies]\ndep = { path = \"../moved\" }\n",
        )
        .unwrap();
        let dep_text = "[package]\nname = \"dep\"\n";
        std::fs::write(&dep_manifest, dep_text).unwrap();
        assert_eq!(staged_dir_name(&dep_manifest).unwrap(), "moved");
        let before = source_sha256(&manifest, &[]).unwrap();
        std::fs::write(
            &dep_manifest,
            format!("{dep_text}[package.metadata.patchkit]\nstaged-dir = \"original\"\n"),
        )
        .unwrap();
        assert_ne!(source_sha256(&manifest, &[]).unwrap(), before);

        let dest = work.path().join("staged");
        let deps_dir = dest.join(".deps");
        let staged = stage(&manifest, &dest, &deps_dir, &mut vec![]).unwrap();
        assert_eq!(
            path_deps(&tc::read_text(&staged).unwrap(), &staged, false).unwrap(),
            [".deps/0-original"]
        );
        assert!(deps_dir.join("0-original/Cargo.toml").is_file());
    }
}

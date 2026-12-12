//! The `dsp.l1` region (DT2: L1 block 2 below its cache, finding 100): a module's DSP data object placed there is loaded by
//! the boot stream through the L1 alias, as one FILL block when it is all zero and as a plain block otherwise; it is data only,
//! it fills and refuses like any region, and a port without the region (DN2) refuses the module. Synthetic modules over the real
//! ports and stock images (skipped when the images are absent).

use patchkit::apply::{self, Applied, Options};
use patchkit::bootrom;
use patchkit::dsp::{L1_LOAD_ALIAS, Stream};
use patchkit::firmware::Firmware;
use patchkit::module::{Library, Module};
use patchkit::port::Registry;
use serde_json::json;
use std::path::PathBuf;

fn root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

fn image(name: &str) -> Option<Vec<u8>> {
    std::fs::read(root().join("firmware").join(name)).ok()
}

const DT2: &str = "Digitakt_II_OS1.17.syx";
const DN2: &str = "Digitone_II_OS1.12.syx";
/// The region on the DT2 1.17 port (ports/dt2-1.17/port.toml, from devices/digitakt-ii.toml `dsp_l1_lo`, `dsp_l1_hi`).
const L1: (u64, u64) = (0x30_0000, 0x31_C000);

macro_rules! need_image {
    ($f:expr) => {
        if image($f).is_none() {
            return;
        }
    };
}

fn registry() -> Registry {
    Registry::from_dir(&root().join("ports")).unwrap()
}

fn library(extra: Vec<Module>) -> Library {
    let mut lib = Library::scan_repo_or_skip(&root())
        .unwrap_or_else(|| Library::scan_repo_for(&root(), true, Some(&[])).unwrap());
    lib.modules.extend(extra);
    lib
}

fn module(id: &str, body: &str, dko: serde_json::Value) -> Module {
    let text = format!(
        "[module]\nid = \"{id}\"\nversion = \"1.0.0\"\nname = \"{id}\"\ncategory = \"test\"\ntype = \"raw\"\nauthor = \"digikit\"\nstatus = \"experimental\"\nsummary = \"synthetic\"\n\n{body}\n"
    );
    let read = move |_p: &str| -> patchkit::Result<String> { Ok(dko.to_string()) };
    Module::from_parts(&text, &read).unwrap()
}

const IN_L1: &str = "[[object]]\npath = \"x.json\"\nplace = \"dsp.l1\"\n";

/// A SHARC object with an empty code section and one data section of `bytes` (hex), its symbol `name` at 0.
fn data_obj(name: &str, hex: &str) -> serde_json::Value {
    json!({
        "format": 1, "arch": "sharc", "source_sha256": "0".repeat(64),
        "sections": [
            {"name": "seg_pmco", "kind": "text", "align": 8, "size": 0, "hex": ""},
            {"name": "seg_dmda", "kind": "data", "align": 8, "size": hex.len() / 2, "hex": hex}
        ],
        "symbols": [{"name": name, "section": "seg_dmda", "value": 0, "global": true}],
        "relocs": []
    })
}

fn run_on(img: &str, lib: &Library, ids: &[&str]) -> patchkit::Result<Applied> {
    let ids: Vec<String> = ids.iter().map(|s| s.to_string()).collect();
    apply::apply_with(
        &image(img).unwrap(),
        &registry(),
        lib,
        &ids,
        Options::default(),
    )
}

fn stream(syx: &[u8]) -> Stream {
    Stream::parse(
        Firmware::parse(syx)
            .unwrap()
            .section(7)
            .unwrap()
            .data
            .clone(),
    )
    .unwrap()
}

fn sym(out: &Applied, module: &str, name: &str) -> u64 {
    out.plan.symbols[&format!("{module}@1.0.0:{name}")]
}

fn expect_err<T>(r: patchkit::Result<T>, needle: &str) {
    match r {
        Ok(_) => panic!("expected an error containing {needle:?}"),
        Err(e) => assert!(
            e.0.contains(needle),
            "error {:?} does not contain {needle:?}",
            e.0
        ),
    }
}

#[test]
fn zeros_in_dsp_l1_are_one_fill_block_and_data_a_plain_block() {
    need_image!(DT2);
    let zeros = "00".repeat(4560);
    let lib = library(vec![
        module("t/z", IN_L1, data_obj("_z", &zeros)),
        module("t/d", IN_L1, data_obj("_d", "0102030405060708")),
    ]);
    let out = run_on(DT2, &lib, &["t/z", "t/d"]).unwrap();
    let (z, d) = (sym(&out, "t/z", "_z"), sym(&out, "t/d", "_d"));
    for (a, n) in [(z, 4560), (d, 8)] {
        assert!(L1.0 <= a && a + n <= L1.1, "{a:#x}+{n} is in dsp.l1");
    }
    assert!(
        z + 4560 <= d || d + 8 <= z,
        "the two objects do not overlap"
    );
    let base = stream(&image(DT2).unwrap());
    let st = stream(&out.syx);
    let zb: Vec<_> = st
        .blocks
        .iter()
        .filter(|b| b.target == L1_LOAD_ALIAS + z as u32)
        .collect();
    assert_eq!(zb.len(), 1);
    assert!(
        zb[0].fill() && zb[0].count == 4560 && zb[0].argument == 0,
        "one FILL block, no payload"
    );
    assert_eq!(
        st.read(L1_LOAD_ALIAS + z as u32, 4560).unwrap(),
        vec![0u8; 4560]
    );
    assert!(
        !st.blocks
            .iter()
            .find(|b| b.target == L1_LOAD_ALIAS + d as u32)
            .unwrap()
            .fill()
    );
    assert_eq!(
        st.read(L1_LOAD_ALIAS + d as u32, 8).unwrap(),
        (1..=8).collect::<Vec<u8>>()
    );
    // nothing of the stock stream loaded the region, and the boot ROM would take the stream
    let in_l1 = |s: &Stream| {
        s.blocks
            .iter()
            .filter(|b| {
                b.count != 0
                    && b.target < L1_LOAD_ALIAS + L1.1 as u32
                    && L1_LOAD_ALIAS + (L1.0 as u32) < b.target + b.count
            })
            .count()
    };
    assert_eq!(in_l1(&base), 0);
    assert_eq!(in_l1(&st), 2);
    assert_eq!(bootrom::check(&st.blob), Vec::<String>::new());
    assert!(
        out.plan
            .writes
            .iter()
            .any(|w| w.addr == z && w.what.contains("dsp.l1"))
    );
}

#[test]
fn dsp_l1_refuses_what_does_not_fit_and_code() {
    need_image!(DT2);
    // 112 KiB fit, one word more does not
    let full = "00".repeat((L1.1 - L1.0) as usize);
    let lib = library(vec![module("t/full", IN_L1, data_obj("_f", &full))]);
    let out = run_on(DT2, &lib, &["t/full"]).unwrap();
    assert_eq!(sym(&out, "t/full", "_f"), L1.0);
    let over = "00".repeat((L1.1 - L1.0) as usize + 4);
    let lib = library(vec![module("t/over", IN_L1, data_obj("_o", &over))]);
    expect_err(run_on(DT2, &lib, &["t/over"]), "do not fit in dsp.l1");
    // two that fit alone do not fit together
    let half = "00".repeat(((L1.1 - L1.0) / 2 + 8) as usize);
    let lib = library(vec![
        module("t/a", IN_L1, data_obj("_a", &half)),
        module("t/b", IN_L1, data_obj("_b", &half)),
    ]);
    run_on(DT2, &lib, &["t/a"]).unwrap();
    expect_err(run_on(DT2, &lib, &["t/a", "t/b"]), "do not fit in dsp.l1");
    // code
    let code = json!({
        "format": 1, "arch": "sharc", "source_sha256": "0".repeat(64),
        "sections": [{"name": "seg_pmco", "kind": "text", "align": 8, "size": 6, "hex": "000000000000"}],
        "symbols": [{"name": "_f", "section": "seg_pmco", "value": 0, "global": true}],
        "relocs": []
    });
    let lib = library(vec![module("t/code", IN_L1, code)]);
    expect_err(run_on(DT2, &lib, &["t/code"]), "holds data only");
}

#[test]
fn a_port_without_dsp_l1_refuses_the_module() {
    need_image!(DN2);
    assert!(
        registry()
            .ports
            .iter()
            .all(|p| p.port.device == "dt2" || p.region("dsp.l1").is_none())
    );
    let lib = library(vec![module("t/z", IN_L1, data_obj("_z", "00000000"))]);
    expect_err(run_on(DN2, &lib, &["t/z"]), "dsp.l1");
}

#[test]
fn a_run_time_file_cannot_use_dsp_l1() {
    let cf = json!({
        "format": 1, "arch": "cf", "source_sha256": "0".repeat(64),
        "sections": [{"name": ".text", "kind": "text", "align": 2, "size": 2, "hex": "4e75"}],
        "symbols": [{"name": "_f", "section": ".text", "value": 0, "global": true}],
        "relocs": []
    });
    let objs = [cf, data_obj("_z", "00000000")];
    let text = "[module]\nid = \"t/run\"\nversion = \"1.0.0\"\nname = \"t/run\"\ncategory = \"test\"\ntype = \"raw\"\nauthor = \"digikit\"\nstatus = \"experimental\"\nsummary = \"synthetic\"\nports = [\"dt2-1.17\"]\n\n[[object]]\npath = \"cf.json\"\nplace = \"cf.expansion\"\n\n[[object]]\npath = \"l1.json\"\nplace = \"dsp.l1\"\n";
    let read = move |p: &str| -> patchkit::Result<String> {
        Ok(objs[if p == "cf.json" { 0 } else { 1 }].to_string())
    };
    let lib = library(vec![Module::from_parts(text, &read).unwrap()]);
    let o = patchkit::pack::PackOptions {
        device: Some("dt2".into()),
        ..Default::default()
    };
    expect_err(
        patchkit::pack::pack_module(&lib, "t/run", &o),
        "only an image module can use",
    );
}

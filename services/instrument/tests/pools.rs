//! The pools the instrument service declares in its manifest (`[[service.resource]]` of `dks/module.toml`) are the limits the host enforces: the
//! registry's rows (`dkrt_sdk::instrument_registry::MAX_ROWS`) and the instances the firmware adapter admits (`IP_INSTANCES` of core/instrument-play,
//! word 2 of `instrument_runtime_policy`). The ledger refuses a module's claims against the manifest's numbers before the load; the host refuses the
//! same file against its own, so the two must agree.
use std::path::Path;

/// The `limit` of the `[[service.resource]]` named `name` in the manifest text.
fn pool_limit(manifest: &str, name: &str) -> u32 {
    let lines = manifest
        .lines()
        .skip_while(|l| l.trim() != "[[service.resource]]");
    let mut found = false;
    for line in lines {
        let l = line.split('#').next().unwrap_or("").trim();
        if l == "[[service.resource]]" {
            found = false;
        } else if let Some(v) = l.strip_prefix("name =") {
            found = v.trim().trim_matches('"') == name;
        } else if let Some(v) = l.strip_prefix("limit =") {
            if found {
                return v.trim().parse().expect("a number limit");
            }
        }
    }
    panic!("no pool {name} in the manifest")
}

#[test]
fn the_manifest_pools_are_the_limits_of_the_host() {
    let root = Path::new(env!("CARGO_MANIFEST_DIR"));
    let manifest = std::fs::read_to_string(root.join("dks/module.toml")).unwrap();
    assert_eq!(
        pool_limit(&manifest, "rows"),
        dkrt_sdk::instrument_registry::MAX_ROWS as u32
    );
    let header = std::fs::read_to_string(
        root.join("../../runtime/platform/instrument-play/src/cf/instances.h"),
    )
    .unwrap();
    let instances: u32 = header
        .lines()
        .find_map(|l| l.strip_prefix("#define IP_INSTANCES "))
        .map(|v| v.trim().trim_end_matches('u').parse().unwrap())
        .expect("IP_INSTANCES");
    assert_eq!(pool_limit(&manifest, "tracks"), instances);
}

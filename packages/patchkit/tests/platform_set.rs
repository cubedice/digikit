//! Every patch set of every device fits the capabilities the runtime keeps of an image (`PLATFORM_MAX`): the runtime's built-in services, then the platform modules
//! (adapters) of the set, which `patchkit apply` lists in the image's `platform_set` entry. A set with more would have its last adapters dropped on the device, and the
//! modules that require them refused at the boot (`E_MISSING`).
use patchkit::apply;
use patchkit::module::{Library, ModuleRole};
use std::path::PathBuf;

fn root() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../..")
}

#[test]
fn every_patch_set_lists_no_more_platform_modules_than_the_runtime_keeps() {
    let Some(lib) = Library::scan_repo_or_skip(&root()) else {
        return;
    };
    let room = apply::platform_set_room();
    let mut seen = 0;
    for dev in patchkit::devdata::all() {
        for (set, ids) in &dev.patch_sets {
            let (ids, _) = lib.with_requires(ids).unwrap();
            let order = apply::order_modules(&lib, &ids).unwrap();
            let adapters = order
                .iter()
                .filter(|id| lib.get(id).unwrap().manifest.module.role == Some(ModuleRole::Adapter))
                .count();
            assert!(
                adapters <= room,
                "{} {set}: {adapters} platform modules, the runtime keeps {room}",
                dev.short
            );
            seen += 1;
        }
    }
    assert!(seen > 0, "no patch set was read");
    assert!(apply::platform_set_fits(room, "a device").is_ok());
    assert!(apply::platform_set_fits(room + 1, "a device").is_err());
}

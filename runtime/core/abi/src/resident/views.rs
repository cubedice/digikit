//! `Views`: pointers to the resident statics the package reads and writes. The resident core owns the statics (host tools peek them by symbol); the package holds the
//! pointers. The layout of what each pointer reaches is part of the major version of the table (`resident.rs`, "Shared views"): `PackageState` (with `LogEntry`),
//! `BootSummary` and the index of the module entries (`ModuleEntry`, in the package's arena blocks).
use super::boot_summary::BootSummary;
use crate::module::ModuleEntry;
use crate::runtime_state::PackageState;
use crate::REC_CEIL;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct Views {
    /// `DKRT_STATE`.
    pub state: *mut PackageState,
    /// `DKRT_BOOT`.
    pub boot_info: *mut BootSummary,
    /// `DKRT_INDEX`: the entry of each module record, null where the module has none. The package writes it (`ModuleIndex`); the resident reads it after it checks the address and
    /// the magic.
    pub index: *mut [*mut ModuleEntry; REC_CEIL],
    /// The resident statics of the fork's persistent V2 instrument host (appended, minor 6): the image adapters read `dkrt_instrument_type` and
    /// `dkrt_instrument_generation` (from `words`) and the tests read the diagnostics by symbol; the package's coordinator writes them.
    pub instrument: InstrumentViews,
}

/// `DKRT_INSTRUMENT_WORDS` (type and generation of the published instrument, 0 while none), `DKRT_INSTRUMENT_FILE`, `DKRT_INSTRUMENT_SESSION`,
/// `DKRT_INSTRUMENT_LOAD` and `DKRT_INSTRUMENT_BINDING`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct InstrumentViews {
    pub words: *mut [u32; 2],
    pub file: *mut [u32; 4],
    pub session: *mut [u32; 3],
    pub load: *mut [u32; 6],
    pub binding: *mut dkrt_sdk::instrument_provider::Binding,
}

// The pointers name resident statics for the whole run of the system; the views are built once and only read.
unsafe impl Sync for Views {}

//! The registry state of the machines service (`DKRT_REG`: who owns each reserved machine, parameter and page row), its row counts and the texts of a machine row.
use dkrt_abi::core_api::CoreApi;
use dkrt_abi::mem::iw;
use dkrt_abi::shared::Shared;
use dkrt_sdk::*;
use dkrt_svc_rows::rows_info::{w, RegState, MACH_TEXT};
use dkrt_svc_rows::RowTable;

/// The owner of machine row `k` (a module record + 1; 0: free, held as a MISSING placeholder, or `k` past the rows): what the machine-type table says (`RowTable::consumer`, one
/// byte, so any task may ask). The table is the one owner of who leases a row; the service keeps no copy.
pub fn mach_owner<C: CoreApi>(core: &C, types: &RowTable, k: usize) -> u8 {
    if k < MAX_MACH {
        types.consumer(core, types.first() + k as u32)
    } else {
        0
    }
}

/// The owners of all machine rows (`mach_owner` for each).
pub(crate) fn mach_owners<C: CoreApi>(core: &C, types: &RowTable) -> [u8; MAX_MACH] {
    types.consumers(core)
}

/// The machine-type table the running service opened (`RowTable::CLOSED` while no service runs), for the runtime's query `Machines::id_taken`, which has no owner:
/// the fork's V2 instrument loader asks it while it loads a module, maybe inside another call of the owner. A `Shared` cell of this crate, written by `start_in` and
/// `stop`; the handle is `Copy`, and the table answers `consumer` from any task.
static TYPES: Shared<RowTable> = Shared::new(RowTable::CLOSED);

/// Keep the opened machine-type table for `type_taken` (`start_in`), or forget it (`RowTable::CLOSED`, at `stop`).
pub fn set_types<C: CoreApi>(core: &C, types: RowTable) {
    TYPES.with(core, |t| *t = types);
}

/// Machine row `k` (of type `t`, in the run-time range of `inf`) is in use: a module leases it, or its name is not empty (the image or a module filled it). The load
/// check refuses a module's type then (`E_TYPE_USED`, `ck_records`), with the same rule.
///
/// # Safety
/// `inf` is the registry's table; `t` is a type of its rows.
pub(crate) unsafe fn row_used<C: CoreApi>(
    core: &C,
    types: &RowTable,
    inf: *const u32,
    t: u32,
    k: usize,
) -> bool {
    let row = iw(inf, w::M_ROWS) + (t - iw(inf, w::M_FIRST)) * iw(inf, w::M_ROW_SIZE);
    let name = core.rd(row + iw(inf, w::O_NAME));
    mach_owner(core, types, k) != 0 || (name != 0 && core.rd8(name) != 0)
}

/// Whether machine type `t` is taken in the machine rows (`row_used`, the rule of the load check). A type outside the run-time range, every type without a registry, and
/// every type while no service holds the machine-type table count as taken: the service cannot place it. The answer of `Machines::id_taken`; it reads the table and the
/// image's row, never the owner's state.
///
/// # Safety
/// The registry's words come from the image through the core.
pub unsafe fn type_taken<C: CoreApi>(core: &C, t: u32) -> bool {
    let inf = dkrt_svc_rows::rows_info(core);
    if inf.is_null() {
        return true;
    }
    let types = TYPES.with(core, |t| *t);
    if types.capacity() == 0 {
        return true;
    }
    let Some(k) = t.checked_sub(iw(inf, w::M_DYN0)) else {
        return true;
    };
    if k >= iw(inf, w::M_DYN_N) || k as usize >= MAX_MACH || t < iw(inf, w::M_FIRST) {
        return true;
    }
    row_used(core, &types, inf, t, k as usize)
}

/// The code of the first run-time parameter row (a row `k` has code `param_first + k`); `u32::MAX` without a registry.
pub fn param_first<C: CoreApi>(core: &C) -> u32 {
    unsafe {
        let inf = dkrt_svc_rows::rows_info(core);
        if inf.is_null() {
            u32::MAX
        } else {
            iw(inf, w::P_DYN0)
        }
    }
}

/// The reserved machine, parameter and page rows as (rows the registry has, rows in use); (0, 0) without a registry (for CAPACITY).
pub(crate) unsafe fn counts<C: CoreApi>(core: &C, s: &RegState) -> [(u32, u32); 3] {
    let inf = dkrt_svc_rows::rows_info(core);
    if inf.is_null() {
        return [(0, 0); 3];
    }
    let used = |o: &[u8]| {
        let mut n = 0;
        let mut k = 0;
        while k < o.len() {
            if o[k] != 0 {
                n += 1;
            }
            k += 1;
        }
        n
    };
    [
        (iw(inf, w::M_DYN_N), used(&mach_owners(core, &s.types))),
        (iw(inf, w::P_DYN_N), s.params.used(core)),
        (iw(inf, w::PG_DYN_N), used(&s.page_owner)),
    ]
}

pub(crate) const KNOB_PARAM: u32 = 0x8000_0000;
pub(crate) const MAX_MACH: usize = limits::MACHINE_ROWS;
pub(crate) const MAX_PARAM: usize = limits::PARAM_ROWS;
pub(crate) const MAX_PAGE: usize = limits::PAGE_ROWS;
pub(crate) const KNOBS: usize = limits::PAGE_KNOBS;

/// The texts of machine row `k`: the long and short name copied into the row's own buffers (`MACH_TEXT` bytes each) and their firmware string representations
/// (upper-cased when `upper`). Returns the representations. One copy of the code for a module's rows and for the MISSING placeholder.
#[inline(never)]
pub(crate) unsafe fn machine_text(
    s: &mut RegState,
    k: usize,
    long: *const u8,
    short: *const u8,
    upper: bool,
) -> (u32, u32) {
    copy_text(s.s.mach_name[k].as_mut_ptr(), long, MACH_TEXT);
    copy_text(s.s.mach_short[k].as_mut_ptr(), short, MACH_TEXT);
    (
        dkrt_svc_rows::make_rep(
            s.s.rep_long[k].as_mut_ptr(),
            s.s.mach_name[k].as_ptr(),
            upper,
        ),
        dkrt_svc_rows::make_rep(
            s.s.rep_short[k].as_mut_ptr(),
            s.s.mach_short[k].as_ptr(),
            upper,
        ),
    )
}

pub(crate) unsafe fn copy_text(dst: *mut u8, src: *const u8, n: usize) {
    let mut i = 0;
    while i < n {
        *dst.add(i) = *src.add(i);
        i += 1;
    }
}

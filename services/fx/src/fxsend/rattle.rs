//! RATTLE's cell of the send page (docs/plans/rattle-track-fx.md, step 3). The image adapter core/rattle puts `RAT` on cell H of the Track FX extension page, the
//! page of the send cells, and opens its detail view from there (core/rattle `src/cf/ui.c`, through core/fxview). The page must then be in the FX key's list also
//! without a send effect: while the image has RATTLE, the count cell of the key list says 2 (`publish_count`). It is set when the file starts, before the main
//! screen view is built (as a send effect's cell is), so the page is there from the boot on.
//!
//! The seam is core/rattle's image table `rattle_fx`, an `[[info]]` entry found by name, version 1 (`src/cf/rattle.h` of core/rattle): the magic, the version, the
//! cell RATTLE owns, and one word this service writes: the page's code (`page_first + slots`, the number the hook `fxp_acc` answers with the send row). The views of
//! core/rattle act only on that page and only once the code is in. A table of another magic or version, or one whose cell a send effect could take, is an image
//! this file does not know: no RATTLE page (the image and fx.dks are installed together when the version changes).
use super::*;
use core::ptr::{addr_of_mut, read_volatile, write_volatile};
use dkrt_abi::core_api::CoreApi;
use dkrt_abi::mem::iw;

/// The name of the table.
pub const RATTLE_FX_HASH: u32 = crate::fxpage::fnv1a(b"rattle_fx");
/// "RTF1" and the version this file knows.
pub const RATTLE_FX_MAGIC: u32 = 0x5254_4631;
pub const RATTLE_FX_VERSION: u32 = 1;
/// The words of the table: magic, version, cell (0 to 7: A to H), the page's code (written here).
const T_MAGIC: usize = 0;
const T_VERSION: usize = 1;
const T_CELL: usize = 2;
const T_PAGE: usize = 3;

/// The table of core/rattle while this file serves it, else 0 (no RATTLE in the image, another version, or no send page).
#[no_mangle]
pub static mut DKRT_FXS_RATTLE: usize = 0;

/// Is RATTLE's cell on the send page (its page is offered without a send effect)?
pub fn admitted() -> bool {
    // SAFETY: a word of this file, written by `setup` on the UI task
    unsafe { read_volatile(addr_of_mut!(DKRT_FXS_RATTLE)) != 0 }
}

/// Find core/rattle's table (`Fx::start`, once the table of the effect pages is bound), write the page's code into it and publish the key list's count.
pub unsafe fn setup<C: CoreApi>(core: &C) {
    write_volatile(addr_of_mut!(DKRT_FXS_RATTLE), 0);
    let inf = info(core);
    let p = core.info(RATTLE_FX_HASH) as *mut u32;
    if inf.is_null() || p.is_null() {
        return;
    }
    if read_volatile(p.add(T_MAGIC)) != RATTLE_FX_MAGIC
        || read_volatile(p.add(T_VERSION)) != RATTLE_FX_VERSION
    {
        return;
    }
    // the send cells are the first `cells` of the page: RATTLE's must be past them
    let cell = read_volatile(p.add(T_CELL));
    if cell >= 8 || cell < iw(inf, w::CELLS).min(SEND_MAX as u32) {
        return;
    }
    write_volatile(p.add(T_PAGE), iw(inf, w::FIRST) + iw(inf, w::PAGES));
    write_volatile(addr_of_mut!(DKRT_FXS_RATTLE), p as usize);
    publish_count(core, inf);
}

/// Forget the table (the host tests' reset between two cores).
pub fn reset() {
    // SAFETY: a host test calls it between runs
    unsafe { write_volatile(addr_of_mut!(DKRT_FXS_RATTLE), 0) }
}

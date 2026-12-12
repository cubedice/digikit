//! What the loader needs of the file store, the arena and the module entry, as the trait [`Images`] (docs/plans/runtime-and-services.md section 13.2, R12-3a). The real type
//! calls the store, the arena and the module entry; the fakes of the host tests log the calls. One real implementation, so there is no `dyn`.

use dkrt_abi::dev_addr::DevAddr;
use dkrt_abi::module::Ctx;

/// A staged file: `size` bytes at `ptr`, valid until the next `stage`.
#[derive(Clone, Copy)]
pub struct Staged {
    pub ptr: *const u8,
    pub size: u32,
    /// The content hash of the file (the first four bytes of the store entry's hash slot, big endian); 0 when the images do not know it.
    pub hash: u32,
}

/// An arena block: the host pointer to write through, and the device address the module sees (the same value on the device).
#[derive(Clone, Copy)]
pub struct Block {
    pub ptr: *mut u8,
    pub addr: DevAddr,
}

/// A file of persistent V2 instruments after the loader placed it, handed to their owner (`Images::queue_instruments`). The module's arena block holds
/// the copy of the keys table. The owner takes a separate output block (`admit_instruments` says its size). The DSP section stays in the file:
/// `section_off` is where it starts there, and the owner stages the file again when it admits the section (the file the loader staged last:
/// `RealImages::stage`). The device's owner reads the image from the file a third time while it sends it, relocating it chunk by chunk into the
/// output buffer (`dkrt_sdk::instrument_stream`), so the arena never holds the DSP image.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct InstrumentLoad {
    pub rec: usize,
    /// The selection index the file was loaded for.
    pub selection: u32,
    pub image_size: u32,
    pub keys: u32,
    pub keys_size: u32,
    pub section_off: u32,
    pub section_size: u32,
    pub output: u32,
    pub output_size: u32,
    /// The addresses of `init`, `tick` and `menu` (0: none); the owner publishes them with the CF side (`Loader::publish_v2`).
    pub init: u32,
    pub tick: u32,
    pub menu: u32,
}

/// Where a module's bytes come from and where they go: the file store, the runtime's import table, the arena, the calls into module code and the owner
/// of persistent V2 instruments.
pub trait Images {
    /// Read the file at the NUL-terminated store `path` into the staging buffer. Errors are the loader's result codes (`E_NOT_FOUND`, `E_SHA`, ...).
    unsafe fn stage(&mut self, path: *const u8) -> Result<Staged, i32>;
    /// A block of at least `n` bytes; `None` when none fits.
    unsafe fn alloc(&mut self, n: u32) -> Option<Block>;
    /// A block of at least `n` bytes for short-lived use (placed at the top of the arena); `None` when none fits. A fake without an arena shape gives `alloc`'s block.
    unsafe fn alloc_tail(&mut self, n: u32) -> Option<Block> {
        self.alloc(n)
    }
    unsafe fn free(&mut self, addr: DevAddr);
    /// The address of the import `name` (NUL-terminated), 0 when the runtime has none (`import_addr`).
    unsafe fn import_addr(&mut self, name: *const u8) -> u32;
    /// The address of the service-only import `name` (`SVC_IMPORTS`: the `dkc_*` of interface C, `dk_provider_declare_row`, `dkc_panic`), 0 when there is none. The loader
    /// asks only for a file of role 1, after `import_addr`.
    unsafe fn svc_import_addr(&mut self, _name: *const u8) -> u32 {
        0
    }
    /// The module whose absence leaves the import `name` without an address (`import_needs`).
    unsafe fn import_needs(&mut self, name: *const u8) -> Option<&'static str>;
    /// The files of the store whose path starts with `prefix` (NUL-terminated), in path order, at most `max` into `out`: the count, or a negative code (`E_BUSY`).
    unsafe fn list(
        &mut self,
        prefix: *const u8,
        out: *mut dkrt_sdk::DkrtStoreEntry,
        max: u32,
    ) -> i32;
    /// Call `init` of module record `rec` (the address `init` in module memory) with its context; its result.
    /// The address range of the package image loaded at `base` (`size` bytes): the extent a provider row and its part tables must lie in. The device's is the image itself; a host
    /// test's rows are statics of the test binary, so its fakes answer the whole address space.
    fn image_extent(&mut self, base: u32, size: u32) -> core::ops::Range<usize> {
        base as usize..(base as usize).saturating_add(size as usize)
    }
    unsafe fn enter_init(&mut self, rec: usize, init: u32, ctx: *const Ctx) -> i32;
    unsafe fn enter_fini(&mut self, rec: usize, fini: u32, ctx: *const Ctx);
    /// The owner of persistent V2 instruments (core/instrument-play) drains or owns the DSP link during a transaction: no load starts until this is
    /// true. Without an owner it always is.
    unsafe fn instruments_idle(&mut self) -> bool {
        true
    }
    /// Admit the version 7 or 8 DSP section of the staged file, for selection index `selection`: the bytes of the output buffer the owner needs
    /// to send its relocated image, or the refusal (`E_CONTRACT`: no owner, or it has a load in flight; `E_FORMAT`: a section or machine keys it does not take).
    unsafe fn admit_instruments(&mut self, _section: &[u8], _selection: u32) -> Result<u32, i32> {
        Err(dkrt_sdk::E_CONTRACT)
    }
    /// Give the placed load and its output block to the owner. It transfers the DSP side over the UI-loop passes and then publishes the CF side.
    unsafe fn queue_instruments(&mut self, _load: InstrumentLoad) {}
}

/// The store, the arena and the module entry of the device.
pub struct RealImages;

/// The images of the loader static: the device's, and in host tests the cleanup tests' wrapper that checks the order of the take-down.
#[cfg(not(test))]
pub(crate) type DeviceImages = RealImages;
#[cfg(not(test))]
pub(crate) const DEVICE_IMAGES: DeviceImages = RealImages;
#[cfg(test)]
pub(crate) type DeviceImages = crate::package::fake_checked_images::CheckedImages;
#[cfg(test)]
pub(crate) const DEVICE_IMAGES: DeviceImages = crate::package::fake_checked_images::CheckedImages;

/// The store file `RealImages::stage` loaded last (UI task only): a V2 file's owner keeps it to read the DSP section again.
static mut LAST_STAGED: Option<dkrt_abi::storage::StoreFile> = None;

impl Images for RealImages {
    unsafe fn stage(&mut self, path: *const u8) -> Result<Staged, i32> {
        let found = crate::package::resident::store::find(path)?;
        let r = crate::package::resident::store::load_to_stage(&found);
        if r != dkrt_sdk::OK {
            return Err(r);
        }
        // The owner of a V2 file stages this file again for its DSP section (queue_instruments).
        LAST_STAGED = Some(found);
        Ok(Staged {
            ptr: crate::package::resident::store::stage() as *const u8,
            size: found.size,
            hash: u32::from_be_bytes([found.sha[0], found.sha[1], found.sha[2], found.sha[3]]),
        })
    }
    unsafe fn list(
        &mut self,
        prefix: *const u8,
        out: *mut dkrt_sdk::DkrtStoreEntry,
        max: u32,
    ) -> i32 {
        crate::package::resident::store::list(prefix, out, max)
    }
    unsafe fn alloc(&mut self, n: u32) -> Option<Block> {
        let a = crate::package::resident::arena::alloc(n);
        if a.is_null() {
            None
        } else {
            Some(Block {
                ptr: a.ptr(),
                addr: a,
            })
        }
    }
    unsafe fn alloc_tail(&mut self, n: u32) -> Option<Block> {
        let a = crate::package::resident::arena::alloc_tail(n);
        if a.is_null() {
            None
        } else {
            Some(Block {
                ptr: a.ptr(),
                addr: a,
            })
        }
    }
    unsafe fn free(&mut self, addr: DevAddr) {
        crate::package::resident::arena::free(addr);
    }
    // host tests link no device imports (as `platform.rs`): the real loader of the cleanup tests resolves none
    unsafe fn import_addr(&mut self, name: *const u8) -> u32 {
        #[cfg(test)]
        {
            let _ = name;
            0
        }
        #[cfg(not(test))]
        crate::package::imports::import_addr(name)
    }
    unsafe fn svc_import_addr(&mut self, name: *const u8) -> u32 {
        crate::package::svc_imports::svc_import_addr(name)
    }
    unsafe fn import_needs(&mut self, name: *const u8) -> Option<&'static str> {
        #[cfg(test)]
        {
            let _ = name;
            None
        }
        #[cfg(not(test))]
        crate::package::imports::import_needs(name)
    }
    unsafe fn enter_init(&mut self, rec: usize, init: u32, ctx: *const Ctx) -> i32 {
        let call: unsafe extern "C" fn(*const Ctx) -> i32 = core::mem::transmute(init as usize);
        crate::package::resident::dlog::call_init(rec, call, ctx)
    }
    unsafe fn enter_fini(&mut self, rec: usize, fini: u32, ctx: *const Ctx) {
        #[cfg(test)]
        {
            let _ = ctx;
            crate::package::cleanup_tests::fini(rec, fini);
        }
        #[cfg(not(test))]
        {
            let call: unsafe extern "C" fn(*const Ctx) = core::mem::transmute(fini as usize);
            crate::package::resident::dlog::call_fini(rec, call, ctx);
        }
    }
    unsafe fn instruments_idle(&mut self) -> bool {
        crate::package::instrument::legacy_policy()
            == dkrt_sdk::instrument_coordinator::LegacyPolicy::Run
    }
    unsafe fn admit_instruments(&mut self, section: &[u8], selection: u32) -> Result<u32, i32> {
        use crate::package::instrument::pending;
        // the admission policy comes from the firmware adapter only; one V2 file at a time
        if pending::policy().is_none() || pending::occupied() {
            return Err(dkrt_sdk::E_CONTRACT);
        }
        let Some(limits) = pending::descriptor_limits() else {
            return Err(dkrt_sdk::E_CONTRACT);
        };
        let Ok(section) = dkrt_sdk::instrument_section::Section::parse(
            section,
            crate::package::resident::platform::device(),
            limits,
        ) else {
            return Err(dkrt_sdk::E_FORMAT);
        };
        if crate::package::instrument::resolve_types(&section, selection).is_err() {
            return Err(dkrt_sdk::E_FORMAT);
        }
        // a chunk and two sector buffers, whatever the image's size: the image is streamed from the file (`pending::prepare`)
        Ok(pending::UPLOAD_BUFFER)
    }
    unsafe fn queue_instruments(&mut self, l: InstrumentLoad) {
        use crate::package::instrument::pending;
        pending::queue(pending::Pending::new(
            l.rec,
            l.selection,
            l.image_size,
            l.keys,
            l.keys_size,
            LAST_STAGED,
            l.section_off,
            l.section_size,
            l.output,
            l.output_size,
            l.init,
            l.tick,
            l.menu,
        ));
    }
}

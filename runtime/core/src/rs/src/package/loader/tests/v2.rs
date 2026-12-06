//! A file of persistent V2 instruments over the fakes: the loader places the resident image, hands its transfer block to the owner and publishes
//! nothing; the owner publishes the CF side later (`publish_v2`). The owner is `FakeImages` (`v2_idle`, `v2_admit`, the `Admit` and `Queue` events).
use super::super::package::{Entries, Flight};
use super::*;
use crate::package::records::RecordBlock;

const SECTION: usize = dkheader::fixtures::V2_SECTION_BYTES;
/// The fixture module: a 32-byte image without bss, and an empty keys table of 8 bytes.
const IMAGE: u32 = 32;
const KEYS: u32 = 8;
/// The output buffer the real owner and the host fit use.
const OUTPUT: u32 = dkheader::instrument::UPLOAD_BUFFER;
/// The keys table and padded payload in the resident block.
const KEYS_AT: u32 = 32;
const PAYLOAD: u32 = 48;
const TRANSFER: u32 = 2 * FIRST_ADDR;

/// The fixture module with the canonical V2 section (`dkheader::fixtures`) as its DSP section.
fn v2_file() -> Vec<u8> {
    let mut v = module_file();
    let at = v.len() as u32;
    v.extend_from_slice(&dkheader::fixtures::v2_section());
    put(&mut v, dkheader::H_DSP_OFF, at);
    put(&mut v, dkheader::H_DSP_SIZE, SECTION as u32);
    seal(&mut v);
    v
}

/// A loader over the V2 file whose owner admits it for selection index 3.
unsafe fn v2_loader() -> Fake {
    let mut l = loader_of(Init::Ok, v2_file());
    l.m.v2_admit = Ok(OUTPUT);
    l
}

/// The bytes of the live block at `addr`.
unsafe fn block(l: &Fake, addr: u32) -> &[u8] {
    let b =
        l.m.live
            .iter()
            .find(|b| b.0 == addr)
            .expect("the block is live");
    core::slice::from_raw_parts(b.1.as_ptr() as *const u8, b.1.len() * 16)
}

#[test]
fn a_v2_file_hands_its_separate_transfer_block_to_the_owner_unpublished() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        let file = v2_file();
        let mut l = v2_loader();
        assert_eq!(boot_idx::with(3, || l.load(PATH.as_ptr())), LOADING);
        let base = FIRST_ADDR;
        // the owner saw the whole section, for the selection of this load
        assert!(l.m.log.contains(&Ev::Admit(SECTION, 3)));
        // The resident block holds the image, copied keys and record tail. The owner receives a separate output block.
        let size = RecordBlock::new(PAYLOAD, None).bytes();
        let allocs: Vec<_> =
            l.m.log
                .iter()
                .filter(|e| matches!(e, Ev::Alloc(..)))
                .copied()
                .collect();
        assert_eq!(
            allocs,
            vec![Ev::Alloc(base, size), Ev::Alloc(TRANSFER, OUTPUT)]
        );
        let enrolled = records::index()
            .get(0)
            .expect("the placement enrolled the record");
        assert_eq!((enrolled.block(), enrolled.block_bytes()), (base, size));
        let mem = block(&l, base);
        let keys_off = file.len() - SECTION - KEYS as usize;
        assert_eq!(
            &mem[KEYS_AT as usize..(KEYS_AT + KEYS) as usize],
            &file[keys_off..keys_off + KEYS as usize]
        );
        // The needs reader counts the resident payload and the separately aligned transfer block.
        let needs = dkheader::needs_of_v2(&mut &file[..]).unwrap();
        let device_block = dkheader::record_block_bytes(PAYLOAD, false);
        assert_eq!(
            (needs.base.arena, needs.base.arena_xfer),
            (
                dkheader::arena_block(device_block).unwrap(),
                dkheader::arena_block(OUTPUT).unwrap(),
            )
        );
        // the load went to the owner, with the addresses of its parts
        assert_eq!(
            *l.m.log.last().unwrap(),
            Ev::Queue(InstrumentLoad {
                rec: 0,
                selection: 3,
                image_size: IMAGE,
                keys: base + KEYS_AT,
                keys_size: KEYS,
                section_off: (file.len() - SECTION) as u32,
                section_size: SECTION as u32,
                output: TRANSFER,
                output_size: OUTPUT,
                init: base,
                tick: 0,
                menu: 0,
            })
        );
        // the record is taken and holds the block, but nothing is published: no init, no registry row, no count of a load
        let m = records::module(0);
        assert_eq!((m.used, m.base, m.size, st().loads), (2, base, PAYLOAD, 0));
        assert!(!l.m.log.iter().any(|e| matches!(e, Ev::Init(..))));
        assert!(l.r.log.is_empty());
    }
}

#[test]
fn no_load_starts_while_the_instrument_owner_is_busy() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        // any file: the plain module of the other tests
        let mut l = loader(Init::Ok);
        l.m.v2_idle = false;
        assert_eq!(l.load(PATH.as_ptr()), E_DSP_XFER);
        assert!(l.m.log.is_empty(), "the file is not even staged");
        l.m.v2_idle = true;
        assert_eq!(l.load(PATH.as_ptr()), OK);
    }
}

#[test]
fn a_v2_file_the_owner_refuses_takes_nothing() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        // without an owner (the fake's default, as a device without core/instrument-play): E_CONTRACT
        let mut l = loader_of(Init::Ok, v2_file());
        assert_eq!(l.load(PATH.as_ptr()), E_CONTRACT);
        // an owner that does not take the section or its machine keys
        l.m.v2_admit = Err(E_FORMAT);
        assert_eq!(l.load(PATH.as_ptr()), E_FORMAT);
        assert!(!l
            .m
            .log
            .iter()
            .any(|e| matches!(e, Ev::Alloc(..) | Ev::Queue(..))));
        assert!(l.m.live.is_empty());
        assert_eq!(records::module(0).used, 0);
        assert!(records::index().get(0).is_none());
        // the record is free: the same file loads once the owner admits it
        l.m.v2_admit = Ok(OUTPUT);
        assert_eq!(l.load(PATH.as_ptr()), LOADING);
        assert_eq!(records::module(0).used, 2);
    }
}

#[test]
fn a_v2_file_that_finds_no_memory_is_not_handed_over() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        for rejected in [1, 2] {
            let mut l = v2_loader();
            l.m.fail_alloc = Some(rejected);
            assert_eq!(l.load(PATH.as_ptr()), E_NOMEM);
            assert!(!l
                .m
                .log
                .iter()
                .any(|e| matches!(e, Ev::Queue(..) | Ev::Init(..))));
            assert_eq!(records::module(0).used, 0);
            assert!(records::index().get(0).is_none());
            assert!(l.m.live.is_empty());
        }
    }
}

#[test]
fn abandoning_a_placed_v2_package_releases_the_unqueued_transfer_block() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        let mut l = v2_loader();
        let id = PackageId(0);
        let mut flight = Flight::new();
        assert_eq!(
            l.package_place(id, PATH.as_ptr(), &mut flight),
            Ok(FIRST_ADDR)
        );
        assert_eq!(
            l.m.live.iter().map(|b| b.0).collect::<Vec<_>>(),
            vec![FIRST_ADDR, TRANSFER]
        );
        assert!(l.package_free(id));
        assert!(l.m.live.is_empty());
        assert!(!l
            .m
            .log
            .iter()
            .any(|e| matches!(e, Ev::Queue(..) | Ev::Init(..))));

        assert!(l.package_place(id, PATH.as_ptr(), &mut flight).is_ok());
        assert_eq!(l.package_link(id, &[], &mut flight), Ok(()));
        assert_eq!(
            l.package_start(id, &mut flight, &mut Entries::new()),
            Ok(())
        );
        assert!(
            matches!(l.m.log.last(), Some(Ev::Queue(InstrumentLoad { output, .. })) if *output == 4 * FIRST_ADDR)
        );
    }
}

#[test]
fn the_owner_publishes_the_cf_side_for_the_selection_of_the_load() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        let mut l = v2_loader();
        assert_eq!(boot_idx::with(3, || l.load(PATH.as_ptr())), LOADING);
        let base = FIRST_ADDR;
        // later, with another selection index current: the keys come from the copy in the block
        let keys = block(&l, base).as_ptr().add(KEYS_AT as usize);
        boot_idx::with(5, || {
            assert_eq!(l.publish_v2(0, keys, KEYS, base, 0, IMAGE, 3), OK);
            assert_eq!(
                boot_idx::get(),
                5,
                "the current selection index is put back"
            );
        });
        assert!(l.m.log.contains(&Ev::Init(0, base)));
        assert_eq!(l.r.log, vec![Ev::Add(0)]);
        assert_eq!((records::module(0).used, st().loads), (1, 1));
        // The owner still holds the transfer block after publication, until it releases its link.
        assert_eq!(
            l.m.live.iter().map(|b| b.0).collect::<Vec<_>>(),
            vec![base, TRANSFER]
        );
    }
}

#[test]
fn a_failed_publication_undoes_init_and_leaves_the_block_to_the_owner() {
    let _g = LOCK.lock_with_package().unwrap_or_else(|e| e.into_inner());
    unsafe {
        let mut l = v2_loader();
        assert_eq!(boot_idx::with(3, || l.load(PATH.as_ptr())), LOADING);
        let base = FIRST_ADDR;
        l.m.init = Init::Fails(E_INIT);
        let keys = block(&l, base).as_ptr().add(KEYS_AT as usize);
        assert_eq!(l.publish_v2(0, keys, KEYS, base, 0, IMAGE, 3), E_INIT);
        assert_eq!(
            l.r.log,
            vec![Ev::Remove(0)],
            "nothing was added, the undo still asks the registry"
        );
        assert_eq!(st().loads, 0);
        // The owner still holds both allocations. It detaches the DSP side before asking the loader to give back the module block.
        assert_eq!(
            l.m.live.iter().map(|b| b.0).collect::<Vec<_>>(),
            vec![base, TRANSFER]
        );
        assert!(!l
            .m
            .log
            .iter()
            .any(|e| matches!(e, Ev::Free(a) if *a == base)));
        // a keys table that is not one is refused before init runs
        l.m.log.clear();
        assert_ne!(
            l.publish_v2(0, block(&l, base).as_ptr(), KEYS, base, 0, IMAGE, 3),
            OK
        );
        assert!(!l.m.log.iter().any(|e| matches!(e, Ev::Init(..))));
        l.free_unstarted(0);
        assert!(records::index().get(0).is_none());
        assert_eq!(
            l.m.live.iter().map(|b| b.0).collect::<Vec<_>>(),
            vec![TRANSFER]
        );
    }
}

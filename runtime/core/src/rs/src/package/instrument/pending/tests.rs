use super::{upload_budget, LinkProgress, Pending, UPLOAD_BUFFER};
use crate::fake_platform::test_arena::TestArena;
use crate::package::resident::arena;

#[test]
fn drain_returns_the_upload_block_before_publication_or_final_cleanup() {
    let _arena = TestArena::lock();
    unsafe {
        crate::arena::init();
        let before = arena::stats();
        for (phase, ready) in [(5, 6), (7, 3)] {
            let scratch = arena::alloc(UPLOAD_BUFFER);
            assert!(!scratch.is_null());
            let mut pending = Pending::new(
                0,
                0,
                0,
                0,
                0,
                None,
                0,
                0,
                scratch.get(),
                UPLOAD_BUFFER,
                0,
                0,
                0,
            );
            pending.phase = phase;
            pending.complete_link_release(LinkProgress::Pending);
            assert!(crate::arena::is_live(scratch));
            assert_eq!(pending.phase, phase);

            pending.phase = 9;
            pending.complete_link_release(LinkProgress::Released);
            assert!(
                crate::arena::is_live(scratch),
                "a blocked load keeps its scratch"
            );
            pending.phase = phase;
            pending.complete_link_release(LinkProgress::Released);
            assert!(!crate::arena::is_live(scratch));
            assert_eq!(
                (pending.output, pending.output_size, pending.phase),
                (0, 0, ready)
            );
            assert_eq!(arena::stats(), before);
        }
    }
}

#[test]
fn upload_budget_covers_admitted_image_and_zero_fill_with_a_fixed_ceiling() {
    for (bytes, budget) in [
        (1, 2000),
        (65536, 2000),
        (65537, 4000),
        (207368 + 2240, 8000),
        (0x80000, 16000),
    ] {
        assert_eq!(upload_budget(bytes), Some(budget));
    }
    for bytes in [0, 0x80001, u32::MAX] {
        assert_eq!(upload_budget(bytes), None);
    }
}

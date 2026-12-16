use super::Owner;

/// The service looks the adapters' functions up by the hash of their names in the image's info table (the assembly test reads the table).
#[test]
fn the_functions_of_the_adapters_are_looked_up_by_their_names() {
    assert_eq!(super::BIND_HASH, dkheader::name_hash("phrase_bind"));
    assert_eq!(super::UI_TICK_HASH, dkheader::name_hash("phrase_ui_tick"));
    assert_eq!(super::SENDS_HASH, dkheader::name_hash("phrase_sends"));
}

// Local owner instances exercise the same transition code as the runtime
// without racing unrelated loader tests' global module/transport fixtures.
// The DSP loader checks free() before allocating the second phrase module;
// these tests cover the lifetime of that exclusive claim, not DSP ACKs.
#[test]
fn empty_owner_cannot_publish_or_revoke_a_page() {
    let mut o = Owner::EMPTY;
    assert!(o.free());
    assert!(!o.is_row(0));
    o.bind(0, |_| panic!("empty owner published"));
    o.remove(0, |_| panic!("empty owner revoked"));
    o.remove(1, |_| panic!("unrelated owner revoked"));
    assert!(o.free());
}

#[test]
fn a_claim_locks_only_its_own_fx_row() {
    let o = Owner { module: 3, row: 2 };
    assert!(!o.free()); // the loader must reject a second phrase claim
    assert!(o.is_row(2));
    assert!(!o.is_row(0));
    assert!(!o.is_row(3));
    let mut published = None;
    o.bind(2, |module| published = Some(module));
    assert_eq!(published, Some(3));
    o.bind(1, |_| panic!("another FX row published the phrase page"));
}

#[test]
fn removing_another_module_keeps_the_page_and_claim() {
    let mut o = Owner { module: 2, row: 1 };
    o.remove(1, |_| panic!("unrelated module revoked the page"));
    o.remove(0, |_| panic!("zero owner revoked the page"));
    assert!(!o.free());
    assert!(o.is_row(1));
    let mut module = 0;
    o.bind(1, |owner| module = owner);
    assert_eq!(module, 2);
}

#[test]
fn unload_revokes_before_freeing_and_repeated_cleanup_is_inert() {
    let mut o = Owner { module: 2, row: 4 };
    let mut revocations = 0;
    o.remove(2, |held| {
        assert!(!held.free());
        assert_eq!(held.module, 2);
        assert!(held.is_row(4));
        revocations += 1;
    });
    assert_eq!(revocations, 1);
    assert!(o.free());
    assert!(!o.is_row(4));
    o.bind(4, |_| panic!("unloaded page republished"));
    o.remove(2, |_| panic!("FX page and DSP cleanup revoked twice"));
}

#[test]
fn a_new_module_can_bind_after_the_previous_owner_unloads() {
    let mut o = Owner { module: 1, row: 0 };
    o.remove(1, |_| {});
    assert!(o.free());
    o = Owner { module: 5, row: 3 };
    let mut published = 0;
    o.bind(3, |module| published = module);
    assert_eq!(published, 5);
    o.bind(0, |_| panic!("previous owner's row remained bound"));
    o.remove(1, |_| panic!("previous owner revoked the replacement"));
    assert!(o.is_row(3));
    o.remove(5, |_| {});
    assert!(o.free());
}

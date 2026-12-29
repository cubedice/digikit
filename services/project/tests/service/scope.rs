//! The project scope without a current project.
use crate::*;
use dkrt_sdk::proto::{E_SET_NOKEY, E_SET_OFF};
use dkrt_sdk::OK;

#[test]
fn the_scope_is_off_without_a_current_project() {
    let mut r = Rig::new();
    let mut out = [0u8; 4];
    assert_eq!(r.p.scope_get(OWNER, b"k", &mut out), E_SET_NOKEY);
    assert_eq!(r.p.scope_put(OWNER, b"k", b"v"), E_SET_OFF);
    assert_eq!(r.p.scope_remove(OWNER, b"k"), E_SET_OFF);
    // the live mirror and -1 mean no project
    r.rec(4, b"X", 1);
    r.load(4);
    assert_eq!(r.p.scope_put(OWNER, b"k", b"v"), OK);
    r.load(0x80);
    assert_eq!(r.p.slot(), -1);
    assert_eq!(r.p.scope_put(OWNER, b"k", b"v"), E_SET_OFF);
    r.load(u32::MAX);
    assert_eq!(r.p.slot(), -1);
    assert!(r.p.current().is_err());
}

#[test]
fn a_first_save_without_a_prior_load_gives_the_editor_a_project() {
    let mut r = Rig::new();
    r.rec(0, b"FIRST", 1);
    r.hook_save(0);
    r.settle();
    assert_eq!(r.p.slot(), 0);
    assert_ne!(r.p.editor_epoch(&r.f, &r.pend), 0);
}

#[test]
fn the_editor_loses_its_token_during_load_and_gets_only_the_new_projects_data() {
    let mut r = Rig::new();
    let epoch = |r: &Rig| r.p.editor_epoch(&r.f, &r.pend);
    let owner = b"core/platform";
    let key = b"scenes";
    let mut out = [0; 1024];
    assert_eq!(epoch(&r), 0);
    r.rec(4, b"A", 1);
    r.rec(5, b"B", 2);
    r.load(4);
    let first = epoch(&r);
    assert_ne!(first, 0);
    assert_eq!(r.p.scope_put(owner, key, &[0x47; 1024]), OK);
    assert!(r.f.store.is_empty());
    r.hook_save(4);
    r.settle();
    assert_eq!(epoch(&r), first);
    assert_eq!(r.p.scope_put(owner, key, b"unsaved draft"), OK);
    r.hook_slot(5);
    assert_eq!(epoch(&r), 0); // setter ran before tick
    r.f.live_op = 1;
    r.pass();
    assert_eq!(epoch(&r), 0); // queued
    r.f.live_op = 0;
    r.pass();
    assert_eq!(epoch(&r), 0); // listing
    r.settle();
    let second = epoch(&r);
    assert_ne!(second, 0);
    assert_ne!(second, first);
    assert_eq!(r.p.scope_get(owner, key, &mut out), E_SET_NOKEY);
    r.load(4);
    assert_ne!(epoch(&r), first);
    assert_eq!(r.p.scope_get(owner, key, &mut out), 1024);
    assert_eq!(out, [0x47; 1024]);
    r.load(0x80);
    assert_eq!(epoch(&r), 0);
}

//! Project-only settings for resident platform editors. Unlike a module's settings
//! these never use the global settings record. UI task only. The project tick,
//! service reload and these calls are serialized on that task.
use crate::hooks;
use dkrt_sdk::proto::{E_SET_KEY, E_SET_VALUE};
use dkrt_sdk::settings as set;
use dkrt_sdk::E_CHANGED;

const OWNER: &[u8] = b"core/platform";

/// `dkrt_project_epoch()` returns a nonzero token for the current project image.
/// A read with no owner or key cannot be a module read. Only a project service
/// supporting this query returns four bytes. Older/absent services fail closed.
#[no_mangle]
pub unsafe extern "C" fn dkrt_project_epoch() -> u32 {
    let mut epoch = [0; 4];
    if hooks::overlay_get(b"", b"", &mut epoch) == Some(4) {
        u32::from_be_bytes(epoch)
    } else {
        0
    }
}

/// Validate the same key rules as a module. No ticks or other callbacks can
/// change the bound project between checking the token and accessing its data.
unsafe fn checked_key<'a>(epoch: u32, key: *const u8) -> Result<&'a [u8], i32> {
    if epoch == 0 || dkrt_project_epoch() != epoch {
        return Err(E_CHANGED);
    }
    if key.is_null() {
        return Err(E_SET_KEY);
    }
    let n = dkrt_abi::mem::cstr_len(key, set::KEY_MAX);
    let bare = core::slice::from_raw_parts(key, n);
    if set::module_key(OWNER, bare, &mut [0; set::KEY_MAX]).is_none() {
        return Err(E_SET_KEY);
    }
    Ok(bare)
}

/// `dkrt_project_get(epoch, key, out, cap)`: length, zero for an absent key or
/// a negative error. The caller supplies a NUL-terminated key and writable buffer.
#[no_mangle]
pub unsafe extern "C" fn dkrt_project_get(
    epoch: u32,
    key: *const u8,
    out: *mut u8,
    cap: u32,
) -> i32 {
    let bare = match checked_key(epoch, key) {
        Ok(k) => k,
        Err(e) => return e,
    };
    if out.is_null() {
        return E_SET_VALUE;
    }
    let out = core::slice::from_raw_parts_mut(out, (cap as usize).min(set::VALUE_MAX));
    hooks::overlay_get(OWNER, bare, out).unwrap_or(0)
}

/// `dkrt_project_put(epoch, key, value, len)`: stage a nonempty value in the
/// current image for the next stock save. Zero on success, negative on refusal.
#[no_mangle]
pub unsafe extern "C" fn dkrt_project_put(
    epoch: u32,
    key: *const u8,
    value: *const u8,
    len: u32,
) -> i32 {
    let bare = match checked_key(epoch, key) {
        Ok(k) => k,
        Err(e) => return e,
    };
    if value.is_null() || len == 0 || len as usize > set::VALUE_MAX {
        return E_SET_VALUE;
    }
    hooks::overlay_put(
        OWNER,
        bare,
        core::slice::from_raw_parts(value, len as usize),
    )
}

#[test]
fn resident_project_values_never_fall_back_or_follow_an_editor_into_another_project() {
    use crate::settings::tests::{overlay_value, setup, teardown};
    use crate::settings::{get, put};
    use dkrt_sdk::OK;
    let _g = crate::test_lock::LOCK
        .lock_with_package()
        .unwrap_or_else(|e| e.into_inner());
    let mut out = [0xa5; 4];
    let key = b"scenes\0".as_ptr();
    let full_key = b"core/platform/scenes";
    unsafe {
        setup(true);
        assert_eq!(put(full_key, b"old"), OK);
        // An older service cannot answer the epoch query.
        assert_eq!(dkrt_project_epoch(), 0);
        assert_eq!(dkrt_project_put(0, key, b"bad".as_ptr(), 3), E_CHANGED);
        assert_eq!(overlay_value(full_key), None);
        // Seed the fake's answer to the epoch read, which has no owner or key.
        assert_eq!(hooks::overlay_put(b"", b"", &7u32.to_be_bytes()), OK);
        assert_eq!(dkrt_project_epoch(), 7);
        assert_eq!(dkrt_project_get(7, key, out.as_mut_ptr(), 4), 0);
        assert_eq!(out, [0xa5; 4]);
        assert_eq!(dkrt_project_put(7, key, b"new".as_ptr(), 3), OK);
        assert_eq!(dkrt_project_get(7, key, out.as_mut_ptr(), 2), E_SET_VALUE);
        assert_eq!(out, [0xa5; 4]);
        assert_eq!(dkrt_project_get(7, key, out.as_mut_ptr(), 4), 3);
        assert_eq!(&out[..3], b"new");
        assert_eq!(get(full_key, &mut out), 3);
        assert_eq!(&out[..3], b"old");
        assert_eq!(dkrt_project_put(7, key, b"x".as_ptr(), 0), E_SET_VALUE);
        assert_eq!(overlay_value(full_key), Some(b"new".to_vec()));
        assert_eq!(hooks::overlay_put(b"", b"", &8u32.to_be_bytes()), OK);
        assert_eq!(dkrt_project_get(7, key, out.as_mut_ptr(), 4), E_CHANGED);
        assert_eq!(dkrt_project_put(7, key, b"bad".as_ptr(), 3), E_CHANGED);
        assert_eq!(
            dkrt_project_put(8, b"bad/key\0".as_ptr(), b"a".as_ptr(), 1),
            E_SET_KEY
        );
        teardown();
        assert_eq!(dkrt_project_epoch(), 0);
        assert_eq!(dkrt_project_put(8, key, b"bad".as_ptr(), 3), E_CHANGED);
    }
}

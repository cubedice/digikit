//! Shared first-fit search over the live runtime's DSP allocation ledger.
//! Offsets/lengths include every module (voices, effects, and future V2 states).
//! The owning loader must record the returned range before another search; this
//! function neither reserves memory nor permits freeing an in-flight allocation.

/// Lowest offset whose absolute byte address meets `align`, or None for no fit
/// or malformed bookkeeping. Empty slots ignore their offset. All arithmetic is
/// checked so corrupt metadata cannot turn into an overlapping allocation.
pub fn first_fit(
    base: u32,
    total: u32,
    len: u32,
    align: u32,
    offsets: &[u32],
    lengths: &[u32],
) -> Option<u32> {
    if len == 0 || len > total || !align.is_power_of_two() || offsets.len() != lengths.len() {
        return None;
    }
    base.checked_add(total)?;
    for (i, (&off, &size)) in offsets.iter().zip(lengths).enumerate() {
        if size == 0 {
            continue;
        }
        let end = off.checked_add(size)?;
        if end > total {
            return None;
        }
        for (&other, &count) in offsets[..i].iter().zip(&lengths[..i]) {
            if count != 0 && off < other.checked_add(count)? && other < end {
                return None;
            }
        }
    }
    let mut cursor = 0u32;
    loop {
        let address = base.checked_add(cursor)?;
        let padding = address.wrapping_neg() & (align - 1);
        let candidate = cursor.checked_add(padding)?;
        let end = candidate.checked_add(len)?;
        if end > total {
            return None;
        }
        let mut next = candidate;
        for (&off, &size) in offsets.iter().zip(lengths) {
            if size != 0 && candidate < off + size && off < end {
                next = next.max(off + size);
            }
        }
        if next == candidate {
            return Some(candidate);
        }
        cursor = next;
    }
}

#[cfg(test)]
mod tests;

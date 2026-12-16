//! Resolve V2 keys against a captured boot-selection index, never mutable
//! "currently loading" state. This borrows the trusted boot assignment table.
use crate::instrument_section::Section;

pub struct Context<'a> {
    pub selection: u32,
    pub indices: &'a [u32],
    pub keys: &'a [u32],
    pub types: &'a [u32],
    pub first: u32,
    pub last: u32,
}
#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    Map,
    Undeclared,
    Ambiguous,
    Unassigned,
    Conflict,
}
#[derive(Debug, PartialEq, Eq)]
pub struct Resolved {
    values: [u32; 8],
    count: usize,
}
impl Resolved {
    pub fn as_slice(&self) -> &[u32] {
        &self.values[..self.count]
    }
}
impl Context<'_> {
    fn resolve(&self, key: u32) -> Result<u32, Error> {
        let mut found = None;
        for i in 0..self.keys.len() {
            if self.indices[i] == self.selection && self.keys[i] == key {
                if found.is_some() {
                    return Err(Error::Ambiguous);
                }
                // Pinned keys still need a declaration in this selection. The
                // legacy planner leaves their assigned-type field at zero.
                found = Some(if key >> 8 == 0 { key } else { self.types[i] });
            }
        }
        let value = found.ok_or(Error::Undeclared)?;
        if !(self.first..=self.last).contains(&value) {
            return Err(Error::Unassigned);
        }
        Ok(value)
    }
}
impl Section<'_> {
    /// Resolve every record before returning a batch. occupied checks the live
    /// CF machine registry and legacy DSP rows, including unpublished owners.
    /// Caller serializes this snapshot with reservation on the UI task. V2's
    /// own reserved/live/retiring conflicts are checked again by admission.
    pub fn resolve_types(
        &self,
        context: &Context<'_>,
        mut occupied: impl FnMut(u32) -> bool,
    ) -> Result<Resolved, Error> {
        if context.first == 0
            || context.first > context.last
            || context.last > 255
            || context.keys.len() > 64
            || context.keys.len() != context.indices.len()
            || context.keys.len() != context.types.len()
        {
            return Err(Error::Map);
        }
        let mut result = Resolved {
            values: [0; 8],
            count: 0,
        };
        for record in self.records().iter().flatten() {
            let value = context.resolve(record.key)?;
            if result.as_slice().contains(&value) || occupied(value) {
                return Err(Error::Conflict);
            }
            result.values[result.count] = value;
            result.count += 1;
        }
        Ok(result)
    }
}

#[cfg(test)]
mod tests;

//! Allocation-free DKDS8 section validation for instrument-only loads. Mixed
//! legacy voice/effect sections are deliberately rejected until their lifecycle
//! can be admitted atomically with V2. This module enables no device capability.
use crate::instrument_admission::Packed;
use crate::instrument_descriptor::{self as descriptor, Record};
use crate::instrument_load::MemoryRequest;
use dkheader::instrument as format;

#[derive(Debug, PartialEq, Eq)]
pub enum Error {
    Header,
    Device,
    Layout,
    Mixed,
    Import,
    Relocation,
    Allocation,
    Descriptor(descriptor::Error),
}

pub struct Section<'a> {
    image: &'a [u8],
    records: &'a [u8],
    relocations: &'a [u8],
    imports: &'a [u8],
    executable: &'a [u8],
    decoded: [Option<Record>; 8],
    bss: u32,
    align: u32,
    state_bytes: u32,
    /// Where the image and the relocation table are in the section's bytes (what a streamed upload reads again: `instrument_stream`).
    image_at: u32,
    relocs_at: u32,
}
fn word(bytes: &[u8], at: usize) -> u32 {
    u32::from_be_bytes(bytes[at..at + 4].try_into().unwrap())
}
impl<'a> Section<'a> {
    /// Validate the entire section before exposing any slices. This establishes
    /// format bounds, not import resolution, instruction boundaries, relocated
    /// address validity, exclusive ownership or callback budget enforcement.
    pub fn parse(bytes: &'a [u8], device: u32, limits: descriptor::Limits) -> Result<Self, Error> {
        if bytes.len() < format::SECTION_HEADER as usize
            || word(bytes, 0) != dkheader::DSP_MAGIC
            || word(bytes, dkheader::DSP_H_VERSION as usize) != 8
            || word(bytes, format::H_RESERVED as usize) != 0
        {
            return Err(Error::Header);
        }
        if word(bytes, 8) != device {
            return Err(Error::Device);
        }
        if word(bytes, 0x30) != 0 || word(bytes, 0x38) != 0 {
            return Err(Error::Mixed);
        }
        let size = word(bytes, 0x0c);
        let bss = word(bytes, 0x10);
        let align = word(bytes, 0x14);
        if size < 6
            || size % 4 != 0
            || bss % 4 != 0
            || !(8..=64).contains(&align)
            || !align.is_power_of_two()
        {
            return Err(Error::Header);
        }
        let nimport = word(bytes, 0x28);
        let nreloc = word(bytes, 0x20);
        let nrecord = word(bytes, format::H_INSTRUMENT_N as usize);
        let ntext = word(bytes, format::H_TEXT_N as usize);
        if nimport > 32
            || nreloc > 4096
            || !(1..=format::MAX_INSTRUMENTS).contains(&nrecord)
            || !(1..=format::MAX_TEXT_RANGES).contains(&ntext)
        {
            return Err(Error::Layout);
        }
        // the format's tables in file order (the V1 voice and effect tables are empty: `Mixed` above), then the text table
        let mut end = format::SECTION_HEADER as usize;
        for (at, count_at, stride) in format::TABLES.into_iter().chain([(
            format::H_TEXT_OFF,
            format::H_TEXT_N,
            format::TEXT_RANGE_BYTES,
        )]) {
            if word(bytes, at as usize) as usize != end {
                return Err(Error::Layout);
            }
            end = end
                .checked_add(word(bytes, count_at as usize) as usize * stride as usize)
                .ok_or(Error::Layout)?;
            if end > bytes.len() {
                return Err(Error::Layout);
            }
        }
        let image_at = end.checked_add(15).ok_or(Error::Layout)? & !15;
        if word(bytes, 0x18) as usize != image_at
            || image_at.checked_add(size as usize) != Some(bytes.len())
            || bytes
                .get(end..image_at)
                .is_none_or(|pad| pad.iter().any(|&b| b != 0))
        {
            return Err(Error::Layout);
        }
        let table = |at: usize, count: u32, stride: usize| {
            let start = word(bytes, at) as usize;
            &bytes[start..start + count as usize * stride]
        };
        let imports = table(0x24, nimport, 32);
        let relocations = table(0x1c, nreloc, 8);
        let records = table(
            format::H_INSTRUMENT_OFF as usize,
            nrecord,
            format::RECORD_BYTES as usize,
        );
        let executable = table(
            format::H_TEXT_OFF as usize,
            ntext,
            format::TEXT_RANGE_BYTES as usize,
        );
        let image = &bytes[image_at..];
        for (i, name) in imports.chunks_exact(32).enumerate() {
            let nul = name.iter().position(|&b| b == 0).ok_or(Error::Import)?;
            if nul == 0
                || name[nul..].iter().any(|&b| b != 0)
                || imports[..i * 32]
                    .chunks_exact(32)
                    .any(|previous| previous == name)
            {
                return Err(Error::Import);
            }
        }
        let ranges = descriptor::executable_ranges(executable, size).map_err(Error::Descriptor)?;
        for reloc in relocations.chunks_exact(8) {
            let offset = word(reloc, 0);
            let flags = word(reloc, 4);
            let kind = flags >> 28;
            let class = (flags >> 24) & 15;
            let import = flags & 0xffff;
            if kind > 1
                || class > 2
                || flags & 0x00ff0000 != 0
                || (class == 2 && import >= nimport)
                || (class != 2 && import != 0)
                || (kind == 0 && class == 1)
                || offset % 2 != 0
                || !ranges
                    .iter()
                    .flatten()
                    .any(|r| format::in_text(offset, r.start, r.end))
            {
                return Err(Error::Relocation);
            }
        }
        // Every relocation is wholly inside executable text and no descriptor
        // can overlap text. The raw record decoder only needs to check the
        // descriptor against relocations when it has no such section bounds.
        let decoded =
            descriptor::records(records, image, &[], limits).map_err(Error::Descriptor)?;
        descriptor::validate_executables(records, &ranges).map_err(Error::Descriptor)?;
        let mut state_bytes = 0u32;
        for record in decoded.iter().flatten() {
            state_bytes = state_bytes
                .checked_add(record.descriptor.allocation_bytes)
                .ok_or(Error::Allocation)?;
        }
        size.checked_add(bss)
            .and_then(|n| n.checked_add(7))
            .map(|n| n & !7)
            .and_then(|n| n.checked_add(state_bytes))
            .and_then(|n| n.checked_add(63))
            .ok_or(Error::Allocation)?;
        Ok(Self {
            image,
            records,
            relocations,
            imports,
            executable,
            decoded,
            bss,
            align,
            state_bytes,
            image_at: image_at as u32,
            relocs_at: word(bytes, 0x1c),
        })
    }
    /// The image and the relocation table, and their offsets in the section's bytes (a streamed upload reads them from the file again).
    pub(crate) fn stream_parts(&self) -> (&'a [u8], u32, &'a [u8], u32) {
        (self.image, self.image_at, self.relocations, self.relocs_at)
    }
    pub fn memory_request(&self) -> MemoryRequest {
        MemoryRequest {
            image_bytes: self.image.len() as u32,
            bss_bytes: self.bss,
            state_bytes: self.state_bytes,
            align: self.align,
        }
    }
    pub fn records(&self) -> &[Option<Record>; 8] {
        &self.decoded
    }
    pub(crate) fn text_ranges(
        &self,
    ) -> Result<[Option<descriptor::Executable>; 32], descriptor::Error> {
        descriptor::executable_ranges(self.executable, self.image.len() as u32)
    }
    /// Fixed-width NUL-padded names to resolve through the trusted import table.
    pub fn imports(&self) -> &[u8] {
        self.imports
    }
    pub fn packed<'b>(&'b self, resolved_types: &'b [u32]) -> Packed<'b> {
        Packed {
            image: self.image,
            records: self.records,
            relocations: self.relocations,
            executable: self.executable,
            resolved_types,
        }
    }
}

mod relocate;
pub use relocate::{Fixup, RelocateError, Relocation};

#[cfg(test)]
pub(crate) mod tests;

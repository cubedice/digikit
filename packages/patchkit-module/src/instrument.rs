//! Shared no-std V2 descriptor validation used by packing and future admission.
pub use dkrt_sdk::instrument_descriptor::{DESC_BYTES, Descriptor, Limits, MAGIC, VERSION};

#[cfg(test)]
mod tests;

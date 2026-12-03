//! Go's `path/filepath` and the folders `os` names, as the Go package's paths are made, so a
//! path the Rust makes is the same string the Go makes: on Windows `C:\a\b`, cleaned the
//! way `filepath.Join` cleans it. The path rules are the gopath crate's, the house's port of
//! `path/filepath` (ATT-52), under the names programs built on strip-protocol call. Go's
//! `os.UserHomeDir` and `os.UserCacheDir` are the goos crate's.

pub use ::gopath::{SEPARATOR, clean, dir, ext, from_slash, is_abs, split_list};

/// Go's `os.IsPathSeparator`.
pub fn is_separator(c: u8) -> bool {
    ::gopath::is_path_separator(char::from(c))
}

/// The length of the volume name at the start of path: `C:`, a UNC `\\host\share`, or a
/// device path's `\\.\x` or `\\?\x`; 0 elsewhere and outside Windows.
pub fn volume_name_len(path: &str) -> usize {
    ::gopath::volume_name(path).len()
}

/// Go's `filepath.Join`: the elements joined by the separator and cleaned, "" for none.
pub fn join(elems: &[&str]) -> String {
    ::gopath::join(elems)
}

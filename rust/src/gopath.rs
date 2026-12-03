//! Go's `path/filepath` and the folders `os` names, as the Go package's paths are made, so a
//! path the Rust makes is the same string the Go makes: on Windows `C:\a\b`, cleaned the
//! way `filepath.Join` cleans it. The path rules are the gopath crate's, the house's port of
//! `path/filepath` (ATT-52), under the names programs built on strip-protocol call; the user
//! folders are Go's `os` functions, which no shared crate has yet.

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

fn env(name: &str) -> String {
    std::env::var(name).unwrap_or_default()
}

/// Go's `os.UserHomeDir`.
pub fn user_home_dir() -> Result<String, String> {
    if cfg!(windows) {
        let v = env("USERPROFILE");
        if v.is_empty() {
            return Err("%userprofile% is not defined".to_string());
        }
        return Ok(v);
    }
    let v = env("HOME");
    if v.is_empty() {
        return Err("$HOME is not defined".to_string());
    }
    Ok(v)
}

/// Go's `os.UserCacheDir`: `%LocalAppData%` on Windows.
pub fn user_cache_dir() -> Result<String, String> {
    if cfg!(windows) {
        let v = env("LocalAppData");
        if v.is_empty() {
            return Err("%LocalAppData% is not defined".to_string());
        }
        return Ok(v);
    }
    if cfg!(target_os = "macos") {
        let home = env("HOME");
        if home.is_empty() {
            return Err("$HOME is not defined".to_string());
        }
        return Ok(home + "/Library/Caches");
    }
    let dir = env("XDG_CACHE_HOME");
    if dir.is_empty() {
        let home = env("HOME");
        if home.is_empty() {
            return Err("neither $XDG_CACHE_HOME nor $HOME are defined".to_string());
        }
        return Ok(home + "/.cache");
    }
    if !::gopath::is_abs(&dir) {
        return Err("path in $XDG_CACHE_HOME is relative".to_string());
    }
    Ok(dir)
}

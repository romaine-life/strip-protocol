//! Go's `path/filepath` and the folders `os` names, as the Go package's paths are made, so a
//! path the Rust makes is the same string the Go makes: on Windows `C:\a\b`, cleaned the
//! way `filepath.Join` cleans it.

#[cfg(windows)]
pub const SEPARATOR: char = '\\';
#[cfg(not(windows))]
pub const SEPARATOR: char = '/';

/// Go's `os.IsPathSeparator`.
pub fn is_separator(c: u8) -> bool {
    c == b'/' || (cfg!(windows) && c == b'\\')
}

/// The length of the volume name at the start of path: `C:`, a UNC `\\host\share`, or a
/// device path's `\\.\x` or `\\?\x`; 0 elsewhere and outside Windows.
pub fn volume_name_len(path: &str) -> usize {
    if !cfg!(windows) {
        return 0;
    }
    let b = path.as_bytes();
    if b.len() >= 2 && b[1] == b':' {
        return 2;
    }
    if b.is_empty() || !is_separator(b[0]) {
        return 0;
    }
    if has_prefix_fold(b, br"\\.\UNC") {
        return unc_len(b, br"\\.\UNC\".len());
    }
    if has_prefix_fold(b, br"\\.") || has_prefix_fold(b, br"\\?") || has_prefix_fold(b, br"\??") {
        if b.len() == 3 {
            return 3;
        }
        let rest = &b[4..];
        return match rest.iter().position(|c| is_separator(*c)) {
            None => b.len(),
            Some(i) => 4 + i,
        };
    }
    if b.len() >= 2 && is_separator(b[1]) {
        return unc_len(b, 2);
    }
    0
}

/// Go's pathHasPrefixFold: s begins with prefix, any separator matching any, letters in any
/// case, and the prefix is all of s or ends where a separator follows.
fn has_prefix_fold(s: &[u8], prefix: &[u8]) -> bool {
    if s.len() < prefix.len() {
        return false;
    }
    for (i, p) in prefix.iter().enumerate() {
        if is_separator(*p) {
            if !is_separator(s[i]) {
                return false;
            }
        } else if !s[i].eq_ignore_ascii_case(p) {
            return false;
        }
    }
    !(s.len() > prefix.len() && !is_separator(s[prefix.len()]))
}

/// Go's uncLen: up to the second separator from prefix_len on.
fn unc_len(b: &[u8], prefix_len: usize) -> usize {
    let mut count = 0;
    for (i, c) in b.iter().enumerate().skip(prefix_len) {
        if is_separator(*c) {
            count += 1;
            if count == 2 {
                return i;
            }
        }
    }
    b.len()
}

/// Go's `filepath.Clean`.
pub fn clean(original: &str) -> String {
    let vol_len = volume_name_len(original);
    let path = &original[vol_len..];
    if path.is_empty() {
        let b = original.as_bytes();
        if vol_len > 1 && is_separator(b[0]) && is_separator(b[1]) {
            return from_slash(original);
        }
        return original.to_string() + ".";
    }
    let p = path.as_bytes();
    let rooted = is_separator(p[0]);
    let n = p.len();
    let sep = SEPARATOR as u8;
    let mut out: Vec<u8> = Vec::with_capacity(n);
    // Go's lazybuf allocates only once the output differs from the input; postClean acts
    // only then.
    let mut changed = false;
    let push = |out: &mut Vec<u8>, c: u8, changed: &mut bool| {
        if !*changed && (out.len() >= p.len() || p[out.len()] != c) {
            *changed = true;
        }
        out.push(c);
    };
    let (mut r, mut dotdot) = (0usize, 0usize);
    if rooted {
        push(&mut out, sep, &mut changed);
        r = 1;
        dotdot = 1;
    }
    while r < n {
        if is_separator(p[r]) || p[r] == b'.' && (r + 1 == n || is_separator(p[r + 1])) {
            // An empty element, or a . element.
            r += 1;
        } else if p[r] == b'.' && p[r + 1] == b'.' && (r + 2 == n || is_separator(p[r + 2])) {
            r += 2;
            if out.len() > dotdot {
                // Back to the separator before the last element, which goes too.
                let mut w = out.len() - 1;
                while w > dotdot && !is_separator(out[w]) {
                    w -= 1;
                }
                out.truncate(w);
            } else if !rooted {
                if !out.is_empty() {
                    push(&mut out, sep, &mut changed);
                }
                push(&mut out, b'.', &mut changed);
                push(&mut out, b'.', &mut changed);
                dotdot = out.len();
            }
        } else {
            if (rooted && out.len() != 1) || (!rooted && !out.is_empty()) {
                push(&mut out, sep, &mut changed);
            }
            while r < n && !is_separator(p[r]) {
                push(&mut out, p[r], &mut changed);
                r += 1;
            }
        }
    }
    if out.is_empty() {
        push(&mut out, b'.', &mut changed);
    }
    if cfg!(windows) && vol_len == 0 && changed {
        // A ':' in the first element would read as a drive: .\ goes before it; a path
        // beginning \??\ would read as a device path: \. goes before it.
        let first_colon = out
            .iter()
            .take_while(|c| !is_separator(**c))
            .any(|c| *c == b':');
        if first_colon {
            out.splice(0..0, [b'.', sep]);
        } else if out.len() >= 3 && is_separator(out[0]) && out[1] == b'?' && out[2] == b'?' {
            out.splice(0..0, [sep, b'.']);
        }
    }
    let cleaned = String::from_utf8(out).unwrap_or_default();
    from_slash(&(original[..vol_len].to_string() + &cleaned))
}

/// Go's `filepath.FromSlash`: on Windows each `/` a `\`.
pub fn from_slash(p: &str) -> String {
    if cfg!(windows) {
        p.replace('/', "\\")
    } else {
        p.to_string()
    }
}

/// Go's `filepath.Join`: the elements joined by the separator and cleaned, "" for none.
pub fn join(elems: &[&str]) -> String {
    if !cfg!(windows) {
        let parts: Vec<&str> = elems.iter().copied().filter(|e| !e.is_empty()).collect();
        if parts.is_empty() {
            return String::new();
        }
        return clean(&parts.join("/"));
    }
    let mut b = String::new();
    let mut last: u8 = 0;
    for e in elems {
        let mut e: &str = e;
        if b.is_empty() {
        } else if is_separator(last) {
            e = e.trim_start_matches(['/', '\\']);
            if b.len() == 1
                && e.starts_with("??")
                && (e.len() == 2 || is_separator(e.as_bytes()[2]))
            {
                b.push_str(".\\");
            }
        } else if last == b':' {
        } else {
            b.push('\\');
            last = b'\\';
        }
        if !e.is_empty() {
            b.push_str(e);
            last = *e.as_bytes().last().unwrap_or(&0);
        }
    }
    if b.is_empty() {
        return String::new();
    }
    clean(&b)
}

/// Go's `filepath.Ext`: from the last dot of the last element, "" with none.
pub fn ext(path: &str) -> &str {
    let b = path.as_bytes();
    let mut i = b.len();
    while i > 0 && !is_separator(b[i - 1]) {
        i -= 1;
        if b[i] == b'.' {
            return &path[i..];
        }
    }
    ""
}

/// Go's `filepath.Dir`.
pub fn dir(path: &str) -> String {
    let vol = volume_name_len(path);
    let b = path.as_bytes();
    let mut i = b.len();
    while i > vol && !is_separator(b[i - 1]) {
        i -= 1;
    }
    let d = clean(&path[vol..i]);
    if d == "." && vol > 2 {
        return from_slash(&path[..vol]);
    }
    from_slash(&path[..vol]) + &d
}

/// Go's `filepath.IsAbs`.
pub fn is_abs(path: &str) -> bool {
    if !cfg!(windows) {
        return path.starts_with('/');
    }
    let l = volume_name_len(path);
    if l == 0 {
        return false;
    }
    let b = path.as_bytes();
    if is_separator(b[0]) && is_separator(b[1]) {
        return true;
    }
    let rest = &b[l..];
    !rest.is_empty() && is_separator(rest[0])
}

/// Go's `filepath.SplitList`: PATH's folders, `;` apart on Windows (a quoted part kept
/// whole), `:` elsewhere; none for an empty PATH.
pub fn split_list(path: &str) -> Vec<String> {
    if path.is_empty() {
        return Vec::new();
    }
    if !cfg!(windows) {
        return path.split(':').map(str::to_string).collect();
    }
    let mut list = Vec::new();
    let (mut start, mut quote) = (0usize, false);
    let b = path.as_bytes();
    for i in 0..b.len() {
        match b[i] {
            b'"' => quote = !quote,
            b';' if !quote => {
                list.push(path[start..i].to_string());
                start = i + 1;
            }
            _ => {}
        }
    }
    list.push(path[start..].to_string());
    list.into_iter().map(|s| s.replace('"', "")).collect()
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
    if !is_abs(&dir) {
        return Err("path in $XDG_CACHE_HOME is relative".to_string());
    }
    Ok(dir)
}

#[cfg(all(test, windows))]
mod tests {
    use super::*;

    #[test]
    fn join_and_clean_are_gos() {
        for (elems, want) in [
            (
                vec!["C:\\Users\\N", ".local", "state"],
                "C:\\Users\\N\\.local\\state",
            ),
            (vec!["C:\\Users\\N\\", ".local"], "C:\\Users\\N\\.local"),
            (vec!["", ".local", "state"], ".local\\state"),
            (vec!["C:", "f"], "C:f"),
            (vec!["C:/a/../b", "c"], "C:\\b\\c"),
            (vec!["\\\\host\\share", "x"], "\\\\host\\share\\x"),
            (vec!["a:b/..", "c"], "a:c"),
            (vec!["a", "..", "..", "b"], "..\\b"),
            (vec![], ""),
        ] {
            assert_eq!(join(&elems), want, "{elems:?}");
        }
        assert_eq!(clean("ab:c"), "ab:c");
        assert_eq!(clean("ab:c/d/"), ".\\ab:c\\d");
        assert_eq!(ext("x.exe"), ".exe");
        assert_eq!(ext("a.b\\x"), "");
    }
}

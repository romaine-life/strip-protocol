//! The path Go's `url.Parse` finds in a URL, or none where it refuses the URL, as the Go
//! reads a job page's path (JobPath). Only what decides the path and the refusals is kept.

/// Go's `url.Parse(s)`'s `Path`, none when Go returns an error.
pub fn path(raw: &str) -> Option<String> {
    let (u, frag) = raw.split_once('#').unwrap_or((raw, ""));
    let path = parse(u)?;
    // The fragment is unescaped too, and a bad escape there fails the parse.
    unescape(frag, Mode::Fragment)?;
    Some(path)
}

#[derive(Clone, Copy, PartialEq)]
enum Mode {
    Path,
    Host,
    Zone,
    Fragment,
}

fn parse(raw: &str) -> Option<String> {
    if raw.bytes().any(|b| b < 0x20 || b == 0x7f) {
        return None;
    }
    if raw == "*" {
        return Some("*".to_string());
    }
    let (scheme, mut rest) = get_scheme(raw)?;
    if rest.ends_with('?') && rest.matches('?').count() == 1 {
        rest = &rest[..rest.len() - 1];
    } else {
        rest = rest.split_once('?').map_or(rest, |(path, _)| path);
    }
    if !rest.starts_with('/') {
        if !scheme.is_empty() {
            // An opaque URL has no path.
            return Some(String::new());
        }
        let segment = rest.split_once('/').map_or(rest, |(segment, _)| segment);
        if segment.contains(':') {
            return None;
        }
    }
    if (!scheme.is_empty() || !rest.starts_with("///")) && rest.starts_with("//") {
        let after = &rest[2..];
        let i = after.find('/').unwrap_or(after.len());
        let (authority, r) = after.split_at(i);
        parse_authority(authority)?;
        rest = r;
    }
    unescape(rest, Mode::Path)
}

/// The scheme and what follows it; none for Go's "missing protocol scheme".
fn get_scheme(raw: &str) -> Option<(String, &str)> {
    for (i, c) in raw.bytes().enumerate() {
        match c {
            b'a'..=b'z' | b'A'..=b'Z' => {}
            b'0'..=b'9' | b'+' | b'-' | b'.' => {
                if i == 0 {
                    return Some((String::new(), raw));
                }
            }
            b':' => {
                if i == 0 {
                    return None;
                }
                return Some((raw[..i].to_lowercase(), &raw[i + 1..]));
            }
            _ => return Some((String::new(), raw)),
        }
    }
    Some((String::new(), raw))
}

fn parse_authority(authority: &str) -> Option<()> {
    let (userinfo, host) = match authority.rfind('@') {
        Some(i) => (Some(&authority[..i]), &authority[i + 1..]),
        None => (None, authority),
    };
    parse_host(host)?;
    if let Some(u) = userinfo {
        if !valid_userinfo(u) {
            return None;
        }
        let (user, pass) = u
            .split_once(':')
            .map_or((u, None), |(user, pass)| (user, Some(pass)));
        unescape(user, Mode::Path)?;
        if let Some(pass) = pass {
            unescape(pass, Mode::Path)?;
        }
    }
    Some(())
}

fn valid_userinfo(s: &str) -> bool {
    s.bytes().all(|r| {
        r.is_ascii_alphanumeric()
            || matches!(
                r,
                b'-' | b'.'
                    | b'_'
                    | b':'
                    | b'~'
                    | b'!'
                    | b'$'
                    | b'&'
                    | b'\''
                    | b'('
                    | b')'
                    | b'*'
                    | b'+'
                    | b','
                    | b';'
                    | b'='
                    | b'%'
                    | b'@'
            )
            || r >= 0x80
    })
}

fn parse_host(host: &str) -> Option<()> {
    if let Some(stripped) = host.strip_prefix('[') {
        let i = stripped.rfind(']')? + 1;
        let colon_port = &host[i + 1..];
        if !valid_optional_port(colon_port) {
            return None;
        }
        let inside = &host[..i + 1];
        if let Some(z) = inside.find("%25") {
            unescape(&inside[..z], Mode::Host)?;
            unescape(&inside[z..], Mode::Zone)?;
            return Some(());
        }
        unescape(inside, Mode::Host)?;
        return Some(());
    }
    if let Some(i) = host.rfind(':')
        && !valid_optional_port(&host[i..])
    {
        return None;
    }
    unescape(host, Mode::Host)?;
    Some(())
}

fn valid_optional_port(port: &str) -> bool {
    if port.is_empty() {
        return true;
    }
    match port.strip_prefix(':') {
        Some(p) => p.bytes().all(|b| b.is_ascii_digit()),
        None => false,
    }
}

fn is_hex(c: u8) -> bool {
    c.is_ascii_hexdigit()
}

fn unhex(c: u8) -> u8 {
    match c {
        b'0'..=b'9' => c - b'0',
        b'a'..=b'f' => c - b'a' + 10,
        b'A'..=b'F' => c - b'A' + 10,
        _ => 0,
    }
}

/// Go's shouldEscape for a host or zone: what a host may hold unescaped.
fn host_ok(c: u8) -> bool {
    c.is_ascii_alphanumeric()
        || matches!(
            c,
            b'-' | b'_'
                | b'.'
                | b'~'
                | b'!'
                | b'$'
                | b'&'
                | b'\''
                | b'('
                | b')'
                | b'*'
                | b'+'
                | b','
                | b';'
                | b'='
                | b':'
                | b'['
                | b']'
                | b'<'
                | b'>'
                | b'"'
        )
}

/// Go's unescape: %XX decoded, none for a bad escape or a character a host can't hold.
fn unescape(s: &str, mode: Mode) -> Option<String> {
    let b = s.as_bytes();
    let mut i = 0;
    while i < b.len() {
        match b[i] {
            b'%' => {
                if i + 2 >= b.len() || !is_hex(b[i + 1]) || !is_hex(b[i + 2]) {
                    return None;
                }
                if mode == Mode::Host && unhex(b[i + 1]) < 8 && &s[i..i + 3] != "%25" {
                    return None;
                }
                if mode == Mode::Zone {
                    let v = unhex(b[i + 1]) << 4 | unhex(b[i + 2]);
                    if &s[i..i + 3] != "%25" && v != b' ' && !host_ok(v) {
                        return None;
                    }
                }
                i += 3;
            }
            c => {
                if (mode == Mode::Host || mode == Mode::Zone) && c < 0x80 && !host_ok(c) {
                    return None;
                }
                i += 1;
            }
        }
    }
    let mut out = Vec::with_capacity(b.len());
    let mut i = 0;
    while i < b.len() {
        if b[i] == b'%' {
            out.push(unhex(b[i + 1]) << 4 | unhex(b[i + 2]));
            i += 3;
        } else {
            out.push(b[i]);
            i += 1;
        }
    }
    // A decoded byte that isn't UTF-8 becomes U+FFFD; Go would keep the byte.
    Some(String::from_utf8_lossy(&out).into_owned())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn paths_are_gos() {
        for (raw, want) in [
            (
                "https://h/o/r/actions/runs/1/jobs/2",
                Some("/o/r/actions/runs/1/jobs/2"),
            ),
            ("/a%20b", Some("/a b")),
            ("/a%zz", None),
            ("a:b/c", Some("")),
            ("1a:b", None),
            (":x", None),
            ("https://h:x/p", None),
            ("https://h:80/p", Some("/p")),
            ("https://u@h/p#f", Some("/p")),
            ("https://h/p#%zz", None),
            ("//h/p", Some("/p")),
            ("///p", Some("///p")),
            ("p?q", Some("p")),
            ("", Some("")),
        ] {
            assert_eq!(path(raw).as_deref(), want, "{raw}");
        }
    }
}

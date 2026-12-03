//! What Go's strings and path packages do that the strip's words rest on, as Go does it.

/// Go's `path.Base`: the last element of a slash-separated path, trailing slashes dropped;
/// `.` for an empty path and `/` for one of slashes alone.
pub fn path_base(p: &str) -> String {
    if p.is_empty() {
        return ".".to_string();
    }
    let p = p.trim_end_matches('/');
    let p = match p.rfind('/') {
        Some(i) => &p[i + 1..],
        None => p,
    };
    if p.is_empty() {
        return "/".to_string();
    }
    p.to_string()
}

/// Go's `strings.Cut`: before and after the first `sep`, and whether it was there.
pub fn cut<'a>(s: &'a str, sep: &str) -> (&'a str, &'a str, bool) {
    match s.find(sep) {
        Some(i) => (&s[..i], &s[i + sep.len()..], true),
        None => (s, "", false),
    }
}

/// s in at most width characters, ending in … where it was cut.
pub(crate) fn cut_width(s: &str, width: usize) -> String {
    if s.chars().count() <= width {
        return s.to_string();
    }
    let head: String = s.chars().take(width.saturating_sub(1)).collect();
    head.trim_end_matches(' ').to_string() + "…"
}

/// The first line of s, white space trimmed first.
pub(crate) fn first_line(s: &str) -> &str {
    cut(s.trim(), "\n").0
}

/// s with its line breaks as spaces: every run of white space one space, none at the ends,
/// as Go's `strings.Join(strings.Fields(...), " ")` gives it.
pub(crate) fn one_line(s: &str) -> String {
    s.replace('\r', "")
        .split_whitespace()
        .collect::<Vec<_>>()
        .join(" ")
}

/// Each character of s replaced by what `pairs` maps it to, as a Go `strings.NewReplacer`
/// of single characters does.
fn replace_chars(s: &str, pairs: &[(char, &str)]) -> String {
    let mut out = String::with_capacity(s.len());
    for c in s.chars() {
        match pairs.iter().find(|(from, _)| *from == c) {
            Some((_, to)) => out.push_str(to),
            None => out.push(c),
        }
    }
    out
}

/// Escapes what would end a table cell early: Go's `TableCell` replacer.
pub fn table_cell(s: &str) -> String {
    replace_chars(s, &[('|', "\\|")])
}

/// Escapes what would end a markdown link's text early.
pub(crate) fn link_text(s: &str) -> String {
    replace_chars(s, &[('\\', "\\\\"), ('[', "\\["), (']', "\\]")])
}

/// Escapes what markdown would read as formatting in text that isn't markdown, such as an
/// error or a check's name.
pub(crate) fn plain(s: &str) -> String {
    replace_chars(
        s,
        &[
            ('\\', "\\\\"),
            ('`', "\\`"),
            ('*', "\\*"),
            ('_', "\\_"),
            ('[', "\\["),
            (']', "\\]"),
            ('<', "\\<"),
        ],
    )
}

/// The first n bytes of s, as Go's `s[:n]` gives them, or all of a shorter s. Where the cut
/// falls inside a character, each of its bytes kept is a U+FFFD, as anything that reads Go's
/// broken bytes as text (its JSON, a terminal) shows them.
pub(crate) fn short(s: &str, n: usize) -> std::borrow::Cow<'_, str> {
    if s.len() <= n || s.is_char_boundary(n) {
        return std::borrow::Cow::Borrowed(&s[..n.min(s.len())]);
    }
    let mut start = n;
    while !s.is_char_boundary(start) {
        start -= 1;
    }
    std::borrow::Cow::Owned(s[..start].to_string() + &"\u{FFFD}".repeat(n - start))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn path_base_is_gos() {
        for (p, want) in [
            ("", "."),
            ("/", "/"),
            ("///", "/"),
            ("a/b", "b"),
            ("a/b/", "b"),
            ("o/r", "r"),
            ("noslash", "noslash"),
        ] {
            assert_eq!(path_base(p), want, "{p:?}");
        }
    }

    #[test]
    fn a_cut_ends_in_an_ellipsis() {
        assert_eq!(cut_width("abc", 3), "abc");
        assert_eq!(cut_width("abcd", 3), "ab…");
        assert_eq!(cut_width("a  cd", 4), "a…");
        assert_eq!(one_line(" a\r\n b \t c\u{2028}"), "a b c");
    }
}

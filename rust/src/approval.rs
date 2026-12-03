//! `strip-owner approval` over the wire, and what makes a request one auth takes.

use crate::omit;
use gojson::go_struct;

// The kinds of approval, as auth names them.
pub const APPROVAL_BREAK_GLASS: &str = "break-glass";
pub const APPROVAL_AZURE: &str = "azure-access";

/// Asks to go on after the session's PRs land (AGT-83).
pub const APPROVAL_CONTINUE: &str = "continue";

/// The kinds a session may ask for.
pub const APPROVAL_KINDS: [&str; 3] = [APPROVAL_BREAK_GLASS, APPROVAL_AZURE, APPROVAL_CONTINUE];

/// The longest reason a session may give, which the approver reads.
pub(crate) const APPROVAL_REASON_MOST: usize = 500;

go_struct! {
    /// The session asking, the kind of grant, why, and for how long; 0 minutes is
    /// romaine-auth's default.
    pub struct ApprovalRequest as "records.ApprovalRequest" {
        pub session: String = "session" as "string",
        pub kind: String = "kind" as "string",
        pub reason: String = "reason" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub minutes: i64 = "minutes" as "int",
    }
}

/// Go's `%q` of a string: quoted, with Go's escapes.
pub(crate) fn go_quote(s: &str) -> String {
    let mut out = String::from("\"");
    for c in s.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            '\u{7}' => out.push_str("\\a"),
            '\u{8}' => out.push_str("\\b"),
            '\u{c}' => out.push_str("\\f"),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            '\u{b}' => out.push_str("\\v"),
            c if is_go_print(c) => out.push(c),
            c if (c as u32) < 0x80 => out.push_str(&format!("\\x{:02x}", c as u32)),
            c if (c as u32) < 0x10000 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push_str(&format!("\\U{:08x}", c as u32)),
        }
    }
    out.push('"');
    out
}

/// Go's `strconv.IsPrint`, near enough for a kind's name: letters, marks, numbers,
/// punctuation, symbols and the ASCII space print; controls, format characters, private
/// use, unassigned code points and other spaces don't.
fn is_go_print(c: char) -> bool {
    if c == ' ' {
        return true;
    }
    if c.is_control() || c.is_whitespace() {
        return false;
    }
    let u = c as u32;
    // Format characters, surrogates and private use, noncharacters.
    !matches!(u,
        0xAD | 0x600..=0x605 | 0x61C | 0x6DD | 0x70F | 0x890..=0x891 | 0x8E2 | 0x180E
        | 0x200B..=0x200F | 0x202A..=0x202E | 0x2060..=0x2064 | 0x2066..=0x206F
        | 0xFEFF | 0xFFF9..=0xFFFB | 0x110BD | 0x110CD | 0x13430..=0x1343F
        | 0x1BCA0..=0x1BCA3 | 0x1D173..=0x1D17A | 0xE0001 | 0xE0020..=0xE007F
        | 0xE000..=0xF8FF | 0xF0000..=0x10FFFF | 0xFDD0..=0xFDEF | 0xFFFE..=0xFFFF)
}

impl ApprovalRequest {
    /// What is wrong with the request, none for nothing.
    pub fn check(&self) -> Result<(), String> {
        if self.session.is_empty() {
            return Err(
                "an approval is a session's: run it in a Claude or Codex conversation".to_string(),
            );
        }
        if !APPROVAL_KINDS.contains(&self.kind.as_str()) {
            return Err(format!(
                "--kind is {}, not {}",
                APPROVAL_KINDS.join(", "),
                go_quote(&self.kind)
            ));
        }
        if self.reason.trim().is_empty() {
            return Err("--reason says what the grant is for, shown to Nelson".to_string());
        }
        if self.reason.len() > APPROVAL_REASON_MOST {
            return Err(format!(
                "--reason is {} bytes; keep it under {APPROVAL_REASON_MOST}",
                self.reason.len()
            ));
        }
        if self.kind == APPROVAL_CONTINUE && self.minutes != 0 {
            return Err("a continue request lasts until this session's PRs have all landed: it takes no --minutes".to_string());
        }
        if self.minutes < 0 || self.minutes > 480 {
            return Err(format!("--minutes is 15 to 480, not {}", self.minutes));
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn an_approval_request_is_checked() {
        let r = |session: &str, kind: &str, reason: &str, minutes: i64| ApprovalRequest {
            session: session.into(),
            kind: kind.into(),
            reason: reason.into(),
            minutes,
        };
        assert_eq!(r("s", APPROVAL_BREAK_GLASS, "why", 30).check(), Ok(()));
        for (name, req) in [
            ("no session", r("", APPROVAL_BREAK_GLASS, "why", 0)),
            ("another kind", r("s", "root", "why", 0)),
            ("no reason", r("s", APPROVAL_AZURE, " ", 0)),
            (
                "a long reason",
                r(
                    "s",
                    APPROVAL_AZURE,
                    &"x".repeat(APPROVAL_REASON_MOST + 1),
                    0,
                ),
            ),
            ("too long", r("s", APPROVAL_AZURE, "why", 481)),
        ] {
            assert!(req.check().is_err(), "{name} was taken");
        }
    }
}

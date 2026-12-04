//! `strip-owner approval` over the wire, and what makes a request one auth takes.

use crate::omit;
use gojson::go_struct;

// The kinds of approval, as auth names them.
pub const APPROVAL_BREAK_GLASS: &str = "break-glass";
pub const APPROVAL_AZURE: &str = "azure-access";

/// Asks for a scoped grant (ATC-293): past owner-guard for one group of service clients
/// and, for most, one target, the scope owner-guard's refusal names. auth files it as a
/// break-glass request carrying the scope. A full break-glass is Nelson's to give, never a
/// session's to ask.
pub const APPROVAL_SCOPED: &str = "scoped";

/// Asks to go on after the session's PRs land (AGT-83).
pub const APPROVAL_CONTINUE: &str = "continue";

/// The kinds a session may ask for.
pub const APPROVAL_KINDS: [&str; 3] = [APPROVAL_SCOPED, APPROVAL_AZURE, APPROVAL_CONTINUE];

/// What a session asking for break-glass hears.
pub const BREAK_GLASS_REFUSED: &str = "break-glass is Nelson's to give; ask for the scope owner-guard's refusal names: --kind scoped --scope ...";

/// The longest reason a session may give, which the approver reads.
pub(crate) const APPROVAL_REASON_MOST: usize = 500;

go_struct! {
    /// The session asking, the kind of grant, its scope for a scoped one, why, and for how
    /// long; 0 minutes is romaine-auth's default.
    pub struct ApprovalRequest as "records.ApprovalRequest" {
        pub session: String = "session" as "string",
        pub kind: String = "kind" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub scope: String = "scope" as "string",
        pub reason: String = "reason" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub minutes: i64 = "minutes" as "int",
    }
}

/// Go's `%q` of a string: quoted, with Go's escapes (gostrings', ATT-52).
pub(crate) fn go_quote(s: &str) -> String {
    gostrings::strconv::quote(s)
}

impl ApprovalRequest {
    /// What is wrong with the request, none for nothing. The scope's grammar is auth's to
    /// check, which refuses one it doesn't take before the request is filed.
    pub fn check(&self) -> Result<(), String> {
        if self.session.is_empty() {
            return Err(
                "an approval is a session's: run it in a Claude or Codex conversation".to_string(),
            );
        }
        if self.kind == APPROVAL_BREAK_GLASS {
            return Err(BREAK_GLASS_REFUSED.to_string());
        }
        if !APPROVAL_KINDS.contains(&self.kind.as_str()) {
            return Err(format!(
                "--kind is {}, not {}",
                APPROVAL_KINDS.join(", "),
                go_quote(&self.kind)
            ));
        }
        if self.kind == APPROVAL_SCOPED && self.scope.trim().is_empty() {
            return Err("--kind scoped takes --scope, the scope owner-guard's refusal names (\"ssh upstairspc\")".to_string());
        }
        if self.kind != APPROVAL_SCOPED && !self.scope.is_empty() {
            return Err("--scope goes with --kind scoped alone".to_string());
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

    fn r(session: &str, kind: &str, scope: &str, reason: &str, minutes: i64) -> ApprovalRequest {
        ApprovalRequest {
            session: session.into(),
            kind: kind.into(),
            scope: scope.into(),
            reason: reason.into(),
            minutes,
        }
    }

    #[test]
    fn an_approval_request_is_checked() {
        for ok in [
            r("s", APPROVAL_SCOPED, "ssh upstairspc", "why", 30),
            r("s", APPROVAL_AZURE, "", "why", 0),
            r("s", APPROVAL_CONTINUE, "", "why", 0),
        ] {
            assert_eq!(ok.check(), Ok(()), "{ok:?}");
        }
        let long = "x".repeat(APPROVAL_REASON_MOST + 1);
        for (name, req) in [
            ("no session", r("", APPROVAL_SCOPED, "cluster", "why", 0)),
            ("another kind", r("s", "root", "", "why", 0)),
            ("no scope", r("s", APPROVAL_SCOPED, " ", "why", 0)),
            (
                "a scope elsewhere",
                r("s", APPROVAL_AZURE, "cluster", "why", 0),
            ),
            ("no reason", r("s", APPROVAL_AZURE, "", " ", 0)),
            ("a long reason", r("s", APPROVAL_AZURE, "", &long, 0)),
            ("too long", r("s", APPROVAL_AZURE, "", "why", 481)),
        ] {
            assert!(req.check().is_err(), "{name} was taken");
        }
    }

    /// A session asking for break-glass is told it is Nelson's to give, and the scoped
    /// route (ATC-293).
    #[test]
    fn break_glass_is_nelsons_to_give() {
        assert_eq!(
            r("s", APPROVAL_BREAK_GLASS, "", "why", 0).check(),
            Err(BREAK_GLASS_REFUSED.to_string())
        );
    }
}

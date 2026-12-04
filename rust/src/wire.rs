//! The requests and answers over strip-owner's socket (server.go and the request types).

use crate::Bytes;
use crate::note::Note;
use crate::omit;
use gojson::{RawMessage, go_struct};

go_struct! {
    /// One request: its method and its parameters' JSON.
    pub struct Request as "records.Request" {
        pub method: String = "method" as "string",
        #[serde(skip_serializing_if = "omit::raw")]
        pub params: RawMessage = "params" as "json.RawMessage",
    }
}

go_struct! {
    /// One answer: its result's JSON, or the error it is.
    pub struct Response as "records.Response" {
        #[serde(skip_serializing_if = "omit::raw")]
        pub result: RawMessage = "result" as "json.RawMessage",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub error: String = "error" as "string",
    }
}

go_struct! {
    /// Names a conversation: ID is the store's key, Session what PRs link to.
    pub struct ConversationRef as "records.ConversationRef" {
        pub id: String = "ID" as "string",
        pub session: String = "Session" as "string",
    }
}

go_struct! {
    /// Store.Save over the wire.
    pub struct SaveRequest as "records.SaveRequest" {
        pub id: String = "ID" as "string",
        pub version: i64 = "Version" as "int64",
        pub state: Bytes = "State" as "[]uint8",
    }
}

/// The events "repo" OpenProject's work package changes bump, which wp wait waits on.
pub const WORK_PACKAGES: &str = "@openproject";

go_struct! {
    /// Asks for the next event on Repo after Seq, for at most Seconds.
    pub struct WaitRequest as "records.WaitRequest" {
        pub repo: String = "Repo" as "string",
        pub seq: u64 = "Seq" as "uint64",
        pub seconds: i64 = "Seconds" as "int",
    }
}

go_struct! {
    /// Where a repo's events stand, and whether anything is listening for them.
    pub struct Mark as "records.Mark" {
        pub seq: u64 = "Seq" as "uint64",
        pub listening: bool = "Listening" as "bool",
    }
}

go_struct! {
    /// Names who holds, and what for.
    pub struct HoldRequest as "records.HoldRequest" {
        pub session: String = "session" as "string",
        pub label: String = "label" as "string",
    }
}

go_struct! {
    /// One account reading over the wire: who it is of, when it was read (Unix seconds) and
    /// what Claude answered.
    pub struct AccountReading as "records.AccountReading" {
        pub provider: String = "provider" as "string",
        pub observed: i64 = "observed" as "int64",
        pub reading: RawMessage = "reading" as "json.RawMessage",
    }
}

go_struct! {
    /// An ask over the wire.
    pub struct AskRequest as "records.AskRequest" {
        pub session: String = "session" as "string",
        pub text: String = "text" as "string",
    }
}

go_struct! {
    /// Asks strip-owner to run a merged PR's failed release again.
    pub struct RerunRequest as "records.RerunRequest" {
        pub note: Note = "note" as "records.Note",
        pub reason: String = "reason" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub session: String = "session" as "string",
    }
}

go_struct! {
    /// Names a PR and the session claiming it, as pull-request create --hold does.
    pub struct OwnRequest as "records.OwnRequest" {
        pub note: Note = "note" as "records.Note",
        pub session: String = "session" as "string",
    }
}

go_struct! {
    /// `strip-owner continue <PR>`: the session goes on once the PR note names lands
    /// (ATC-295), a PR it handed over and still in flight, so a continue never outlives
    /// what it was for (SES-465). strip-owner wakes it once every PR it named has landed,
    /// with their release records together, and leaves their work package open. The
    /// session chooses it; nobody approves it.
    pub struct ContinueRequest as "records.ContinueRequest" {
        pub note: Note = "note" as "records.Note",
        pub session: String = "session" as "string",
    }
}

go_struct! {
    /// The owner, From, giving a PR's landing to To, "" to free it.
    pub struct GiveRequest as "records.GiveRequest" {
        pub note: Note = "note" as "records.Note",
        pub from: String = "from" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub to: String = "to" as "string",
    }
}

go_struct! {
    /// Names a PR and the session that waits on it from outside.
    pub struct RemoteWaitRequest as "records.RemoteWaitRequest" {
        pub note: Note = "note" as "records.Note",
        pub session: String = "session" as "string",
    }
}

/// The PR as a notice's heading names it: its title cut to fit, as plain text, or its repo
/// and number.
pub fn head_title(n: &Note) -> String {
    if n.title.is_empty() {
        return crate::gostr::plain(&format!(
            "{} #{}",
            crate::gostr::path_base(&n.repo),
            n.number
        ));
    }
    crate::gostr::plain(&crate::gostr::cut_width(&n.title, crate::PR_TITLE_WIDTH))
}

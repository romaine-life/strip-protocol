//! A PR's record as the strip keeps it, its checks, and where the strip's state lives.

use crate::Bytes;
use crate::deliver::{PHASE_CI, PHASE_DELIVERY, PHASE_MAIN_CI, PHASE_MERGE};
use crate::gopath;
use crate::omit;
use gojson::go_struct;

// A check's state.
pub const CHECK_PASSED: &str = "passed";
pub const CHECK_FAILED: &str = "failed";
pub const CHECK_WARNING: &str = "warning";
pub const CHECK_RUNNING: &str = "running";
pub const CHECK_WAITING: &str = "waiting";
pub const CHECK_SKIPPED: &str = "skipped";
pub const CHECK_NEVER_RAN: &str = "never ran";

go_struct! {
    /// One CI check on a PR's head. Usual is filled in when a conversation is read.
    pub struct Check as "records.Check" {
        pub name: String = "name" as "string",
        pub state: String = "state" as "string",
        /// When it began, while it runs.
        #[serde(skip_serializing_if = "omit::i64")]
        pub started: i64 = "started" as "int64",
        /// Its seconds, once it finished.
        #[serde(skip_serializing_if = "omit::i64")]
        pub took: i64 = "took" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub usual: i64 = "usual" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub url: String = "url" as "string",
    }
}

go_struct! {
    /// A step a PR has still to go through: its name as it shows once done, and how long it
    /// usually takes, 0 when unknown.
    pub struct StepToCome as "records.StepToCome" {
        pub step: String = "step" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub usual: i64 = "usual" as "int64",
    }
}

go_struct! {
    /// One PR's state as a tool decided it. Session and Pane say who decided: a tool run from
    /// a session links the PR to it, and one with no session changes no link. The fields are
    /// the Go's, documented there (note.go).
    pub struct Note as "records.Note" {
        /// "" for GitHub.
        #[serde(skip_serializing_if = "String::is_empty")]
        pub host: String = "host" as "string",
        pub repo: String = "repo" as "string",
        pub number: i64 = "number" as "int",
        pub title: String = "title" as "string",
        pub url: String = "url" as "string",
        pub state: String = "state" as "string",
        pub detail: String = "detail" as "string",
        pub updated: i64 = "updated" as "int64",
        pub pane: String = "pane" as "string",
        pub session: String = "session" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub head: String = "head" as "string",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub checks: Vec<Check> = "checks" as "[]records.Check",
        #[serde(skip_serializing_if = "omit::i64")]
        pub opened: i64 = "opened" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub merged: i64 = "merged" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub usual: i64 = "usual" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub queue: String = "queue" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub ahead: String = "ahead" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub ci_started: i64 = "ciStarted" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub ci_finished: i64 = "ciFinished" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub merge: String = "merge" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub release: String = "release" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub release_started: i64 = "releaseStarted" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub released: i64 = "released" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub release_run: String = "releaseRun" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub usual_ci: i64 = "usualCI" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub usual_release: i64 = "usualRelease" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub usual_total: i64 = "usualTotal" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub delivery: String = "delivery" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub delivery_stage: String = "deliveryStage" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub delivery_step: String = "deliveryStep" as "string",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub delivery_subject: String = "deliverySubject" as "string",
        #[serde(skip_serializing_if = "omit::i64")]
        pub delivery_usual: i64 = "deliveryUsual" as "int64",
        #[serde(skip_serializing_if = "omit::i64")]
        pub delivery_late: i64 = "deliveryLate" as "int64",
        #[serde(skip_serializing_if = "String::is_empty")]
        pub problem: String = "problem" as "string",
        #[serde(skip_serializing_if = "omit::bool")]
        pub delivered: bool = "delivered" as "bool",
        #[serde(skip_serializing_if = "Vec::is_empty")]
        pub to_come: Vec<StepToCome> = "toCome" as "[]records.StepToCome",
    }
}

impl Note {
    /// Names a PR across hosts; GitHub and Forgejo can both have owner/repo #1. A commit
    /// handed over is named by its sha.
    pub fn key(&self) -> String {
        if self.commit() {
            return format!("{}/{}@{}", self.host, self.repo, self.merge);
        }
        format!("{}/{}#{}", self.host, self.repo, self.number)
    }

    /// The record is a commit made straight to a default branch and handed over with no PR
    /// (AGT-55): no number, its merge commit itself.
    pub fn commit(&self) -> bool {
        self.number == 0 && !self.merge.is_empty()
    }

    /// How the strip and the records name it: "#12" for a PR, a commit by its sha.
    pub fn ref_(&self) -> String {
        if self.commit() {
            return crate::gostr::short(&self.merge, 7).to_string();
        }
        format!("#{}", self.number)
    }

    /// A state that never changes again, so a saved one can be believed.
    pub fn done(&self) -> bool {
        self.state == "merged" || self.state == "closed"
    }

    /// A merged PR whose release run hasn't finished.
    pub fn releasing(&self) -> bool {
        self.state == "merged" && (self.release == CHECK_RUNNING || self.release == CHECK_WAITING)
    }

    /// Something of the PR the panel shows as running time is still under way: its CI, its
    /// release or a check.
    pub fn running(&self) -> bool {
        if self.ci_started > 0 && self.ci_finished == 0 && !self.done()
            || self.releasing() && self.release_started > 0
        {
            return true;
        }
        if self.done() {
            return false;
        }
        self.checks
            .iter()
            .any(|c| c.state == CHECK_RUNNING && c.started > 0)
    }

    /// Where a PR handed over stands on its way to delivered.
    pub fn phase(&self) -> &'static str {
        if self.done() && self.releasing() {
            PHASE_MAIN_CI
        } else if self.done() {
            PHASE_DELIVERY
        } else if self.state == "CI running"
            || self
                .checks
                .iter()
                .any(|c| c.state == CHECK_RUNNING || c.state == CHECK_WAITING)
        {
            PHASE_CI
        } else {
            PHASE_MERGE
        }
    }

    /// The PR as a post's row names it: its title cut to fit, linked to its page; its
    /// address alone when it has no title.
    pub fn cell(&self) -> String {
        if self.title.is_empty() {
            return self.url.clone();
        }
        format!(
            "[{}]({})",
            crate::gostr::link_text(&crate::gostr::cut_width(&self.title, crate::PR_TITLE_WIDTH)),
            self.url
        )
    }
}

go_struct! {
    /// Everything the strip keeps for one conversation. State is the strip package's own,
    /// kept whole; Version is what Save compares. Its JSON names are Go's field names.
    pub struct Conversation as "records.Conversation" {
        pub version: i64 = "Version" as "int64",
        pub state: Bytes = "State" as "[]uint8",
        pub prs: Option<Vec<Note>> = "PRs" as "[]records.Note",
        pub history: Option<Vec<Note>> = "History" as "[]records.Note",
    }
}

/// Where this user's state lives: $XDG_STATE_HOME, else ~/.local/state. It is always local
/// disk: SQLite's locking isn't reliable on a network share.
pub fn base() -> String {
    let base = std::env::var("XDG_STATE_HOME").unwrap_or_default();
    if !base.is_empty() {
        return base;
    }
    let home = gopath::user_home_dir().unwrap_or_default();
    gopath::join(&[&home, ".local", "state"])
}

/// strip-owner's folder: its database, socket, lock and log.
pub fn dir() -> String {
    gopath::join(&[&base(), "strip-owner"])
}

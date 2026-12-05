//! The strip's protocol in Rust, as the Go package `records`
//! (`forgejo.romaine.life/ordos/strip-protocol`) beside it in this repository is:
//! what every program that talks to strip-owner shares. The types and their JSON are the
//! Go's, read and written through gojson, so Go and Rust programs talk over the same socket
//! and read the same records; notices and posts are the Go's words byte for byte (ATT-100).
//!
//! - The records: [`Note`], [`Check`], [`Target`], [`Delivery`], [`Timing`], [`CILoad`] and
//!   the requests over the wire ([`WaitRequest`], [`OwnRequest`], [`GiveRequest`], [`ContinueRequest`],
//!   [`ApprovalRequest`], [`RerunRequest`], ...).
//! - Notices and posts: [`Notice`], [`new_notice`], [`with_claude`], [`link`], [`code`],
//!   [`Delivery::post`], [`headed_hold_post`].
//! - The client: [`call`] and [`call_for`] over the socket at [`socket_path`], [`hold`],
//!   [`wait_wake`], [`start`] (the owner, by the world at), [`find`] for a house program and
//!   [`role_start`] for a role of the caller's world.
//!   A call whose connection drops is asked again where that is safe, as the Go's is.
//! - In process: [`use_local`] hands calls to strip-owner's own server (a [`Local`]).

mod apply;
mod approval;
mod awaiting;
mod ciload;
mod client;
mod deliver;
mod events;
mod find;
pub mod gopath;
pub mod gostr;
mod gourl;
mod holdpost;
mod integrity;
mod note;
mod notice;
mod timing;
mod wire;

#[cfg(test)]
mod tests_deliver;
#[cfg(all(test, windows))]
mod tests_integrity;
#[cfg(test)]
mod tests_redial;

pub use apply::{apply_job, ci_state, job_path};
pub use approval::{
    APPROVAL_AZURE, APPROVAL_BREAK_GLASS, APPROVAL_KINDS, APPROVAL_SCOPED, ApprovalRequest,
    BREAK_GLASS_REFUSED,
};
pub use awaiting::{OWNER_CHANNEL, await_owner};
pub use ciload::{CIJob, CILoad, CIRunner, QueuePlace, QueuedPR, platform_of, takes};
pub use client::{
    CALL_TIMEOUT, Local, Release, call, call_discard, call_for, call_for_discard, call_json, hold,
    restart_within, set_restart_within, socket_path, use_local, wait_wake,
};
pub use deliver::{
    Delivery, INSTALLED_RECORD, JOB_DELIVER, PCResult, PHASE_CI, PHASE_DELIVERY, PHASE_MAIN_CI,
    PHASE_MERGE, STAGE_APPLY, STAGE_CLUSTER, STAGE_DOWNSTREAM, STAGE_INSTALL, STEP_APPLYING,
    STEP_COPYING, STEP_INSTALLING, STEP_READING, STEP_RELEASING, STEP_ROLLING_OUT, STEP_TAKING,
    StepDone, Target, Usual, clock_at, took,
};
pub use events::{JobEvent, RunEvent};
#[allow(deprecated)]
pub use find::{PC_WORLD, find, owner_world, role_start, start, start_beside};
/// Go's `[]byte` in JSON, gojson's: base64 in a string, null for nil, Go's error for a
/// string that isn't base64.
pub use gojson::Bytes;
pub use gostr::table_cell;
pub use holdpost::{
    FOLD_MARK, headed_hold_post, hold_heading, hold_post, pr_link, remote_holding, since_mark,
    steps_to_come,
};
#[cfg(windows)]
pub use integrity::Process;
pub use integrity::{LEVEL_LOW, LEVEL_MEDIUM, Level, own_level};
pub use note::{
    CHECK_FAILED, CHECK_NEVER_RAN, CHECK_PASSED, CHECK_RUNNING, CHECK_SKIPPED, CHECK_WAITING,
    CHECK_WARNING, Check, Conversation, Note, StepToCome, base, dir,
};
pub use notice::{FOR_CLAUDE, Notice, code, link, new_notice, with_claude};
pub use timing::{STAGE_CI, STAGE_RELEASE, STAGE_TOTAL, Timing, WHOLE_PR, finished};
pub use wire::{
    AccountReading, AskRequest, ContinueRequest, ConversationRef, GiveRequest, HoldRequest, Mark,
    OwnRequest, RemoteWaitRequest, Request, RerunRequest, Response, SaveRequest, WORK_PACKAGES,
    WaitRequest, head_title,
};

/// How much of a PR's title a post shows.
pub(crate) const PR_TITLE_WIDTH: usize = 60;

/// A failure, worded as the Go's error is.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Error(pub String);

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str(&self.0)
    }
}

impl std::error::Error for Error {}

/// Go's omitempty, as serde's skip_serializing_if takes it.
pub(crate) mod omit {
    pub fn i64(v: &i64) -> bool {
        *v == 0
    }
    pub fn bool(v: &bool) -> bool {
        !*v
    }
    pub fn raw(v: &gojson::RawMessage) -> bool {
        v.0.is_none()
    }
}

#[cfg(test)]
pub(crate) mod tests {
    /// Held by every test that changes the environment or the client's settings, which the
    /// whole test binary shares.
    pub static ENV: std::sync::Mutex<()> = std::sync::Mutex::new(());
}
